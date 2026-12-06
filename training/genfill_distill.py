"""AI fill v6 (RUDRA 1.5 Step 11): the v5 LoRA distilled from 20 steps to a few (1 Dec 2026).

    python training/genfill_distill.py --clips <v5 clip store> --base <Wan2.1-VACE-1.3B-diffusers>
        --teacher <v5 rudra_genfill.safetensors> --clip-weights <store>/sampling_v6.json --out <new dir>
        [--teacher-steps 20] [--student-steps 8] [--steps 2000] [--max-hours 10]

Teacher: the v5 LoRA, frozen, sampled as the app samples it (the scheduler's UniPC solver, flow shift 3) at
--teacher-steps. Student: a second copy of the same LoRA, the only thing that trains, sampled with Euler at
--student-steps on the same shifted sigmas (rudra/genfill/model.py FillSettings.solver = 'euler').

Per clip: the teacher runs once from fresh noise to the end, keeping each step's state and velocity. The state at
any sigma on that path is the last teacher state above it moved on by its own velocity (one Euler snap, no extra
pass). Then for each of the student's steps k (or --segments-per-clip of them, drawn at random): from the teacher's state at sigma_k the student takes
one Euler step to sigma_(k+1), and the loss is the weighted squared difference between the student's velocity and
the one that lands on the teacher's state at sigma_(k+1): w * (v_student - (x_teacher(s_k+1) - x_teacher(s_k)) /
(s_k+1 - s_k))^2, w = 1 + --region-weight inside the fill mask (as training/genfill_train.py's flow loss). So each
of the student's steps learns to cover what 20 / 8 of the teacher's do, where the teacher's path goes.

The dev monitor, at the start and every --save-every: on the held-out dev clips with fixed noise, the student's whole
--student-steps Euler sample against the teacher's whole --teacher-steps sample (the weighted mean squared latent
difference), beside the same for the untrained v5 LoRA run at --student-steps Euler (step 0's value): the student
must come closer to the teacher than that. Nothing is selected on it: the last save is the result.
"""
import argparse, json, shutil, sys, time
from pathlib import Path

import numpy as np
import torch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from training.genfill_train import (ClipStore, apply_clip_weights, load_clip_weights, mask_latent64,  # noqa: E402
                                    pick_dev, region_weight_latent, sha)

TEACHER = 'teacher'
STUDENT = 'rudra_genfill'          # the name save_lora writes, so the result loads as any RUDRA LoRA


def load_lora_as(transformer, path, name):
    """rudra.genfill.model.load_lora under another adapter name (the frozen teacher beside the student)."""
    from peft import LoraConfig
    from peft.utils import set_peft_model_state_dict
    from safetensors import safe_open
    from safetensors.torch import load_file
    with safe_open(str(path), 'pt') as f:
        meta = f.metadata() or {}
    if meta.get('format') != 'rudra_genfill_lora_v1':
        raise SystemExit(f'{path}: not a RUDRA genfill LoRA')
    cfg = LoraConfig(r=int(meta['rank']), lora_alpha=float(meta['alpha']), target_modules=json.loads(meta['targets']),
                     init_lora_weights=True)
    transformer.add_adapter(cfg, adapter_name=name)
    set_peft_model_state_dict(transformer, load_file(str(path)), adapter_name=name)
    return meta


def sigmas_for(template, steps):
    """A fresh copy of the app's scheduler (template: the base's UniPC config with the flow shift, as
    WanFill.load builds it) set to `steps`: (scheduler, its sigmas ending at 0, its timesteps)."""
    sch = type(template).from_config(template.config)
    sch.set_timesteps(steps)
    return sch, sch.sigmas.float().clone(), sch.timesteps.clone()


class Sampler:
    def __init__(self, tr, embeds, scale, dtype, device, template):
        self.tr, self.embeds, self.scale, self.dtype, self.device = tr, embeds, scale, dtype, device
        self.template = template

    def v(self, x, t, ctx96):
        return self.tr(hidden_states=x.to(self.dtype), timestep=t.view(1).to(self.device),
                       encoder_hidden_states=self.embeds.to(self.dtype), control_hidden_states=ctx96.to(self.dtype),
                       control_hidden_states_scale=self.scale, return_dict=False)[0].float()

    @torch.no_grad()
    def teacher_path(self, ctx96, noise, steps):
        """[(sigma, x, v)] along the teacher's UniPC sample, and its end."""
        self.tr.set_adapter(TEACHER)
        sch, sig, ts = sigmas_for(self.template, steps)
        x, path = noise.clone(), []
        for i, t in enumerate(ts):
            v = self.v(x, t, ctx96)
            path.append((float(sig[i]), x.clone(), v))
            x = sch.step(v, t, x, return_dict=False)[0]
        return path, x

    @torch.no_grad()
    def euler(self, ctx96, noise, steps, adapter):
        self.tr.set_adapter(adapter)
        _, sig, ts = sigmas_for(self.template, steps)
        x = noise.clone()
        for i, t in enumerate(ts):
            x = x + (float(sig[i + 1]) - float(sig[i])) * self.v(x, t, ctx96)
        return x


def at_sigma(path, end, s):
    """The teacher's state at sigma s: the last state at or above s, moved on to s by its own velocity."""
    if s <= 0.0:
        return end
    best = None
    for sg, x, v in path:
        if sg >= s - 1e-6:          # the two tables share sigmas (0.9001, 0.7504, 0.501 at 20 and 8 steps)
            best = (sg, x, v)
    sg, x, v = best
    return x + (s - sg) * v


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--clips', required=True)
    ap.add_argument('--base', required=True)
    ap.add_argument('--teacher', required=True, help='the v5 LoRA (rudra_genfill.safetensors)')
    ap.add_argument('--init-student', default='',
                    help='start the student from this save of an earlier run (a stopped run goes on; the optimiser starts afresh)')
    ap.add_argument('--out', required=True)
    ap.add_argument('--clip-weights', default='', help='sampling_v6.json (tools/genfill_v6_weights.py)')
    ap.add_argument('--teacher-steps', type=int, default=20)
    ap.add_argument('--student-steps', type=int, default=8)
    ap.add_argument('--segments-per-clip', type=int, default=0,
                    help='student steps trained per teacher path (0 = all of them: the teacher pass is the cost)')
    ap.add_argument('--steps', type=int, default=2000, help='optimiser steps')
    ap.add_argument('--accumulate', type=int, default=1, help='clips per optimiser step')
    ap.add_argument('--max-hours', type=float, default=0)
    ap.add_argument('--save-every', type=int, default=100)
    ap.add_argument('--lr', type=float, default=5e-5)
    ap.add_argument('--warmup', type=int, default=20)
    ap.add_argument('--shift', type=float, default=3.0)
    ap.add_argument('--region-weight', type=float, default=4.0)
    ap.add_argument('--dev-clips', type=int, default=8)
    ap.add_argument('--dev-pick', choices=('first', 'spread'), default='spread')
    ap.add_argument('--seed', type=int, default=20261201)
    ap.add_argument('--device', default='cuda')
    ap.add_argument('--registration', default='')
    ap.add_argument('--no-checkpointing', action='store_true')
    ap.add_argument('--tiny', action='store_true', help=argparse.SUPPRESS)
    a = ap.parse_args(argv)
    if not 1 <= a.student_steps < a.teacher_steps:
        raise SystemExit('--student-steps must be at least 1 and fewer than --teacher-steps')
    from rudra.genfill.model import BASE_PROMPT, PromptBank, save_lora
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=False)
    (out / 'trainer_snapshot.py').write_bytes(Path(__file__).read_bytes())
    torch.manual_seed(a.seed)
    np.random.seed(a.seed)
    device = a.device if (a.device != 'cuda' or torch.cuda.is_available()) else 'cpu'
    dtype = torch.bfloat16 if device == 'cuda' else torch.float32
    clips = Path(a.clips)
    summary = json.loads((clips / 'summary.json').read_text())
    if not summary.get('commercial_clean') or not summary.get('encoded'):
        raise SystemExit('the clip store must be encoded and commercial-clean')
    train, dev = ClipStore(clips, 'train'), ClipStore(clips, 'dev')
    mult = None
    if a.clip_weights:
        mult, dev.meta = apply_clip_weights(train.meta, dev.meta, load_clip_weights(a.clip_weights, clips))
    weights = mult if mult is not None else torch.ones(len(train), dtype=torch.float64)
    if a.tiny:
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
        from genfill_tiny import tiny_components
        _, tr, template = tiny_components(a.seed)
        tr = tr.to(device, dtype)
        template = type(template).from_config(template.config, flow_shift=a.shift)
        embeds = torch.randn(1, 512, tr.config.text_dim, generator=torch.Generator().manual_seed(0))
    else:
        from diffusers import WanVACETransformer3DModel
        from diffusers.schedulers.scheduling_unipc_multistep import UniPCMultistepScheduler
        # as WanFill.load: the base's scheduler config with the flow shift
        template = UniPCMultistepScheduler.from_pretrained(a.base, subfolder='scheduler')
        template = UniPCMultistepScheduler.from_config(template.config, flow_shift=a.shift)
        # from_pretrained(torch_dtype=bf16) keeps Wan's float32 modules; .to(device) only (genfill_train.py)
        tr = WanVACETransformer3DModel.from_pretrained(a.base, subfolder='transformer', torch_dtype=dtype).to(device)
        embeds = PromptBank(None, clips / 'prompt_cache').get(BASE_PROMPT)
    tmeta = load_lora_as(tr, a.teacher, TEACHER)
    load_lora_as(tr, a.init_student or a.teacher, STUDENT)
    for p in tr.parameters():
        p.requires_grad_(False)
    params = [p for n, p in tr.named_parameters() if f'.{STUDENT}.' in n and 'lora_' in n]
    if not params:
        raise SystemExit('no student LoRA parameters found')
    for p in params:
        p.data = p.data.float()
    if not a.no_checkpointing and hasattr(tr, 'enable_gradient_checkpointing'):
        tr.enable_gradient_checkpointing()
    embeds = embeds.to(device)
    scale = torch.ones(len(tr.config.vace_layers), device=device, dtype=dtype)
    smp = Sampler(tr, embeds, scale, dtype, device, template)
    opt = torch.optim.AdamW(params, lr=a.lr, betas=(0.9, 0.999), weight_decay=0.0)
    sched = torch.optim.lr_scheduler.LambdaLR(opt, lambda s: min(1.0, (s + 1) / max(1, a.warmup)))
    _, s_sig, s_ts = sigmas_for(template, a.student_steps)
    gen = torch.Generator().manual_seed(a.seed)
    dgen = torch.Generator().manual_seed(a.seed + 1)
    dev_idx = pick_dev(len(dev), a.dev_clips, a.dev_pick)
    dev_noise = [torch.randn((1, 16) + tuple(dev.get(i)[0].shape[1:]), generator=dgen) for i in dev_idx]
    autocast = lambda: torch.autocast(device_type='cuda' if device == 'cuda' else 'cpu', dtype=dtype,  # noqa: E731
                                      enabled=device == 'cuda')

    def ctx_of(store, i):
        z0, ctx, m = store.get(i)
        ctx96 = torch.cat([ctx, mask_latent64(m).to(ctx)], 0)[None].to(device)
        w = 1 + a.region_weight * region_weight_latent(m, tuple(z0.shape[1:])).to(device)
        return z0, ctx96, w

    def dev_gap(adapter):
        """Weighted mean squared latent difference: `adapter` at --student-steps Euler vs the teacher's sample."""
        if not dev_idx:
            return None
        tot = 0.0
        tr.eval()
        with autocast():
            for i, nz in zip(dev_idx, dev_noise):
                _, ctx96, w = ctx_of(dev, i)
                _, ref = smp.teacher_path(ctx96, nz.to(device), a.teacher_steps)
                got = smp.euler(ctx96, nz.to(device), a.student_steps, adapter)
                tot += float((w * (got - ref) ** 2).mean())
        tr.train()
        return tot / len(dev_idx)

    t0 = time.time()
    log = (out / 'log.jsonl').open('w')
    gap0 = dev_gap(STUDENT)            # the v5 LoRA itself at the student's step count: what distillation must beat
    log.write(json.dumps({'step': 0, 'dev_gap': gap0, 'note': 'v5 LoRA at --student-steps Euler vs the teacher'}) + '\n')
    log.flush()
    print(f'{len(params)} student tensors; {len(train)} train / {len(dev)} dev clips; dev gap at start {gap0}', flush=True)
    report = {'clips': str(clips), 'clips_summary_sha256': sha(clips / 'summary.json'), 'base': a.base,
              'teacher': a.teacher, 'teacher_sha256': sha(a.teacher), 'args': vars(a),
              'init_student_sha256': sha(a.init_student) if a.init_student else None,
              'clip_weights_sha256': sha(a.clip_weights) if a.clip_weights else None,
              'registration_sha256': sha(a.registration) if a.registration else None, 'device': device,
              'student_sigmas': [round(float(x), 5) for x in s_sig], 'dev_gap_start': gap0, 'saves': [],
              'release_authorized': False}
    step, stop = 0, False
    tr.train()
    while not stop:
        opt.zero_grad(set_to_none=True)
        acc, t_teacher, t_student = 0.0, 0.0, 0.0
        for _ in range(a.accumulate):
            idx = int(torch.multinomial(weights, 1, generator=gen))
            _, ctx96, w = ctx_of(train, idx)
            noise = torch.randn((1, 16) + tuple(w.shape[1:]), generator=gen).to(device)
            tt = time.time()
            with autocast():
                path, end = smp.teacher_path(ctx96, noise, a.teacher_steps)
            if device == 'cuda':
                torch.cuda.synchronize()          # the timing split, for the smoke run's estimate
            t_teacher += time.time() - tt
            tt = time.time()
            ks = torch.randperm(a.student_steps, generator=gen)[:a.segments_per_clip or a.student_steps].tolist()
            tr.set_adapter(STUDENT)
            for p in params:
                p.requires_grad_(True)
            for k in ks:
                s0, s1 = float(s_sig[k]), float(s_sig[k + 1])
                x0, x1 = at_sigma(path, end, s0), at_sigma(path, end, s1)
                target = (x1 - x0) / (s1 - s0)
                with autocast():
                    v = smp.v(x0, s_ts[k], ctx96)
                loss = (w * (v - target) ** 2).mean()
                (loss / (a.accumulate * len(ks))).backward()
                acc += float(loss.detach()) / (a.accumulate * len(ks))
            t_student += time.time() - tt
        torch.nn.utils.clip_grad_norm_(params, 1.0)
        opt.step()
        sched.step()
        step += 1
        if step % 10 == 0 or step == 1:
            log.write(json.dumps({'step': step, 'loss': acc, 'lr': sched.get_last_lr()[0], 'teacher_s': round(t_teacher, 2),
                                  'student_s': round(t_student, 2), 'hours': (time.time() - t0) / 3600}) + '\n')
            log.flush()
            print(f'step {step} loss {acc:.5f} teacher {t_teacher:.1f} s student {t_student:.1f} s; {time.time() - t0:.0f} s in', flush=True)
        over = bool(a.max_hours) and (time.time() - t0) / 3600 >= a.max_hours
        if step % a.save_every == 0 or step >= a.steps or over:
            path_ = out / f'lora_{step:06d}.safetensors'
            save_lora(tr, path_, {'step': step, 'base': a.base, 'teacher_sha256': report['teacher_sha256'],
                                  'student_steps': a.student_steps, 'solver': 'euler', 'seed': a.seed})
            gap = dev_gap(STUDENT)
            report['saves'].append({'step': step, 'file': path_.name, 'sha256': sha(path_), 'dev_gap': gap,
                                    'hours': round((time.time() - t0) / 3600, 3)})
            log.write(json.dumps({'step': step, 'dev_gap': gap, 'saved': path_.name}) + '\n')
            log.flush()
            print(f'saved {path_.name}; dev gap {gap} (start {gap0})', flush=True)
            stop = stop or over
        if step >= a.steps:
            stop = True
    final = out / 'rudra_genfill.safetensors'
    shutil.copyfile(out / report['saves'][-1]['file'], final)
    if (clips / 'prompt_cache').exists():
        shutil.copytree(clips / 'prompt_cache', out / 'prompt_cache')
    report.update({'steps_done': step, 'hours': round((time.time() - t0) / 3600, 3), 'result': final.name,
                   'result_sha256': sha(final), 'inference': {'steps': a.student_steps, 'solver': 'euler'},
                   'teacher_meta': tmeta})
    (out / 'report.json').write_text(json.dumps(report, indent=1))
    print(json.dumps({k: report[k] for k in ('steps_done', 'hours', 'result', 'dev_gap_start')}), flush=True)


if __name__ == '__main__':
    main()
