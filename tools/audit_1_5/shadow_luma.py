"""G02 amendments 2, 3 and 11-21. Development only, using existing phase A lossless masters."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.t3 import g02_dev48 as dev
from tools.t3.shadow_input import decoded
from tools.audit_1_5.shadow_detail import ShadowDetail

LUT = dev.b0.pq_to_nits(np.arange(65536) / 65535.)
STEP = 2**.06


def intermittent(frame, rgb, y, others, *, anchored=False, relative=None, moving=False, subcode=False, color_motion=False):
    """Reduce unconfirmed chroma energy at limited black without adding light."""
    peak = rgb.max(-1)
    selected = (y == 16) & (peak <= 3*257) & (frame.max(-1) > 0)
    if not selected.any():
        return 0
    active = np.zeros(selected.shape, bool)
    if relative is not None:
        anchored = True
        light = LUT[frame] @ dev.W2020
        floor = np.full_like(light, np.inf)
    for side in others:
        compatible = selected.copy()
        if anchored:
            lit = selected.copy()
        for codes, plane, black in side:
            compatible &= (plane == y) & (codes.max(-1) <= 3*257)
            crossing = compatible & black
            if color_motion and crossing.any():
                delta = codes.astype(np.int32) - rgb
                changed_color = (np.maximum(abs(delta[...,0]-delta[...,1]),
                                             abs(delta[...,2]-delta[...,1])) >= 17)
                kernel = np.ones((3,3),np.uint8)
                kernel[1,1] = 0
                crossing &= cv2.dilate(changed_color.astype(np.uint8), kernel) > 0
            if subcode:
                crossing &= peak < 257
            if moving and crossing.any():
                changed = cv2.dilate((plane != y).astype(np.uint8), np.ones((5,5), np.uint8))
                crossing &= changed > 0
            if anchored:
                lit &= compatible & ~black
                if crossing.any():
                    # A crossing cannot be its own continuously lit neighbor.
                    kernel = np.ones((3,3), np.uint8)
                    crossing &= cv2.dilate(lit.astype(np.uint8), kernel) > 0
                    if relative is not None and crossing.any():
                        # The crossing itself is unlit at one endpoint and cannot set the cap.
                        low = cv2.erode(np.where(lit, light, np.inf), kernel)
                        floor[crossing] = np.minimum(floor[crossing], low[crossing])
            active |= crossing
    if active.any():
        original = frame[active]
        if relative is not None:
            ratio = np.clip(floor[active]/(128*light[active]), 1/256, 1)
            relative["higher"] += int((ratio > 1/64).sum())
            relative["lower"] += int((ratio < 1/64).sum())
            target = LUT[original] * ratio[:,None]
        else:
            target = LUT[original]/(64 if anchored else 16)
        idx = np.clip(np.searchsorted(LUT, target), 1, 65535)
        values = np.where(target-LUT[idx-1] < LUT[idx]-target, idx-1, idx)
        frame[active] = np.where(values.max(-1, keepdims=True) > 0, values, original)
    return int(active.sum())


def neighbors(i, cuts, rgb, y, black):
    for step in (-1, 1):
        side = []
        for k in (1, 2):
            j = i+k*step
            if j < 0 or j >= len(y) or max(j, j-step) in cuts:
                break
            side.append((rgb[j], y[j], black[j]))
        yield side


def compensate(frame, light, old_light, eligible):
    """Stabilize sums across overlapping native 2x2 neighborhoods after a crossing."""
    def block_sum(x):
        return x[:-1, :-1] + x[1:, :-1] + x[:-1, 1:] + x[1:, 1:]

    def distribute(x):
        # Accumulate the four blocks sharing each native pixel, without wrapping edges.
        a = np.pad(x, 1)
        return block_sum(a)

    crossed = (light > 0) != (old_light > 0)
    if not np.any(crossed & eligible):
        return
    use = (block_sum(eligible.astype(np.uint8)) == 4) & (block_sum(crossed.astype(np.uint8)) > 0)
    if not use.any():
        return
    old = block_sum(old_light)
    use &= (old > 0) & (block_sum(light) > 0)
    if not use.any():
        return
    count = distribute(use.astype(np.uint8))
    active = (count > 0) & (light > 0)
    work = light.copy()
    adjustment = np.zeros_like(old)
    for _ in range(3):
        current = block_sum(work)[use]
        desired = np.clip(current, old[use]/STEP, old[use]*STEP)
        adjustment[use] = np.log(desired/current)
        factor = np.exp(distribute(adjustment)[active]/count[active])
        work[active] = np.clip(work[active]*factor, light[active]*.5, light[active]*2)
    target = LUT[frame[active]] * (work[active]/light[active])[:, None]
    idx = np.clip(np.searchsorted(LUT, target), 1, 65535)
    values = np.where(target-LUT[idx-1] < LUT[idx]-target, idx-1, idx)
    positive = values.max(-1) > 0
    frame[active] = np.where(positive[:, None], values, frame[active])
    light[active] = LUT[frame[active]] @ dev.W2020


def correct(frame, rgb, ycode, state, *, local=False, preserve_positive=False, relative=False, mixed=False):
    light = LUT[frame] @ dev.W2020
    peak = rgb.max(-1)
    if state is not None:
        prev_rgb, prev_code, prev_peak, prev_light = state
        stable = ((prev_code == ycode) & (peak < 64*257) & (prev_peak < 64*257)
                  & (prev_light > 0) & (light > 0) & (cv2.absdiff(rgb, prev_rgb).max(-1) <= 3*257))
        if mixed:
            crossing = (light > 0) != (prev_light > 0)
            nearby = cv2.dilate(crossing.astype(np.uint8), np.ones((3,3), np.uint8)) > 0
            narrow = nearby & (ycode == 16) & (peak <= 3*257) & (prev_peak <= 3*257)
            step = np.where(narrow, 2**.03, STEP)
        else:
            step = np.where(ycode == 16, 2**.03, STEP) if relative else STEP
        keep = stable & ((light > prev_light*step) | (light < prev_light/step))
        bound = step[keep] if relative or mixed else step
        target = np.clip(light[keep], prev_light[keep]/bound, prev_light[keep]*bound)
        values = LUT[frame[keep]] * (target/light[keep])[:, None]
        idx = np.clip(np.searchsorted(LUT, values), 1, 65535)
        quantized = np.where(values-LUT[idx-1] < LUT[idx]-values, idx-1, idx)
        if local or preserve_positive:
            # A positive target can round to black in PQ16. Preserve the source in that case.
            lost = quantized.max(-1) == 0
            if lost.any():
                quantized[lost] = frame[keep][lost]
        frame[keep] = quantized
        light[keep] = LUT[frame[keep]] @ dev.W2020
        if local:
            eligible = (prev_code == 16) & (ycode == 16) & (peak <= 3*257) & (prev_peak <= 3*257)
            compensate(frame, light, prev_light, eligible)
    return rgb, ycode, peak, light


class BoundedHistory:
    """Track the uncapped path separately and discard cap feedback after two frames."""
    def __init__(self, *, immediate=False, settled=False, patch=False):
        self.patch = patch
        self.settled = settled or patch
        self.immediate = immediate
        self.base = self.filtered = self.life = None
        self.counts = dict(higher=0,lower=0)

    def apply(self, frame, rgb, y, black, cuts, i):
        if i in cuts or self.life is None:
            self.base = self.filtered = None
            self.life = np.zeros(y[i].shape, np.uint8)
        original = frame.copy()
        self.base = correct(original,rgb[i],y[i],self.base,preserve_positive=True,mixed=True)
        prior = frame.copy()
        affected = intermittent(frame,rgb[i],y[i],neighbors(i,cuts,rgb,y,black),
                                relative=self.counts, color_motion=True)
        triggered = (frame != prior).any(-1)
        self.life[triggered] = 1 if self.immediate else 3
        state = correct(frame,rgb[i],y[i],self.filtered,preserve_positive=True,mixed=True)
        if self.settled and i >= 2 and i not in cuts and i-1 not in cuts:
            same = (rgb[i]==rgb[i-1]).all(-1) & (rgb[i]==rgb[i-2]).all(-1)
            if self.patch:
                same = cv2.erode(same.astype(np.uint8),np.ones((3,3),np.uint8),
                                 borderType=cv2.BORDER_CONSTANT,borderValue=1)>0
            self.life[same & ~triggered] = 0
        release = self.life == 0
        frame[release] = original[release]
        state[-1][release] = self.base[-1][release]
        self.filtered = state
        self.life[~release] -= 1
        return affected


class ResidualDetail(ShadowDetail):
    """Attribute above-limit area samples to their contributing native pixels."""

    def __init__(self):
        super().__init__()
        self.totals = dict.fromkeys(("above_limit", "decoded_crossing", "zero_crossing", "channel_change_over_3",
                                    "union", "any_y_above_16", "both_under_001_nit",
                                    "crossing_without_anchor", "crossing_at_stable_cell",
                                    "crossing_with_moving_neighbor", "gain_over_two", "gain_over_four"), 0)
        self.previous_state = None

    def _bands(self, codes, pcodes, y, py, still_other):
        super()._bands(codes, pcodes, y, py, still_other)
        lo = self.cfg["band_lower_codes"]
        top = codes.max(-1)
        mask = (top >= lo["shadows"]) & (top < lo["midtones"]) & still_other & (y > 0) & (py > 0)
        mask[mask] = abs(np.log2(y[mask])-np.log2(py[mask])) > .10
        if not mask.any():
            return

        def any_in(value):
            return cv2.resize(value.astype("f"), y.shape[::-1], interpolation=cv2.INTER_AREA)[mask] > 0

        rgb, plane, _, light = self.current_state
        prior_rgb, _, _, old_light = self.previous_state
        decoded_crossing = any_in((rgb.max(-1) > 0) != (prior_rgb.max(-1) > 0))
        self.totals["decoded_crossing"] += int(decoded_crossing.sum())
        crossings = any_in((light > 0) != (old_light > 0))
        # Can the change be redistributed onto light present in both frames?
        common = any_in((light > 0) & (old_light > 0))
        self.totals["crossing_without_anchor"] += int((crossings & ~common).sum())
        cell = self.chroma
        stable = (cell == self.previous_chroma).all(0).repeat(2,0).repeat(2,1)
        cross = (light > 0) != (old_light > 0)
        self.totals["crossing_at_stable_cell"] += int(any_in(cross & stable).sum())
        diff = (plane != self.previous_state[1]).astype(np.uint8)
        moving = cv2.dilate(diff, np.ones((5,5), np.uint8)) != 0
        self.totals["crossing_with_moving_neighbor"] += int(any_in(cross & moving).sum())
        ratio = np.maximum(y[mask], py[mask])/np.minimum(y[mask], py[mask])
        self.totals["gain_over_two"] += int((ratio > 2).sum())
        self.totals["gain_over_four"] += int((ratio > 4).sum())
        over = any_in(cv2.absdiff(rgb, prior_rgb).max(-1) > 3*257)
        self.totals["above_limit"] += int(mask.sum())
        self.totals["zero_crossing"] += int(crossings.sum())
        self.totals["channel_change_over_3"] += int(over.sum())
        self.totals["union"] += int((crossings | over).sum())
        self.totals["any_y_above_16"] += int(any_in(plane > 16).sum())
        self.totals["both_under_001_nit"] += int(np.sum(np.maximum(y[mask], py[mask]) < .01))


class SourceDetail(ShadowDetail):
    def _bands(self, codes, pcodes, y, py, still_other):
        super()._bands(codes, pcodes, y, py, still_other)
        lo = self.cfg["band_lower_codes"]
        top = codes.max(-1)
        selected = ((top >= lo["shadows"]) & (top < lo["midtones"]) & still_other & (y > 0) & (py > 0))
        if not selected.any():
            return
        def same(mask):
            return cv2.resize(mask.astype("f"), y.shape[::-1], interpolation=cv2.INTER_AREA)[selected] >= 1-1e-6
        bad = abs(np.log2(y[selected])-np.log2(py[selected])) > .10
        y_same = same(self.ycode == self.prev_ycode)
        rgb_same = same(cv2.absdiff(self.rgb, self.prev_rgb).max(-1) == 0)
        self.counts += [bad.sum(), (bad & y_same).sum(), (bad & rgb_same).sum()]


def assess(before, after):
    def temporal(row):
        return row["qa"]["measured"]["temporal"]
    failures = []
    if after["verdict"]["shadows"] != "PASS":
        failures.append("shadow")
    for band, verdict in before["verdict"].items():
        if verdict == "PASS" and after["verdict"][band] == "FAIL":
            failures.append("regression_" + band)
    if temporal(before)["cuts"] != temporal(after)["cuts"]:
        failures.append("cuts")
    counts = [temporal(r)["still_pixel_flicker"]["shadows"]["pixels"] for r in (before, after)]
    if abs(counts[1]-counts[0]) > .01*counts[0]:
        failures.append("support")
    changes = {}
    for key, limit in (("shadow_level_mae", .01), ("shadow_motion_p95", .02),
                       ("pu_-3ev", -.5), ("pu_+3ev", -.5)):
        if before[key] is None or after[key] is None:
            failures.append("unmeasured_" + key)
            continue
        changes[key] = after[key]-before[key]
        if (changes[key] > limit if limit > 0 else changes[key] < limit):
            failures.append(key)
    return dict(clip=before["clip"], baseline=before["p95"]["shadows"], candidate=after["p95"]["shadows"],
                counts=counts, changes=changes, failures=failures)


def check_controls(amendment, controls):
    failures = []
    for mode in ("flash", "blink", "corner"):
        row = controls[mode]
        if row["positive"] <= 0:
            raise ValueError("Missing transient support")
        if mode != "corner" and row["dimmed"]:
            failures.append(mode)
    if amendment >= 13 and controls["corner"]["affected_sequences"] > 20:
        failures.append("corner")
    return failures


def combined_screen(folder):
    """Keep the historical seven-clip summary separate from synthetic checks."""
    panel = json.loads((folder/"summary.json").read_text())
    controls = json.loads((folder/"controls.json").read_text())
    amendment = panel["amendment"]
    if amendment not in range(12,22) or len({row["clip"] for row in panel["rows"]}) != 7:
        raise ValueError("Unexpected shadow panel")
    failures = check_controls(amendment, controls)
    if amendment >= 16:
        recovery = json.loads((folder/"near-black-steps.json").read_text())
        expected = {(k,c) for k in ("rise","fall","blink") for c in (False,True)}
        if len(recovery) != 6 or {(r["kind"],r["cut"]) for r in recovery} != expected:
            raise ValueError("Missing recovery cases")
        if any(r["outside"] for r in recovery):
            failures.append("recovery")
    if amendment >= 17:
        background = json.loads((folder/"background-steps.json").read_text())
        if len(background) != 6 or {(r["kind"],r["cut"]) for r in background} != expected:
            raise ValueError("Missing background cases")
        if any(r["outside"] for r in background):
            failures.append("background")
    result = dict(amendment=amendment, panel_rejected=panel["rejected"], controls=controls,
                  control_failures=failures, rejected=bool(panel["rejected"] or failures))
    (folder/"combined.json").write_text(json.dumps(result,indent=2,allow_nan=False))
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("baseline", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--base", type=Path, default=Path("G:/datasets/g02_dev48_1_5"))
    p.add_argument("--jobs", type=int, default=4)
    p.add_argument("--residual", help="replay a scored clip by name to investigate residual errors")
    group = p.add_mutually_exclusive_group()
    group.add_argument("--relative", action="store_true", help="apply amendment 13 relative cap")
    group.add_argument("--anchored", action="store_true", help="apply amendment 12 mixed-area reduction")
    group.add_argument("--intermittent", action="store_true", help="apply amendment 11 transient reduction")
    group.add_argument("--local", action="store_true", help="apply amendment 3 near-black compensation")
    group.add_argument("--cap-only", action="store_true", help="amendment 14 relative cap with original slew limit")
    group.add_argument("--mixed", action="store_true", help="amendment 15 mixed-region step")
    group.add_argument("--moving", action="store_true", help="amendment 16 neighbor motion guard")
    group.add_argument("--independent", action="store_true", help="amendment 17 independent history")
    group.add_argument("--bounded", action="store_true", help="amendment 18 bounded history")
    group.add_argument("--immediate", action="store_true", help="amendment 19 release without tail")
    group.add_argument("--settled", action="store_true", help="amendment 20 release after two matching intervals")
    group.add_argument("--patch", action="store_true", help="amendment 21 release on settled 3x3 area")
    args = p.parse_args()
    args.bounded = args.bounded or args.immediate or args.settled or args.patch
    args.moving = args.moving or args.independent
    args.mixed = args.mixed or args.moving or args.bounded
    relative_cap = args.relative or args.cap_only or args.mixed
    apply_transient = args.intermittent or args.anchored or relative_cap
    cv2.setNumThreads(1)
    manifest = args.base.parent/"corpora/rudra_g02_dev48_1_5/manifest.jsonl"
    rows = dev.all_clips(args.base/"phase_a_manifest.jsonl")
    groups = json.loads((args.base/"g02_phase_a_clips.json").read_text())
    names = groups["fail"] + groups["control"]
    if len(names) != 7 or sorted(names) != sorted(map(dev.b0.clip_name, rows)):
        raise ValueError("Unexpected development clips")
    args.out.mkdir(exist_ok=True, parents=True)

    def run(row):
        name = dev.b0.clip_name(row)
        before = json.loads((args.baseline/f"{name}.24.shipped.json").read_text())
        prefix = args.base/f"{name}.24"
        cuts = json.loads(Path(str(prefix)+".shipped.part.mkv.json").read_text())["scene_cuts"]
        src = Path(str(prefix)+".sdr.mkv")
        raw = dev.decode_codes(Path(str(prefix)+".shipped.master.mkv"), 1280, 720).copy()
        rgb = decoded(src, (48,720,1280,3))
        y = np.frombuffer(subprocess.check_output(["ffmpeg","-v","error","-xerror","-i",src,"-vf",
                                                  "extractplanes=y","-f","rawvideo","-"]),np.uint8).reshape(48,720,1280)
        meter = SourceDetail()
        residual = ResidualDetail() if args.residual else None
        if residual is not None:
            from shadow_siting import read_planes
            chroma = read_planes(src, y.shape)[:,4:]
        meter.counts = np.zeros(3, dtype=np.int64)
        original_black = raw.max(-1) == 0 if apply_transient else None
        relative = dict(higher=0, lower=0) if relative_cap else None
        bounded = BoundedHistory(immediate=args.immediate, settled=args.settled, patch=args.patch) if args.bounded else None
        affected = 0
        state = None
        for i, (frame, code, plane, sp) in enumerate(zip(raw, rgb, y, row["sdr_frames"], strict=True)):
            meter.rgb, meter.ycode = code, plane
            source = cv2.cvtColor(cv2.imread(sp), cv2.COLOR_BGR2RGB)
            if residual is None:
                meter.add(LUT[frame].astype(np.float32), source_codes=source, frame_number=i)
            meter.prev_rgb, meter.prev_ycode = code, plane
            black = frame.max(-1) == 0
            if args.bounded:
                affected += bounded.apply(frame,rgb,y,original_black,cuts,i)
                state = bounded.filtered
            elif apply_transient and not args.independent:
                affected += intermittent(frame, code, plane, neighbors(i, cuts, rgb, y, original_black),
                                         anchored=args.anchored, relative=relative, moving=args.moving)
            if not args.bounded:
                state = correct(frame, code, plane, None if i in cuts else state, local=args.local,
                            preserve_positive=apply_transient, relative=args.relative, mixed=args.mixed)
            if args.independent:
                affected += intermittent(frame,code,plane,neighbors(i,cuts,rgb,y,original_black),
                                         relative=relative,moving=True,subcode=True)
            if (args.local or apply_transient) and not np.array_equal(black, frame.max(-1) == 0):
                raise ValueError(f"Black mask changed: {name} frame {i}")
            if residual is not None:
                residual.current_state = (*state[:3], LUT[frame] @ dev.W2020) if args.independent else state
                residual.chroma = chroma[i]
                residual.previous_chroma = chroma[max(i-1,0)]
                residual.add(LUT[frame].astype(np.float32), source_codes=source, frame_number=i)
                residual.previous_state = residual.current_state
        if residual is not None:
            saved = json.loads((args.out/(name+".json")).read_text())
            if dev.b0m.band_p95(residual.report()) != saved["score"]["p95"]:
                raise ValueError("Replay mismatch")
            prior = args.out/(name+".residual.json")
            if prior.exists():
                previous = json.loads(prior.read_text())
                if any(residual.totals[k] != v for k, v in previous.items()):
                    raise ValueError("Residual counts changed")
            destination = args.out/(name+".crossings.json") if prior.exists() else prior
            destination.write_text(json.dumps(residual.totals, indent=2))
            print(residual.totals)
            return
        if dev.b0m.band_p95(meter.report()) != before["p95"]:
            raise ValueError("Baseline mismatch: " + name)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/f"{name}.24.luma.master.mkv"
            subprocess.run(["ffmpeg","-v","error","-f","rawvideo","-pix_fmt","rgb48le","-s","1280x720",
                            "-r","24","-i","-","-threads","2","-c:v","ffv1","-level","3","-pix_fmt","gbrp16le",path],
                           input=raw.tobytes(), check=True)
            del raw, rgb, y
            after = dev.score_one(Path(tmp),manifest,row,24,"luma")
        result = assess(before, after)
        if apply_transient:
            result["intermittent_samples"] = affected
            if relative_cap:
                result["relative_to_fixed"] = bounded.counts if args.bounded else relative
        result["above_limit"], result["same_y"], result["same_rgb"] = meter.counts.tolist()
        (args.out/(name+".json")).write_text(json.dumps(dict(result=result,score=after),allow_nan=False))
        print(name, result["baseline"], result["candidate"], result["failures"], flush=True)
        return result

    if args.residual:
        selected, = [r for r in rows if dev.b0.clip_name(r) == args.residual]
        return run(selected)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(run, sorted(rows, key=lambda r: names.index(dev.b0.clip_name(r)))))
    means = {k:float(np.mean([r["changes"][k] for r in results])) for k in ("pu_-3ev","pu_+3ev")}
    rejected = any(r["failures"] for r in results) or min(means.values()) < -.10
    amendment = next(k for k, enabled in ((21,args.patch), (20,args.settled), (19,args.immediate), (18,args.bounded), (17,args.independent), (16,args.moving), (15,args.mixed), (14,args.cap_only), (13,args.relative), (12,args.anchored),
                                          (11,args.intermittent), (3,args.local), (2,True)) if enabled)
    (args.out/"summary.json").write_text(json.dumps(dict(amendment=amendment,rows=results,means=means,rejected=rejected),indent=2))
    if amendment >= 12:
        if not (args.out/"controls.json").exists():
            print("Incomplete screen, run matching synthetic controls")
            return
        rejected = combined_screen(args.out)["rejected"]
    print("Reject" if rejected else "Development screen only", means)


if __name__ == "__main__":
    main()
