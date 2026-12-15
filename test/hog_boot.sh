#!/bin/sh
# First alarm after a fresh boot while a hijacked AI hogs both cores for 14 s. Usage: test/hog_boot.sh BOOTS
cd "$(dirname "$0")/.."; A=/system/alarmgate
for i in $(seq "${1:-3}"); do
  vm/boot.sh >/dev/null 2>&1; until tools/vm 'ls /dev/alarm' >/dev/null 2>&1; do sleep 2; done; sleep 5
  tools/vm "(sleep 1; on -T ai_t -u 505:505 $A/agtool hog 14000 >/dev/null 2>&1) & on -p 50f $A/agtool run 297 v101l; wait"
done
