"""C features vs the Python training features. Usage: compare.py dump.bin feats2.pkl"""
import sys, pickle, struct, numpy as np
P = {o[0]: np.array([r[0]+r[3] for r in o[3]], float) for o in pickle.load(open(sys.argv[2], 'rb'))}
b = open(sys.argv[1], 'rb').read(); i = 0; bad = {}; nrec = cells = worst = 0; br = set()
while i < len(b):
    n = b[i:i+16].rstrip(b'\0').decode(); T, = struct.unpack_from('<i', b, i+16); i += 20
    C = np.frombuffer(b, '<f8', T*159, i).reshape(T, 159); i += T*159*8; p = P[n].copy(); p[~np.isfinite(p)] = np.nan
    assert p.shape == C.shape, (n, p.shape, C.shape)
    d = np.where(np.isnan(p) & np.isnan(C), 0, np.abs(p-C)/(1e-6+np.abs(p))); d[np.isnan(d)] = 9; nrec += 1; cells += d.size
    for t, k in zip(*np.where(d > 1e-6)): bad.setdefault(int(k), []).append((n, int(t), float(p[t, k]), float(C[t, k]))); br.add(n)
print(f'{nrec} records, {cells} values, {sum(map(len, bad.values()))} differ by more than 1e-6 relative, in {len(br)} records')
for k, v in sorted(bad.items()): print(k, len(v), v[:2])
