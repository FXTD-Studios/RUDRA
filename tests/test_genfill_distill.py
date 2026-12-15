"""AI fill v6 (1.5, 1 Dec 2026): the Euler solver and the distillation trainer (training/genfill_distill.py).
Registration: configs/experiments/step11_ai_fill_v6_1_5.json (amendment_2026_12_01_distill)."""
import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))
torch = pytest.importorskip('torch')


def _lora_on(tr, seed=3):
    """The tiny transformer with a RUDRA LoRA whose B is not 0 (so the adapter changes the output)."""
    from rudra.genfill.model import add_lora
    params = add_lora(tr, rank=4)
    g = torch.Generator().manual_seed(seed)
    with torch.no_grad():
        for n, p in tr.named_parameters():
            if 'lora_B' in n:
                p.copy_(torch.randn(p.shape, generator=g) * 0.2)
    return params


def test_euler_solver_runs_differs_from_unipc_and_unknown_is_refused():
    pytest.importorskip('diffusers')
    from genfill_tiny import tiny_fill
    from rudra.genfill.model import FillSettings
    f = tiny_fill()
    v = torch.rand(1, 3, 5, 32, 32) * 2 - 1
    m = torch.zeros(1, 1, 5, 32, 32); m[..., :16, :] = 1
    ctx = f.context(v, m)
    a = f.denoise(ctx, FillSettings(steps=4, seed=7, solver='euler'))
    b = f.denoise(ctx, FillSettings(steps=4, seed=7, solver='euler'))
    u = f.denoise(ctx, FillSettings(steps=4, seed=7))
    assert torch.equal(a, b) and torch.isfinite(a).all()
    assert not torch.allclose(a, u)
    with pytest.raises(ValueError):
        f.denoise(ctx, FillSettings(steps=4, seed=7, solver='heun'))


def test_the_trainer_samples_exactly_as_the_app_does():
    """The distiller's Euler sampler and the app's WanFill.denoise(solver='euler') give the same latents for
    the same context, noise and LoRA: the student is trained for the sampler it will run under."""
    pytest.importorskip('peft')
    from genfill_tiny import tiny_fill
    from rudra.genfill.model import BASE_PROMPT, FillSettings
    from training.genfill_distill import STUDENT, Sampler
    f = tiny_fill()
    _lora_on(f.transformer)
    v = torch.rand(1, 3, 5, 32, 32) * 2 - 1
    m = torch.zeros(1, 1, 5, 32, 32); m[..., :16, :] = 1
    ctx = f.context(v, m)
    app = f.denoise(ctx, FillSettings(steps=3, seed=7, solver='euler'))
    noise = torch.randn(app.shape, generator=torch.Generator('cpu').manual_seed(7), dtype=torch.float32)
    scale = torch.ones(len(f.transformer.config.vace_layers))
    smp = Sampler(f.transformer, f.prompts.get(BASE_PROMPT), scale, torch.float32, 'cpu', f.scheduler)
    ours = smp.euler(ctx, noise, 3, STUDENT)
    assert torch.allclose(ours, app, atol=1e-5)


def test_teacher_state_at_a_sigma_is_exact_on_its_table_and_one_euler_snap_between():
    from training.genfill_distill import at_sigma
    x = [torch.full((2,), float(i)) for i in range(3)]
    v = [torch.full((2,), 10.0 + i) for i in range(3)]
    path = [(1.0, x[0], v[0]), (0.7, x[1], v[1]), (0.4, x[2], v[2])]
    end = torch.full((2,), -1.0)
    assert torch.equal(at_sigma(path, end, 0.7), x[1])
    assert torch.equal(at_sigma(path, end, 0.7 - 1e-9), x[1] + (0.7 - 1e-9 - 0.7) * v[1])   # float noise: same state
    assert torch.allclose(at_sigma(path, end, 0.5), x[1] + (0.5 - 0.7) * v[1])
    assert torch.allclose(at_sigma(path, end, 0.1), x[2] + (0.1 - 0.4) * v[2])
    assert torch.equal(at_sigma(path, end, 0.0), end)


def test_distillation_runs_keeps_the_teacher_and_writes_a_loadable_lora(tmp_path):
    pytest.importorskip('peft')
    from genfill_tiny import tiny_components
    from rudra.genfill.model import load_lora, save_lora
    from test_genfill_v4_2 import _store
    clips = tmp_path / 'clips'
    _store(clips)
    tr = tiny_components(0)[1]
    _lora_on(tr)
    teacher = tmp_path / 'v5.safetensors'
    save_lora(tr, teacher, {'note': 'test teacher'})
    before = teacher.read_bytes()
    out = tmp_path / 'run'
    env = dict(os.environ, PYTHONPATH=str(ROOT))
    r = subprocess.run([sys.executable, str(ROOT / 'training/genfill_distill.py'), '--clips', str(clips), '--base', 'tiny',
                        '--teacher', str(teacher), '--out', str(out), '--teacher-steps', '6', '--student-steps', '2',
                        '--segments-per-clip', '2', '--steps', '6', '--save-every', '3', '--lr', '3e-3', '--warmup', '1',
                        '--dev-clips', '1', '--device', 'cpu', '--tiny', '--no-checkpointing'],
                       capture_output=True, text=True, env=env, timeout=900)
    assert r.returncode == 0, r.stderr[-3000:]
    assert teacher.read_bytes() == before
    rep = json.loads((out / 'report.json').read_text())
    assert rep['steps_done'] == 6 and [s['step'] for s in rep['saves']] == [3, 6]
    assert rep['inference'] == {'steps': 2, 'solver': 'euler'} and rep['release_authorized'] is False
    assert rep['dev_gap_start'] is not None and all(s['dev_gap'] is not None for s in rep['saves'])
    assert len(rep['student_sigmas']) == 3 and rep['student_sigmas'][-1] == 0.0
    tr2 = tiny_components(0)[1]
    meta = load_lora(tr2, out / 'rudra_genfill.safetensors')
    assert meta['solver'] == 'euler' and meta['student_steps'] == '2'
    from safetensors.torch import load_file
    t, s = load_file(str(teacher)), load_file(str(out / 'rudra_genfill.safetensors'))
    assert t.keys() == s.keys() and any(not torch.equal(t[k], s[k]) for k in t)       # the student moved
    again = subprocess.run([sys.executable, str(ROOT / 'training/genfill_distill.py'), '--clips', str(clips), '--base', 'tiny',
                            '--teacher', str(teacher), '--out', str(out), '--device', 'cpu', '--tiny'],
                           capture_output=True, text=True, env=env, timeout=300)
    assert again.returncode != 0 and 'FileExistsError' in again.stderr                 # never over an old run
