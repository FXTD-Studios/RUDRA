import os
REPO = os.environ.get('RUDRA_REPO', os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')))   # this checkout
import json, collections, numpy as np
t = json.load(open(os.path.join(REPO, 'reports/step26b/test.json')))
rec = {json.loads(l)['id']: json.loads(l) for l in open(os.path.join(REPO, 'configs/step26b_reflection_test_recipes.jsonl')) if l.strip()}
rows = t['rows']; s = t['summary']
print('tool summary:', {k: s[k] for k in ('clips', 'mean_diff', 'ci95', 'better_share', 'ratio', 'no_pane_clips', 'no_pane_change', 'shots_off')})
pane = [r for r in rows if r['pane'] and 'err_master' in r]
nop = [r for r in rows if not r['pane']]
scene = lambda s: s.split(':')[1]
# reproduce the tool's bootstrap exactly
d = np.array([p['err_base'] - p['err_master'] for p in pane])
rng = np.random.default_rng(20261211)
means = d[rng.integers(0, len(d), (10000, len(d)))].mean(1)
print('reproduced iid CI:', np.quantile(means, [0.025, 0.975]).round(4), 'mean', d.mean().round(4), 'better', (d < 0).mean().round(3))
off = [r for r in rows if not r['on']]
print('off clips:', len(off), 'of which pane-with-vis', sum(1 for r in off if r['pane'] and 'err_master' in r), 'no-pane', sum(1 for r in off if not r['pane']))
print('pane clips without vis:', [r['id'] for r in rows if r['pane'] and 'err_master' not in r])
# no-pane: on vs off
print('no-pane change (all 16):', np.mean([r['change_inside'] for r in nop]).round(4),
      ' on only:', np.mean([r['change_inside'] for r in nop if r['on']]).round(4), 'n_on', sum(r['on'] for r in nop),
      ' max', max(r['change_inside'] for r in nop))
print('no-pane per clip:', sorted([(round(r['change_inside'], 4), r['on'], scene(rec[r['id']]['plate'])) for r in nop], reverse=True))
# cluster bootstrap by plate scene, and by plate+reflected scene (multi-way: resample scenes, keep clips whose scenes are all drawn)
pl = [scene(rec[p['id']]['plate']) for p in pane]; rf = [scene(rec[p['id']]['reflected']) for p in pane]
def cluster_boot(keys, draws=10000, seed=20261211):
    g = collections.defaultdict(list)
    for i, k in enumerate(keys): g[k].append(i)
    groups = list(g.values()); rng = np.random.default_rng(seed); out = []
    for _ in range(draws):
        pick = rng.integers(0, len(groups), len(groups))
        idx = [i for j in pick for i in groups[j]]
        out.append(d[idx].mean())
    return np.quantile(out, [0.025, 0.975]), len(groups)
ci, ng = cluster_boot(pl); print('cluster by plate scene: groups', ng, 'CI', ci.round(4))
# two-way: union-find connected components over shared plate/reflected scenes
parent = {}
def f(x):
    parent.setdefault(x, x)
    while parent[x] != x: parent[x] = parent[parent[x]]; x = parent[x]
    return x
def u(a, b): parent[f(a)] = f(b)
for a, b in zip(pl, rf): u('S:' + a, 'S:' + b)
comp = [f('S:' + a) for a in pl]
ci2, ng2 = cluster_boot(comp); print('cluster by connected scene component (plate or reflection shared): groups', ng2, 'CI', ci2.round(4))
# two-way pigeonhole bootstrap (Owen 2007): resample plate scenes and reflected scenes independently, weight = product of multiplicities
P = sorted(set(pl)); R = sorted(set(rf)); pi = {k: i for i, k in enumerate(P)}; ri = {k: i for i, k in enumerate(R)}
rng = np.random.default_rng(1); out = []
for _ in range(10000):
    wp = np.bincount(rng.integers(0, len(P), len(P)), minlength=len(P)); wr = np.bincount(rng.integers(0, len(R), len(R)), minlength=len(R))
    wt = np.array([wp[pi[a]] * wr[ri[b]] for a, b in zip(pl, rf)], float)
    if wt.sum() > 0: out.append((wt * d).sum() / wt.sum())
print('pigeonhole two-way bootstrap CI:', np.quantile(out, [0.025, 0.975]).round(4))
# better share CI (clip-level vs scene-level)
b = (d < 0).astype(float)
rng = np.random.default_rng(2); bs = b[rng.integers(0, len(b), (10000, len(b)))].mean(1)
print('better_share', b.mean().round(3), 'iid CI', np.quantile(bs, [0.025, 0.975]).round(3), ' P(share>=0.6 under iid boot)=', (bs >= 0.6).mean())
# the "on" subset only
don = np.array([p['err_base'] - p['err_master'] for p in pane if p['on']])
print('on-only pane clips', len(don), 'mean diff', don.mean().round(4), 'better', (don < 0).mean().round(3), 'ratio', (np.mean([p['err_base'] for p in pane if p['on']]) / np.mean([p['err_master'] for p in pane if p['on']])).round(3))
print('clips where Base WORSE than master:', sorted([(round(p['err_base'] - p['err_master'], 4), p['id']) for p in pane if p['err_base'] > p['err_master']], reverse=True))
