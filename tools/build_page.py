"""web/nurse.html + the list of replayable records -> web/index.html (what gatewayd serves). Record names and alarm types only:
the experts' true/false labels never go on the target."""
import json, struct, pathlib
root = pathlib.Path(__file__).resolve().parent.parent; by = {}
for r in (root/'data/long.txt').read_text().split():
    by.setdefault(struct.unpack('<4si', open(root/f'data/rec/{r}.agr', 'rb').read(8))[1], []).append(r)
h = (root/'web/nurse.html').read_text(); a, b = h.index('/*RECORDS*/'), h.index('/*END*/')
(root/'web/index.html').write_text(h[:a] + json.dumps(by, separators=(',', ':')) + h[b+7:]); print({k: len(v) for k, v in by.items()})
