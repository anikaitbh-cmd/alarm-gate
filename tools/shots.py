"""python3 tools/shots.py OUTDIR URL: one screenshot per alarm phase as the replay reaches it, 1440x900 at 2x."""
import sys, time, pathlib
from playwright.sync_api import sync_playwright
out, url = pathlib.Path(sys.argv[1]), sys.argv[2]; out.mkdir(parents=True, exist_ok=True); seen = {}
with sync_playwright() as pw:
    b = pw.chromium.launch(); p = b.new_page(viewport={'width': 1440, 'height': 900}, device_scale_factor=2)
    p.on('console', lambda m: print('console', m.text)); p.on('pageerror', lambda e: print('ERR', e)); p.goto(url, wait_until='domcontentloaded'); end = time.time()+45
    while time.time() < end and len(seen) < 4:
        p.wait_for_timeout(250); c = p.evaluate('document.body.className')
        if c not in seen: p.wait_for_timeout(1900 if c == 'HELD' else 700); seen[c] = 1; p.screenshot(path=str(out/f'{c}.png')); print(c)
    b.close()
