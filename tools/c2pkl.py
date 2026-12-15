"""featdump output -> the pickle layout the CV script reads, so the model trains on exactly what the C code computes."""
import sys, pickle, struct, numpy as np
d, lab, out = sys.argv[1:]; L = {p[0]: (p[1], p[2] == '1') for p in (l.strip().split(',') for l in open(lab)) if len(p) == 3}
b = open(d, 'rb').read(); i = 0; R = {}
while i < len(b):
    n = b[i:i+16].rstrip(b'\0').decode(); T, = struct.unpack_from('<i', b, i+16); i += 20
    C = np.frombuffer(b, '<f8', T*159, i).reshape(T, 159); i += T*159*8; R[n] = [(list(r[:52]), None, None, list(r[52:])) for r in C]
pickle.dump([(n, *L[n], R[n]) for n in L], open(out, 'wb'))
