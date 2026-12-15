#!/bin/bash
# Build the QNX image. Usage (in the SDP environment, from the repo root): vm/mkimage.sh open|secure
export LC_ALL=C   # the builder orders startup snippets by shell glob: any other locale boots in the wrong order
set -e; mode=$1; R=$PWD
[ $mode = open ] && policy=none || { cat policy/system.secpol policy/alarmgate.secpol policy/testbench.secpol > build/policy.secpol; policy=$R/build/policy.secpol; secpolcompile -o build/policy.bin $policy; }
mkdir -p vm/img/local/snippets; S=vm/img/local/snippets
{ for p in annunciator arbiter bedside wavemgr ai_srv gatewayd agtool; do echo "[uid=0 gid=0 perms=555] alarmgate/$p=$R/build/$p"; done
  echo "[perms=555] alarmgate/start.sh=$R/vm/start.sh"
  echo "lib/libsecpol.so.1=lib/libsecpol.so.1"; for t in tracelogger traceprinter; do echo "bin/$t=usr/sbin/$t"; done; } > $S/system_files.custom
{ echo "[uid=0 gid=0 dperms=755 type=dir] alarmgate"; echo "[uid=0 gid=0 dperms=755 type=dir] alarmgate/rec"
  while read r; do echo "[perms=444] alarmgate/rec/$r.agr=$R/data/rec/$r.agr"; done < data/long.txt; } > $S/data_files.custom
cp vm/post_start.sh $S/post_start.custom
cd vm/img; mkqnximage --noprompt --force --type=qemu --arch=x86_64 --cpu=2 --ram=1G --secpol=$mode --policy=$policy --ssh-ident=$R/vm/id.pub --hostname=alarmgate \
  --clean --data-size=40 --proc="procnto-smp-instr -P 30" --build 2>&1 | tail -15
