"""PhysioNet/CinC 2015 record -> flat binary for the QNX target. Usage: wfdb2bin.py DATA OUT"""
import sys, os, struct, numpy as np, wfdb
TYPES = ['Asystole', 'Bradycardia', 'Tachycardia', 'Ventricular_Flutter_Fib', 'Ventricular_Tachycardia']
D, O = sys.argv[1:3]; os.makedirs(O, exist_ok=True)
for line in open(f'{D}/ALARMS'):
    p = line.strip().split(',')
    if len(p) != 3: continue
    r = wfdb.rdrecord(f'{D}/{p[0]}', physical=False); assert r.fs == 250 and r.n_sig <= 4, p[0]
    h = struct.pack('<4siii16s', b'AGR1', TYPES.index(p[1]), r.n_sig, r.sig_len, p[0].encode())
    for i in range(4):
        h += struct.pack('<8sdd', r.sig_name[i].upper().encode(), r.adc_gain[i], r.baseline[i]) if i < r.n_sig else bytes(24)
    open(f'{O}/{p[0]}.agr', 'wb').write(h + r.d_signal.astype('<i2').tobytes())
