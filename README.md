# Alarm Gate

An ICU alarm engine for **QNX 8.0**. An AI can hold a heart alarm quiet for at most 1.4 seconds at a time. If it's late, frozen or dead while it's checking, the alarm sounds.

![The nurse screen after the AI was killed during a hold](docs/screen.png)

Research demo on recorded data. Not a medical device.

## How it works

![Six processes and who talks to whom](docs/architecture.png)

1. `bedside` raises the alarm at the annunciator, so it is on screen at once, and then a separate thread tells the arbiter.
2. Silence is a lease of 1.4 s (0.9 s at first). Each good check renews it. Checks run 0.5 s after the alarm and then every second, and each answer is due in 300 ms.
3. A check that looks real, is late, or never comes sounds the alarm. So does a lease that runs out.
4. Six passes leave the alarm silent but still on screen as UNCONFIRMED until a nurse clears it.

## Where QNX does the work

| What | Where |
|---|---|
| Resource managers for `/dev/alarm`, `/dev/alarmgate`, `/dev/patient/*` | `src/annunciator.c`, `src/arbiter.c`, `src/wavemgr.c` |
| The AI is a reply-blocked client, so the arbiter never waits on it | `src/arbiter.c` (`DCMD_GATE_AI`), `src/ai_srv.c` |
| Lease and deadline timers delivered as pulses | `ag_pulse_timer()` in `src/common.c` |
| Security policy: the AI has no channel to the annunciator | `policy/alarmgate.secpol` |
| Custom permission classes, checked on every request | `class alarm`, `class gate` in the same file |
| In the app, only the alarm path may run above priority 29 (the SSH test bench may too, `policy/testbench.secpol`) | `--proc="procnto-smp-instr -P 30"` in `vm/mkimage.sh` |

## Build and run

Target: QNX SDP 8.0, x86_64, in QEMU. Built on an Apple Silicon Mac with QNX's Linux host tools in Docker. In the container, the SDP is at `~/qnx800` and your home folder is mounted at `/home/<you>` (see `tools/qsh`). You need a [QNX Everywhere](https://www.qnx.com/products/everywhere/) license, `qemu`, and Python 3 with [uv](https://docs.astral.sh/uv/).

```sh
# 1. The recordings (PhysioNet/CinC Challenge 2015, 339 MB)
curl -o data/training.zip https://physionet.org/files/challenge-2015/1.0.0/training.zip && unzip -q data/training.zip -d data
tools/py tools/wfdb2bin.py data/training data/rec
python3 tools/build_page.py
ssh-keygen -t ed25519 -N '' -f vm/id

# 2. Build. tools/qsh runs a command in the QNX container (QNX_CONTAINER, default qnx-build).
#    On Linux, source qnxsdp-env.sh and run the quoted part directly.
tools/qsh 'make && vm/mkimage.sh secure'

# 3. Boot, then open http://localhost:8080
vm/boot.sh
```

Pick a recording and press **Replay alarm**. `v217l` is a false alarm from a noisy ECG. `v131l` is real.

## Break it yourself

```sh
tools/vm 'on -p 50f /system/alarmgate/agtool fault kill-ai 5 v101l'   # also hang-ai kill-arbiter hang-arbiter hog-ai
test/evidence.sh                                                      # faults, attack and the 375-recording run, over an hour
test/screen_fault.py 10                                               # the nurse screen. Needs Playwright (pip install playwright && playwright install chromium)
```

## Results

Measured on the locked-down image in QEMU.

| Fault during a hold | Sounded | Fault to sound, median | Slowest |
|---|---|---|---|
| Kill the AI | 99 of 99 | 3 ms | 12 ms |
| Freeze the AI | 25 of 25 | 778 ms | 1,186 ms |
| Kill the arbiter | 25 of 25 | 3 ms | 5 ms |
| Freeze the arbiter | 25 of 25 | 993 ms | 1,384 ms |
| AI hogs every core | 20 of 20 | 931 ms | 1,184 ms |

- Nurse screen: 40 of 40 faults showed the alarm sounding in the browser, 10 each of freezing and killing the AI and the arbiter (`test/screen_fault.py`, `evidence/screen_fault.csv`).
- A second patient's alarm while the arbiter is still frozen: 10 of 10 sounded, 0.9 s (`evidence/next_hang-arbiter.csv`). While the AI floods the waveform server with reads: 5 of 5 (`evidence/next_flood-ai.csv`).
- CPU hog again with a nurse page connected: 10 of 10 sounded (`evidence/fault_hog-ai_page-open.csv`).
- Attacks run as the AI: 8 of 8 refused (`evidence/attack_locked.txt`).
- 375 real alarms, live, with a model that never trained on the record: 87 of 234 false alarms quieted, 1 of 141 real ones (`v159l`).
- First alarm after boot with the CPU hogged: 12,000 ms before the fix, about 805 ms after (`evidence/hog_boot.txt`).
- Kernel traces, from the AI's death to the sound, and of the lease timer firing while the arbiter is frozen: `evidence/trace_*.txt`, made by `test/trace.sh`.

Raw output is in `evidence/`. `test/score_live.py` scores the live run against the experts' labels, which never go on the target. It also needs the training outputs in `data/`, which aren't included.

"Sounded" means the annunciator switched the alarm to sounding. The audible tone is played by the nurse page, once you turn its sound on.

## Limits

- An AI that always answers "false" can turn an alarm visual-only after about 5.6 s. It cannot remove it. `arbiter -n TYPE` turns holding off for an alarm type, and flatline (asystole) and extreme tachycardia are never held by the AI. They sound within milliseconds, or in 0.9 s if the arbiter is down.
- Nothing restarts the annunciator, the bedside process or the waveform server, and I didn't fault-test them. If the annunciator dies, the nurse page says it has no data.
- It handles one alarm at a time. A new alarm replaces the one on screen.
- The nurse page has no login. The VM only listens on localhost.
- Timing was measured in QEMU emulation, not on a board.
- All recordings come from one public dataset.

## Data and license

Code: MIT. Recordings: [PhysioNet/CinC Challenge 2015](https://physionet.org/content/challenge-2015/1.0.0/), Open Data Commons Attribution License v1.0, not included here.
