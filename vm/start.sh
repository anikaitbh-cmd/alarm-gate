#!/bin/sh
# Alarm Gate. Most trusted first. Each process gets its own security type and its own user; none keeps root.
A=${A:-/system/alarmgate}
up() { t=$1 u=$2; shift 2; on -T $t -u $u:$u "$@" & }
again() { while [ -e /data/alarmgate/run ]; do on -T $1 -u $2:$2 $3 $4; sleep 1; done & }   # the annunciator, bedside and waveforms must never need this
: >/data/alarmgate/run
up annunciator_t 501 $A/annunciator;  waitfor /dev/alarm
again arbiter_t 502 $A/arbiter;       waitfor /dev/alarmgate
up wavemgr_t 503 $A/wavemgr;          waitfor /dev/patient/event
up bedside_t 504 $A/bedside
again ai_t 505 $A/ai_srv
again gateway_t 506 $A/gatewayd
