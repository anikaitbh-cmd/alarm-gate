# The locked model (shared + per-type boosted trees, averaged), 10 x 5-fold CV, on features from the C code.
# Usage: cv.py SEED (0..9), then cv_report.py. Goal: most false quieted with <=1% true quieted (5 s hold).
# Threshold from inner out-of-fold scores in training folds only. "held" = threshold set on the max score over the hold.
import pickle, warnings, sys, numpy as np; warnings.filterwarnings('ignore')
from sklearn.model_selection import StratifiedKFold
from sklearn.ensemble import ExtraTreesClassifier, HistGradientBoostingClassifier
from sklearn.metrics import roc_auc_score
d = pickle.load(open('feats2.pkl','rb')); types = sorted({o[1] for o in d}); n = len(d); names = [o[0] for o in d]
y = np.array([o[2] for o in d]).astype(int); ty = np.array([types.index(o[1]) for o in d]); oh = np.eye(len(types))[ty]; strat = ty*2+y
lng = np.array([len(o[3]) == 6 for o in d])
g = lambda o, t: o[3][min(t, len(o[3])-1)]
OLD = [np.hstack([np.array([g(o,t)[0] for o in d], float), oh]) for t in range(6)]
ALL = [np.hstack([np.array([g(o,t)[0]+g(o,t)[3] for o in d], float), oh]) for t in range(6)]
for A in (OLD, ALL):
    for x in A: x[~np.isfinite(x)] = np.nan
fill = lambda x: np.nan_to_num(x, nan=-9.)
H = lambda s: HistGradientBoostingClassifier(max_iter=150, learning_rate=.05, max_leaf_nodes=8, l2_regularization=1, random_state=s)
E = lambda s: ExtraTreesClassifier(300, min_samples_leaf=3, max_features=.3, random_state=s, n_jobs=-1)
def shared(XS, mk, s, tr, te, f=lambda x: x): m = mk(s).fit(f(XS[0][tr]), y[tr]); return np.array([m.predict_proba(f(x[te]))[:,1] for x in XS])
def pertype(XS, mk, s, tr, te, f=lambda x: x):
    P = np.ones((6, len(te)))
    for k in range(len(types)):
        a, b = tr[ty[tr]==k], ty[te]==k
        if min(np.bincount(y[a], minlength=2)) < 5 or not b.any(): continue   # too few of one kind: always sound
        m = mk(s).fit(f(XS[0][a]), y[a]); P[:, b] = [m.predict_proba(f(x[te][b]))[:,1] for x in XS]
    return P
base = {'shared': lambda s,a,b: shared(ALL,H,s,a,b), 'per-type': lambda s,a,b: pertype(ALL,H,s,a,b)}
mix = {'blend': ('shared', 'per-type')}
cols = list(base)+list(mix); R = 10; SEEDS = [int(a) for a in sys.argv[1:]]
Q = {(c, h): [np.zeros((R, n)), np.zeros((R, n))] for c in cols for h in ('t0','held')}; auc = {c: [] for c in cols}; scores = {}
for s in SEEDS:
    for tr, te in StratifiedKFold(5, shuffle=True, random_state=s).split(oh, strat):
        I = {c: np.zeros((6, len(tr))) for c in base}
        for a, b in StratifiedKFold(5, shuffle=True, random_state=100+s).split(tr, strat[tr]):
            for c in base: I[c][:, b] = base[c](s, tr[a], tr[b])
        O = {c: base[c](s, tr, te) for c in base}
        for c, m in mix.items(): I[c] = np.mean([I[k] for k in m], 0); O[c] = np.mean([O[k] for k in m], 0)
        for c in cols:
            auc[c].append(roc_auc_score(y[te], O[c][0])); T = y[tr]==1
            for h, v in (('t0', I[c][0][T]), ('held', I[c].max(0)[T & lng[tr]])):
                th = np.sort(v)[int(.01*len(v))]
                Q[c,h][0][s, te] = O[c][0] < th; Q[c,h][1][s, te] = (O[c] < th).all(0)
    print('repeat', s, flush=True)
pickle.dump({k: [v[0][SEEDS], v[1][SEEDS]] for k, v in Q.items()}, open('cv_%d.pkl' % SEEDS[0], 'wb'))
