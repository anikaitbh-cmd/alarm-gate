"""Does the NURSE SCREEN show the alarm sounding when a process is frozen or killed mid-hold? (agtool checks the annunciator, not the page.)
usage: test/screen_fault.py RUNS   -> evidence/screen_fault.csv. Needs the VM up and playwright."""
import subprocess, sys, time, random, pathlib
from playwright.sync_api import sync_playwright
repo = pathlib.Path(__file__).resolve().parent.parent; n = int(sys.argv[1]); random.seed(1)
vm = lambda c: subprocess.run([str(repo/'tools/vm'), c], capture_output=True, text=True, close_fds=False)
FAULTS = {'freeze-arbiter': 'slay -f -s SIGSTOP arbiter', 'kill-arbiter': 'slay -f -s SIGKILL arbiter', 'freeze-ai': 'slay -f -s SIGSTOP ai_srv', 'kill-ai': 'slay -f -s SIGKILL ai_srv'}
out = open(repo/'evidence/screen_fault.csv', 'w'); out.write('fault,run,screen,sounded_ms_after_alarm,reason,lost_connection\n')
with sync_playwright() as pw:
    b = pw.chromium.launch(); p = b.new_page(); p.goto('http://localhost:8080', wait_until='domcontentloaded'); p.wait_for_timeout(2500)
    p.evaluate("()=>{window.seen=[];new MutationObserver(()=>{const c=document.body.className;if(seen.at(-1)!=c)seen.push(c)}).observe(document.body,{attributes:true})}")
    for f, cmd in FAULTS.items():
        for i in range(n):
            q = p.evaluate('S.alarm.seq'); p.evaluate("()=>fetch('/load/v217l/290',{method:'POST'})")
            p.wait_for_function('q=>S.alarm.seq!=q&&S.alarm.phase=="HELD"', arg=q, timeout=30000); p.evaluate('seen.length=0')
            p.wait_for_timeout(random.randint(200, 2800)); vm(cmd); p.wait_for_timeout(3000)
            r = p.evaluate('[document.body.className,S.alarm.sound,S.alarm.why,seen.includes("LOST")]'); out.write(f'{f},{i+1},{r[0]},{r[1]},{r[2]},{r[3]}\n'); out.flush(); print(f, i+1, *r)
            vm('slay -f -s SIGCONT arbiter ai_srv; slay -f -s SIGKILL arbiter ai_srv'); p.wait_for_timeout(4000)
    b.close()
