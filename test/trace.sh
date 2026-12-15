#!/bin/sh
# Kernel trace of one fault during a hold. Usage: test/trace.sh kill-ai|hang-arbiter   Writes evidence/trace_KIND.txt
cd "$(dirname "$0")/.."; K=$1; mkdir -p build/trace
tools/vm "rm -f /dev/shmem/t.kev; (tracelogger -s 10 -w -k 64 -b 256 -f /dev/shmem/t.kev >/dev/null 2>&1 &); sleep 1; on -p 50f /system/alarmgate/agtool fault $K 1 v217l; sleep 6"
tools/vm 'cat /dev/shmem/t.kev; rm -f /dev/shmem/t.kev' > build/trace/$K.kev
tools/qsh "traceprinter -f build/trace/$K.kev > build/trace/$K.txt 2>/dev/null"
tools/trace-kill build/trace/$K.txt | tee evidence/trace_$K.txt
