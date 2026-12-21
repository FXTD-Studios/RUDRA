"""Check real signal loss on controlled dark flashes, blinks and moving corners."""
import argparse
import hashlib
import json
from pathlib import Path
import tempfile

import numpy as np

from shadow_luma import BoundedHistory, correct, intermittent, neighbors, LUT
from shadow_temporal import stimuli, decoded, dev, encode, read_planes


def check(cli, tmp, *, anchored=False, relative=False, cap_only=False, mixed=False, moving=False, bounded=False, independent=False, immediate=False, settled=False, patch=False):
    if hashlib.sha256(cli.read_bytes()).hexdigest() != "639f3de47cc64ce54408c20df3103337fb5f185b506a24218e2d926ca43762a5":
        raise ValueError("CLI changed")
    src, boundaries, kinds = stimuli()
    path = tmp/"controls.mkv"
    movie = tmp/"master.mkv"
    encode(path, src, "yuv420p")
    rgb = decoded(path, src.shape)
    y = read_planes(path, src.shape[:3])[:, :4].reshape(src.shape[:3])
    dev.b0.run([str(cli), "video", "-", str(path), "--output", str(movie), "--format", "ffv1rgb16",
                "--grade", str(dev.b0.GRADE), "--input-transfer", "rec709", "--input-primaries", "rec709"])
    report = json.loads(Path(str(movie)+".json").read_text())
    cuts = set(boundaries).union(report["scene_cuts"])
    base = dev.decode_codes(movie, 64, 64)
    if base.shape != src.shape:
        raise ValueError("Frame count mismatch")
    black = base.max(-1) == 0
    out = base.copy()
    history = BoundedHistory(immediate=immediate,settled=settled,patch=patch) if bounded else None
    state = None
    counts = dict(higher=0,lower=0) if relative or cap_only or mixed else None
    for i, frame in enumerate(out):
        if bounded:
            history.apply(frame,rgb,y,black,cuts,i)
            continue
        if not independent:
            intermittent(frame, rgb[i], y[i], neighbors(i, cuts, rgb, y, black), anchored=anchored, relative=counts, moving=moving)
        state = correct(frame, rgb[i], y[i], None if i in cuts else state, preserve_positive=True, relative=relative, mixed=mixed)
        if independent:
            intermittent(frame, rgb[i], y[i], neighbors(i, cuts, rgb, y, black), relative=counts, moving=True,subcode=True)
    np.testing.assert_array_equal(out.max(-1)==0, black)
    old, new = (LUT[a] @ dev.W2020 for a in (base, out))
    visible = (src.max(-1)>0) & ~black
    results = {}
    for mode in sorted(set(kinds)):
        select = visible & (np.array(kinds)==mode)[:,None,None]
        changed = select & (new < old * 2**-.10)
        results[mode] = dict(positive=int(select.sum()), dimmed=int(changed.sum()),
                             affected_sequences=int(changed.reshape(-1,3,64,64).any((1,2,3)).sum()),
                             energy_retained=float(new[select].sum()/old[select].sum()))
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli",type=Path)
    parser.add_argument("out",type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--anchored", action="store_true")
    group.add_argument("--relative", action="store_true")
    group.add_argument("--cap-only", action="store_true")
    group.add_argument("--mixed", action="store_true")
    group.add_argument("--moving", action="store_true")
    group.add_argument("--independent", action="store_true")
    group.add_argument("--bounded",action="store_true")
    group.add_argument("--immediate",action="store_true")
    group.add_argument("--settled",action="store_true")
    group.add_argument("--patch",action="store_true")
    args = parser.parse_args()
    args.bounded = args.bounded or args.immediate or args.settled or args.patch
    args.moving = args.moving or args.independent
    with tempfile.TemporaryDirectory() as tmp:
        results = check(args.cli.resolve(), Path(tmp), anchored=args.anchored, relative=args.relative, cap_only=args.cap_only, mixed=args.mixed or args.moving, moving=args.moving, bounded=args.bounded, independent=args.independent, immediate=args.immediate, settled=args.settled, patch=args.patch)
    print(results)
    args.out.write_text(json.dumps(results, indent=2))
