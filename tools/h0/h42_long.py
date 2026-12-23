"""Extended scene 19 replay. Check identical first nine source frames."""
from tools.h0.h42_error import prev,a,trial,np,Path,json,REG,trace


def main(root,out,*,module=prev,arms=('adjacent',)):
    meta=json.loads((root/"manifest.json").read_bytes())
    cli=a.screen.digest(a.screen.b0.CLI)
    if cli!=meta["cli"]:
        raise ValueError("Changed native binary")
    job=a.panel()[19]
    old=[r for r in meta["rows"] if r["clip"].startswith("19_")]
    if len(old)!=2 or any(r["scene"]!=job[0] for r in old):
        raise ValueError("Scene drift")
    out.mkdir()
    a.screen.dump(out/(a.screen.DEFAULT+".json"),dict(analytic=True,source_curve=a.screen.DEFAULT))
    def evaluate(*arrays):
        r=next(records)
        cached=trial.panel.load(root/r["clip"]/"inputs",r["hashes"])
        identical=[np.array_equal(x[:9],y) for x,y in zip(arrays,cached,strict=True)]
        if len(arrays[0])!=33 or not all(identical):
            raise ValueError((r["clip"],identical))
        outputs={k:module.render(*arrays[:2],k) for k in arms}
        score=a.measure(*arrays,arms=arms,candidates=outputs)
        if module is not prev:
            return dict(score,checks={k:a.h9_report.temporal(score["shipped"],score[k]) for k in arms},
                        fidelity=trial.fidelity(arrays,outputs))
        output=outputs["adjacent"]
        return dict(score,checks=a.h9_report.temporal(score["shipped"],score["adjacent"]),
                    diagnosis=trace(arrays,output),fidelity=trial.fidelity(arrays,{"adjacent":output}))
    records=iter(old)
    rows=a.run_scene(out,(19,job),evaluate,frame_count=33)
    if len(rows)!=2 or any("checks" not in r for r in rows):
        raise ValueError("Lost views")
    a.screen.dump(out/"result.json",dict(rows=rows,frames=33,cli=cli,source=a.screen.digest(job[1]),
        registration=a.screen.digest(module.REG),manifest=a.screen.digest(root/"manifest.json")))


if __name__=="__main__":
    import sys
    main(*map(Path,sys.argv[1:]))
