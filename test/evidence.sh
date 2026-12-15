#!/bin/sh
# Fault, attack and scorecard runs on the locked-down image. About an hour. Results in evidence/.
cd "$(dirname "$0")/.."; A=/system/alarmgate; R=v101l
fault() { tools/vm "on -p 50f $A/agtool fault $1 $2 $R" > evidence/fault_$1.csv; tail -1 evidence/fault_$1.csv; }
fault kill-ai 50; fault hang-ai 25; fault kill-arbiter 25; fault hang-arbiter 25; fault hog-ai 20
tools/vm "on -p 50f $A/agtool next hang-arbiter 10 $R v131l" > evidence/next_hang-arbiter.csv; tail -1 evidence/next_hang-arbiter.csv
tools/vm "on -p 50f $A/agtool next flood-ai 5 $R v131l" > evidence/next_flood-ai.csv; tail -1 evidence/next_flood-ai.csv
tools/vm "V=\$(pidin -f an | grep annunciator | (read p r; echo \$p)); on -T ai_t -u 505:505 $A/agtool attack \$V" > evidence/attack_locked.txt
tools/vm "on -p 50f $A/agtool run 297 $(tr '\n' ' ' < data/long.txt)" > evidence/live_375.csv; wc -l evidence/live_375.csv
