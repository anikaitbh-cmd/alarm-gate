# QNX SDP 8.0 cross build. Source qnxsdp-env.sh first. Target: x86_64 (QEMU).
CC = qcc -Vgcc_ntox86_64
CFLAGS = -O2 -g -Wall -Wextra -std=gnu11 -D_QNX_SOURCE
B = build
PROGS = annunciator arbiter bedside wavemgr ai_srv gatewayd
all: $(PROGS:%=$(B)/%) $(B)/agtool
$(B)/ai_srv: src/feats.c src/model.c
$(B)/gatewayd: web/index.html
$(B)/%: src/%.c src/common.c src/*.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -o $@ $(filter %.c,$^) -lsecpol -lsocket -lslog2 -lm
clean: ; rm -rf $(B)
