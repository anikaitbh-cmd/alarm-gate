#!/bin/bash
# Boot vm/img headless. SSH: localhost:${SSH:-2223} (root, key vm/id). Nurse station: http://localhost:${WEB:-8080}
cd "$(dirname "$0")" || exit 1; [ -f qemu.pid ] && kill "$(cat qemu.pid)" 2>/dev/null && sleep 2
exec qemu-system-x86_64 -name alarmgate -m 1G -smp 2 -cpu max -accel tcg,thread=multi -kernel img/output/ifs.bin -drive file=img/output/disk-qemu.vmdk,if=ide,id=drv0 \
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:${SSH:-2223}-:22,hostfwd=tcp:127.0.0.1:${WEB:-8080}-:8080 -device virtio-net-pci,netdev=net0 \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 -display none -serial file:serial.log -pidfile qemu.pid -daemonize
