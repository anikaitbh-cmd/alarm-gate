"""Join cv_*.pkl and print the locked model's numbers."""
import pickle, numpy as np
d = pickle.load(open('feats2.pkl', 'rb')); Q = [pickle.load(open(f'cv_{s}.pkl', 'rb')) for s in range(10)]
y = np.array([o[2] for o in d]).astype(int); T = np.array([o[1] for o in d]); L = np.array([len(o[3]) == 6 for o in d])
for c in ('shared', 'per-type', 'blend'):
    q0, q5 = [np.vstack([q[c, 't0'][i] for q in Q]) for i in (0, 1)]
    def show(lab, q, m):
        f, t = 100*q[:, m & (y == 0)].mean(1), q[:, m & (y == 1)].sum(1).astype(int)
        print(f'{c:9s} {lab:30s} false quieted {f.mean():.1f}% ({f.min():.0f}-{f.max():.0f}) of {(m & (y==0)).sum()}  true {t.mean():.1f}/{(m & (y==1)).sum()} {t.tolist()}')
    show('no hold, all 750', q0, np.ones(len(d), bool)); show('5 s hold', q5, L); show('5 s hold, asystole excluded', q5 * (T != 'Asystole'), L)
    for t in sorted(set(T)): show('  5 s hold ' + t, q5, L & (T == t)) if c == 'blend' else None
print('true quieted under the hold, times of 10:', {d[j][0]: int(q5[:, j].sum()) for j in np.where(L & (y == 1) & (q5.sum(0) > 0))[0]})
