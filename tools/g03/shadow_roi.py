"""G03 39. Compare two allocations from one filtered HLG stream."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from consensus_trial import filtered
from lossless_check import digest
from paired_proxy import prepare, finish
from plane_rmse import decode, run
from preencode import g
from roi_trial import regions, filters
from small_transform import configure, verify_headers
from spatial_trial import pooled, deep


def trial(root, precision=False):
    fmt = "hlg"
    master,feed,_,_,controls = prepare(root,fmt,"allocation39")
    func = deep if precision else pooled
    mask = regions(feed,fmt,band=(74,94))
    if not mask.any():
        raise ValueError("Empty ROI")
    paths = []
    labels = []
    with tempfile.TemporaryDirectory(dir=root/"proxy") as tmp:
        raw = Path(tmp)/"filtered.yuv"
        with raw.open("xb") as f:
            for frame,_ in filtered(decode(feed),fmt,func):
                f.write(frame.tobytes())
        if raw.stat().st_size != 300*1920*1080*3:
            raise ValueError("Incomplete filtered feed")
        for offset in ((-9,0) if precision else (9,0)):
            label = f"alloc40m{abs(offset)}" if precision else f"alloc39q{offset}"
            labels.append(label)
            _,_,path,cmd,_ = prepare(root,fmt,label)
            paths.append(path)
            configure(cmd,path,True)
            i = cmd.index("-x265-params")+1
            cmd[i] = cmd[i].replace("aq-mode=0","aq-mode=1:aq-strength=0.1:qg-size=16")
            cmd[cmd.index("-v")+1] = "warning"
            cmd[cmd.index("rgb48le")] = "yuv420p10le"
            cmd[cmd.index("-i")+1] = str(raw)
            graph = path.with_suffix(".vf")
            tags = "setparams=range=limited:color_primaries=bt2020:color_trc=arib-std-b67:colorspace=bt2020nc"
            graph.write_text(",".join([tags,*filters(mask,offset)]))
            i = cmd.index("-vf")
            cmd[i:i+2] = ["-/filter:v",str(graph)]
            cmd.insert(1,"-noauto_conversion_filters")
            log = path.with_suffix(".log")
            with log.open("x") as stream:
                subprocess.run(cmd,stderr=stream,check=True,env=g.b0.cli_env())
            warnings = log.read_text(errors="replace").lower()
            if any(x in warnings for x in ("unknown option","unknown parameter","roi ignored","skipping roi","skipping regions")):
                raise ValueError(warnings)
            verify_headers(path,True)
            finish(master,path,fmt,controls,roi_blocks=int(mask.sum()),offset=offset)
    if digest(paths[0]) == digest(paths[1]):
        raise ValueError("ROI had no decoded effect")
    run(root,fmt,variants=labels)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--precision",action="store_true")
    args = parser.parse_args()
    trial(args.root.resolve(),args.precision)
