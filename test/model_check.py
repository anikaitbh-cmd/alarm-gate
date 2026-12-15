"""C model vs scikit-learn, every record and check. Usage: model_check.py modeldump_binary (or - to only write rows)"""
import pickle, struct, subprocess, sys, numpy as np
d = pickle.load(open('data/cv/feats2.pkl','rb')); P = pickle.load(open('data/cv/pyscores.pkl','rb')); T = sorted({o[1] for o in d})
rows = b''.join(struct.pack('<16sii159d', o[0].encode(), T.index(o[1]), 0, *map(float, c[0]+c[3])) for o in d for c in o[3])
open('data/rows.bin','wb').write(rows)
out = open(sys.argv[2]).read() if len(sys.argv) > 2 else subprocess.run([sys.argv[1]], input=rows, capture_output=True).stdout.decode()
C = [l.split() for l in out.split('\n') if l]; want = [(o[0], s, P[o[0]][1]) for o in d for s in P[o[0]][0]]
assert len(C) == len(want), (len(C), len(want)); e = [abs(float(c[2])-w[1]) for c, w in zip(C, want)]
flip = sum((float(c[2]) < float(c[3])) != (w[1] < w[2]) for c, w in zip(C, want)); assert all(c[0] == w[0] for c, w in zip(C, want))
print(len(C), 'scores, max difference %.2g, decisions that flip %d' % (max(e), flip))
lab = {o[0]: o[2] for o in d}; q = {}
for c in C: q.setdefault(c[0], []).append(float(c[2]) < float(c[3]))
L = {n: all(v) for n, v in q.items() if len(v) == 6}; print('held-out, 5 s hold: false quieted %d/%d, true quieted %d/%d' % (sum(L[n] for n in L if not lab[n]), sum(not lab[n] for n in L), sum(L[n] for n in L if lab[n]), sum(lab[n] for n in L)), [n for n in L if L[n] and lab[n]])
pickle.dump({n: v for n, v in q.items()}, open('data/expected.pkl','wb'))
