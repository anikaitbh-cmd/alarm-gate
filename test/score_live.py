"""Live run on QNX (evidence/live_375.csv) against the experts' labels and the host's expected decisions."""
import csv, pickle, collections
d = {o[0]: (o[1], bool(o[2])) for o in pickle.load(open('data/cv/feats2.pkl', 'rb'))}; exp = pickle.load(open('data/expected.pkl', 'rb'))
R = [r for r in csv.DictReader(l for l in open('evidence/live_375.csv') if ',' in l) if r['record'] in d]
print(len(R), 'records,', len({r['record'] for r in R}), 'distinct'); n = collections.Counter(); bad = []; quiet = []
for r in R:
    t, true = d[r['record']]; q = r['outcome'] == 'UNCONFIRMED'; n[t, true, q] += 1; n['all', true, q] += 1; e = exp[r['record']]
    want = t not in ('Tachycardia', 'Asystole') and len(e) == 6 and all(e)
    if q != want: bad.append((r['record'], t, true, r['outcome'], r['why'], r['passes'], e))
    if q and true: quiet.append(r['record'])
for t in sorted({k[0] for k in n}): print(f"{t:28s} false quieted {n[t,False,True]}/{n[t,False,True]+n[t,False,False]}   true quieted {n[t,True,True]}/{n[t,True,True]+n[t,True,False]}")
s = sorted(int(r['alarm_to_sound_ms']) for r in R if d[r['record']][1] and r['outcome'] == 'SOUNDING')
if s: print('delay on true alarms that sounded, ms: median', s[len(s)//2], '90th pct', s[int(.9*len(s))], 'max', s[-1])
c = sorted(float(r['slowest_check_ms']) for r in R if float(r['slowest_check_ms'] or 0) > 0)
if c: print('slowest check per alarm, ms: median', c[len(c)//2], 'max', c[-1])
print('why sounded:', collections.Counter(r['why'] for r in R if r['outcome'] == 'SOUNDING')); print('true alarms quieted:', quiet); print('differs from the host:', bad)
