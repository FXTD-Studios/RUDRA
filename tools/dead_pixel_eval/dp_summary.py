import json, os, sys
seqs = sys.argv[1:] or ["02V", "07V", "01V", "02V_static", "03V_static"]
print("| shot | sensor | delivery | obvious found, 4 Dec | obvious found, now | visible found, 4 Dec | visible found, now | false (no faults planted), 4 Dec / now | now: marked could be the scene (true / false) |")
print("|---|---|---|---|---|---|---|---|---|")
tot = {"o": [0, 0, 0], "v": [0, 0, 0], "fo": 0, "fn": 0}
for s in seqs:
    fo, fn = f"res_orig_{s}.json", f"res_new_{s}.json"
    if not (os.path.exists(fo) and os.path.exists(fn)): continue
    o = {(r["model"], r["delivery"]): r for r in json.load(open(fo))}
    n = {(r["model"], r["delivery"]): r for r in json.load(open(fn))}
    for k in n:
        if k not in o: continue
        a, b = o[k], n[k]
        print(f"| {s} | {'Bayer, debayered' if k[0]=='bayer' else 'pixel-sharp'} | {k[1]} | {a['found_obvious']}/{a['obvious']} | {b['found_obvious']}/{b['obvious']} | "
              f"{a['found_visible']}/{a['visible']} | {b['found_visible']}/{b['visible']} | {a['false_on_clean']} / {b['false_on_clean']} | "
              f"{b.get('true_marked_still',0)} / {b.get('clean_marked_still',0)} |")
        tot["o"][0] += a["found_obvious"]; tot["o"][1] += b["found_obvious"]; tot["o"][2] += b["obvious"]
        tot["v"][0] += a["found_visible"]; tot["v"][1] += b["found_visible"]; tot["v"][2] += b["visible"]
        tot["fo"] += a["false_on_clean"]; tot["fn"] += b["false_on_clean"]
print(f"\nTotal obvious: 4 Dec {tot['o'][0]}/{tot['o'][2]} ({100*tot['o'][0]/max(1,tot['o'][2]):.0f} %), now {tot['o'][1]}/{tot['o'][2]} ({100*tot['o'][1]/max(1,tot['o'][2]):.0f} %); "
      f"visible: 4 Dec {tot['v'][0]}/{tot['v'][2]}, now {tot['v'][1]}/{tot['v'][2]}; false on clean: 4 Dec {tot['fo']}, now {tot['fn']}")
