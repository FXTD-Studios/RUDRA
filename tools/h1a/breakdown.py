"""H1a: break B0 v2's per-clip PU21 scores down by the SDR look that made each clip and by scene kind.
Reads only B0 v2's stored scores and the corpus meta JSONs; renders and scores nothing.
  python tools/h1a/breakdown.py B0_SCORES.jsonl MANIFEST.jsonl META_DIR OUT_DIR"""
import json, os, re, sys, statistics as st, collections

def kind_of(scene):
    m = re.match(r'(DayEnvironment|DaySky|EveningEnvironment|EveningSky|NightEnvironment|NightSky|IndoorEnvironment)', scene)
    return m.group(1) if m else 'other'

def load(scores_path, manifest_path, meta_dir):
    scores = {}
    for l in open(scores_path):
        r = json.loads(l); scores[r['clip']] = r
    rows = []
    for l in open(manifest_path):
        c = json.loads(l)
        cid = c['clip_id'].replace(':', '_')
        if cid not in scores: continue
        r = scores[cid]
        meta = json.load(open(os.path.join(meta_dir, c['sdr_frames'][0].replace('\\', '/').split('/')[-1].replace('.png', '.json'))))
        s = meta['sdr_render']; d = s.get('damage') or {}
        qa = r.get('qa') or {}
        spf = (((qa.get('measured') or {}).get('temporal') or {}).get('still_pixel_flicker') or {})
        rows.append(dict(
            clip=cid, scene=r['scene'], kind=kind_of(r['scene']),
            path=s['path'], render_ev=s.get('render_ev'), grade=s.get('grade'), oetf=s.get('oetf'),
            params=s.get('params'), codec=d.get('codec'), bpp=d.get('bpp'), resize=d.get('resize'),
            peak_nits=meta.get('peak_nits'), clipped_frac0=meta.get('clipped_fraction'),
            src_clipped_share=((qa.get('source') or {}).get('clipped_share_mean')),
            maxcll=((qa.get('measured') or {}).get('luminance') or {}).get('maxcll'),
            pu_m3=r.get('pu_-3ev'), pu_p3=r.get('pu_+3ev'), verdict=qa.get('verdict'),
            flick={b: (spf.get(b) or {}).get('p95') for b in ('shadows', 'midtones', 'highlights', 'clipped')}))
    return rows

def summ(rows, key):
    g = collections.defaultdict(list)
    for r in rows: g[key(r)].append(r)
    out = []
    for k, v in g.items():
        p3 = [r['pu_p3'] for r in v if r['pu_p3'] is not None]
        m3 = [r['pu_m3'] for r in v if r['pu_m3'] is not None]
        if not p3: continue
        out.append(dict(group=k, clips=len(v), scored=len(p3), p3_mean=st.mean(p3), p3_median=st.median(p3), p3_worst=min(p3),
                        m3_mean=st.mean(m3) if m3 else None, under_30=sum(x < 30 for x in p3)))
    return sorted(out, key=lambda x: x['p3_mean'])

def bucket(x, edges):
    if x is None: return 'n/a'
    for e in edges:
        if x < e: return f'< {e:g}'
    return f'>= {edges[-1]:g}'

def table(title, rows):
    s = [f'### {title}', '', '| group | clips | +3 EV mean | +3 EV median | +3 EV worst | clips under 30 dB | -3 EV mean |', '|---|---|---|---|---|---|---|']
    for r in rows:
        s.append(f"| {r['group']} | {r['scored']} | {r['p3_mean']:.1f} | {r['p3_median']:.1f} | {r['p3_worst']:.1f} | {r['under_30']} | {r['m3_mean']:.1f} |")
    return '\n'.join(s) + '\n'

if __name__ == '__main__':
    scores, manifest, meta_dir, out = sys.argv[1:5]
    os.makedirs(out, exist_ok=True)
    rows = load(scores, manifest, meta_dir)
    with open(os.path.join(out, 'h1a_rows.jsonl'), 'w') as f:
        for r in rows: f.write(json.dumps(r) + '\n')
    res = dict(
        by_path=summ(rows, lambda r: r['path']),
        by_kind=summ(rows, lambda r: r['kind']),
        by_codec=summ(rows, lambda r: r['codec'] or 'none'),
        by_bpp=summ(rows, lambda r: bucket(r['bpp'], [0.05, 0.1, 0.2, 0.4])),
        by_render_ev=summ(rows, lambda r: bucket(r['render_ev'], [-1, -0.5, 0, 0.5, 1])),
        by_src_clipped=summ(rows, lambda r: bucket(r['src_clipped_share'], [0.0005, 0.002, 0.01, 0.05])),
        by_peak=summ(rows, lambda r: bucket(r['peak_nits'], [1000, 4000, 16000, 64000])),
        by_grade=summ(rows, lambda r: 'graded' if r['grade'] else 'no grade'),
        by_path_kind=summ(rows, lambda r: f"{r['path']} / {'sky' if 'Sky' in r['kind'] else 'environment'}"),
    )
    json.dump(res, open(os.path.join(out, 'h1a_summary.json'), 'w'), indent=1)
    md = [table(k.replace('by_', 'by ').replace('_', ' '), v) for k, v in res.items()]
    open(os.path.join(out, 'h1a_tables.md'), 'w').write('\n'.join(md))
    print('\n'.join(md))
