/* wavemgr: the patient. Replays one recorded ICU stay as devices, in real time.
 *   /dev/patient/{ecg1,ecg2,abp,ppg}   int16 samples at 250 Hz; file offset = time. `cat` follows the live signal.
 *                                      A read past "now" blocks: no one can see a sample that has not happened yet.
 *   /dev/patient/event                 one ag_event per read (record loaded, baseline complete, monitor alarm)
 *   /dev/patient/ctl                   echo "v159l 290" > ctl : load a record, start the clock at 290 s */
#include "ag.h"
#include "feats.h"
#include "record.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/resmgr.h>
#include <unistd.h>
#include <secpol/secpol.h>
enum { D_EVENT = 4, D_CTL, NDEV, MAXWAIT = 32, TICK_MS = 20 };
static const char *dir = "/data/alarmgate/rec"; static ag_rec R; static int16_t *wave[4]; static ag_chan_info info[4];
static iofunc_attr_t attr[NDEV]; static int start_s; static uint64_t t0; static int loaded;
static ag_event evq[8]; static unsigned evh, evt_; static int fired;
static struct { rcvid_t id; int dev, nb; iofunc_ocb_t *o; off64_t off; int own; } W[MAXWAIT];

static int now(void) {
    if (!loaded) return 0;
    uint64_t n = (uint64_t)start_s*AG_FS + (ag_ms()-t0)*AG_FS/1000; return n > (uint64_t)R.nsamp ? R.nsamp : (int)n;
}
static void push(int ev, int s) {
    ag_event e = { ev, R.type, s, "" }; memcpy(e.record, R.name, 16); evq[evt_++ % 8] = e; if (evt_-evh > 8) evh = evt_-8;
}
static int load(const char *name, int from) {
    char p[256]; if (strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789") != strlen(name)) return EINVAL;
    snprintf(p, sizeof p, "%s/%s.agr", dir, name); FILE *f = fopen(p, "rb"); if (!f) return errno;
    ag_rec h; int16_t *d = NULL, *w[4] = {0}; int rc = EBADMSG, e = AG_ECG1; ag_chan_info ci[4] = {{0}};
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, AG_MAGIC, 4) || h.nsig < 1 || h.nsig > 4 || h.nsamp < 1 || h.nsamp > 200000 || h.type < 0 || h.type >= T_COUNT) goto out;
    rc = ENOMEM; if (!(d = malloc(2L*h.nsig*h.nsamp))) goto out;
    rc = EBADMSG; if (fread(d, 2L*h.nsig, h.nsamp, f) != (size_t)h.nsamp) goto out;
    for (int i = 0; i < h.nsig; i++) {
        char n[9] = {0}; memcpy(n, h.sig[i].name, 8);
        int s = !strcmp(n, "ABP") ? AG_ABP : !strcmp(n, "PLETH") ? AG_PLETH : !strcmp(n, "RESP") ? -1 : e < AG_NCHAN ? e++ : -1;
        if (s < 0) continue;
        rc = ENOMEM; if (!(w[s] = malloc(2L*h.nsamp))) goto out;
        for (int k = 0; k < h.nsamp; k++) w[s][k] = d[k*h.nsig+i];
        ci[s] = (ag_chan_info){ 1, h.nsamp, 0, "", h.sig[i].gain, h.sig[i].zero }; memcpy(ci[s].label, n, 8);
    }
    for (int s = 0; s < 4; s++) { free(wave[s]); wave[s] = w[s]; w[s] = NULL; info[s] = ci[s]; }
    R = h; R.name[15] = 0; start_s = from < 0 ? 0 : from > 299 ? 299 : from; t0 = ag_ms(); loaded = 1; fired = 0; evh = evt_; push(EV_LOADED, now()); rc = 0;
out: fclose(f); free(d); for (int s = 0; s < 4; s++) free(w[s]); return rc;
}
/* Reply with what exists at `off`. 0 = nothing yet. */
static int serve(rcvid_t id, int dev, int nb, iofunc_ocb_t *o, off64_t off, int own) {
    if (dev == D_EVENT) {
        if (evh == evt_) return 0;
        if (nb < (int)sizeof(ag_event)) { MsgError(id, EINVAL); return 1; }
        MsgReply(id, sizeof(ag_event), &evq[evh % 8], sizeof(ag_event)); evh++; return 1;
    }
    if (!loaded || !wave[dev]) { MsgError(id, ENXIO); return 1; }
    long s = (long)(off/2), n = now()-s; if (s >= R.nsamp) { MsgReply(id, 0, NULL, 0); return 1; }
    if (n <= 0) return 0;
    if (n > nb/2) n = nb/2;
    if (own) o->offset = off+2*n;
    MsgReply(id, 2*n, wave[dev]+s, 2*n); return 1;
}
static int on_tick(message_context_t *c, int code, unsigned f, void *h) {
    (void)c; (void)code; (void)f; (void)h; int n = now();
    if (loaded && !(fired & 1) && n >= (100*AG_FS+AG_BASE)) { fired |= 1; push(EV_BASELINE, n); }
    if (loaded && !(fired & 2) && n >= AG_ALARM_SAMPLE) { fired |= 2; push(EV_ALARM, AG_ALARM_SAMPLE); }
    for (int i = 0; i < MAXWAIT; i++) if (W[i].id && serve(W[i].id, W[i].dev, W[i].nb, W[i].o, W[i].off, W[i].own)) W[i].id = 0;
    return 0;
}
static int io_read(resmgr_context_t *ctp, io_read_t *m, iofunc_ocb_t *o) {
    int nonblock, r = iofunc_read_verify(ctp, m, o, &nonblock), dev = (int)(o->attr-attr), x = m->i.xtype & _IO_XTYPE_MASK; if (r) return r;
    off64_t off = o->offset; int own = 1; if (x == _IO_XTYPE_OFFSET) { off = ((struct _xtype_offset *)(&m->i+1))->offset; own = 0; } else if (x) return ENOSYS;
    int nb = (int)_IO_READ_GET_NBYTES(m); if (dev == D_CTL || nb < 2) return _RESMGR_NPARTS(0);
    if (off < 0) return EINVAL;
    if (serve(ctp->rcvid, dev, nb, o, off, own)) return _RESMGR_NOREPLY;
    if (nonblock) return EAGAIN;
    for (int i = 0; i < MAXWAIT; i++) if (!W[i].id) { W[i].id = ctp->rcvid; W[i].dev = dev; W[i].nb = nb; W[i].o = o; W[i].off = off; W[i].own = own; return _RESMGR_NOREPLY; }
    return EBUSY;
}
static int io_unblock(resmgr_context_t *ctp, io_pulse_t *m, iofunc_ocb_t *o) {
    for (int i = 0; i < MAXWAIT; i++) if (W[i].id == ctp->rcvid) { MsgError(W[i].id, EINTR); W[i].id = 0; return _RESMGR_NOREPLY; }
    return iofunc_unblock_default(ctp, m, o);
}
static int io_close(resmgr_context_t *ctp, void *r, iofunc_ocb_t *o) {
    for (int i = 0; i < MAXWAIT; i++) if (W[i].id && W[i].o == o) W[i].id = 0;
    return iofunc_close_ocb_default(ctp, r, o);
}
static int io_write(resmgr_context_t *ctp, io_write_t *m, iofunc_ocb_t *o) {
    int nbk, r = iofunc_write_verify(ctp, m, o, &nbk); if (r) return r;
    char b[64] = {0}, name[16]; int from = 290; size_t n = _IO_WRITE_GET_NBYTES(m); if (o->attr != &attr[D_CTL] || n >= sizeof b) return EINVAL;
    if (resmgr_msgread(ctp, b, n, sizeof m->i) != (_Ssize64t)n || sscanf(b, "%15s %d", name, &from) < 1) return EINVAL;
    if ((r = load(name, from))) return r;
    _IO_SET_WRITE_NBYTES(ctp, n); return _RESMGR_NPARTS(0);
}
static int io_devctl(resmgr_context_t *ctp, io_devctl_t *m, iofunc_ocb_t *o) {
    int r = iofunc_devctl_default(ctp, m, o), dev = (int)(o->attr-attr); if (r != _RESMGR_DEFAULT) return r;
    if (m->i.dcmd != DCMD_WAVE_INFO || dev > 3) return ENOSYS;
    ag_chan_info i = info[dev]; i.now = now(); memcpy(_DEVCTL_DATA(m->i), &i, sizeof i);
    memset(&m->o, 0, sizeof m->o); m->o.nbytes = sizeof i; return _RESMGR_PTR(ctp, &m->o, sizeof m->o+sizeof i);
}
static iofunc_ocb_t *ocb_new(resmgr_context_t *c, iofunc_attr_t *a) {   /* a fresh open starts at the live edge */
    (void)c; iofunc_ocb_t *o = calloc(1, sizeof *o); if (o && a-attr < 4) o->offset = 2*(off64_t)now(); return o;
}
static void ocb_del(iofunc_ocb_t *o) { free(o); }
int main(int argc, char **argv) {
    static resmgr_connect_funcs_t cf; static resmgr_io_funcs_t io; resmgr_attr_t ra = { .nparts_max = 1, .msg_max_size = 2048 };
    static iofunc_funcs_t of = { .nfuncs = _IOFUNC_NFUNCS, .ocb_calloc = ocb_new, .ocb_free = ocb_del }; static iofunc_mount_t mnt = { .conf = IOFUNC_PC_ACL, .funcs = &of };
    for (int o; (o = getopt(argc, argv, "d:")) != -1; ) if (o == 'd') dir = optarg;
    ag_trusted("wavemgr", PRIO_WAVEMGR); dispatch_t *dp = dispatch_create(); if (!dp) { perror("dispatch"); return 1; }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &io);
    io.read = io_read; io.write = io_write; io.devctl = io_devctl; io.unblock = io_unblock; io.close_ocb = io_close;
    int code = pulse_attach(dp, MSG_FLAG_ALLOC_PULSE, 0, on_tick, NULL); dispatch_context_t *c;
    for (int i = 0; i < NDEV; i++) {
        char p[64]; snprintf(p, sizeof p, AG_PATIENT_DIR "/%s", i < 4 ? ag_chan_dev[i] : i == D_EVENT ? "event" : "ctl");
        iofunc_attr_init(&attr[i], S_IFCHR | (i == D_CTL ? 0666 : 0444), NULL, NULL); attr[i].mount = &mnt;
        if (secpol_resmgr_attach(NULL, dp, &ra, p, _FTYPE_ANY, 0, &cf, &io, &attr[i], NULL) == -1) { perror(p); return 1; }
    }
    struct sigevent e; timer_t t; struct itimerspec its = { { 0, TICK_MS*1000000 }, { 0, TICK_MS*1000000 } };
    SIGEV_PULSE_INIT(&e, message_connect(dp, MSG_FLAG_SIDE_CHANNEL), PRIO_WAVEMGR, code, 0);
    if (timer_create(CLOCK_MONOTONIC, &e, &t) || timer_settime(t, 0, &its, NULL) || !(c = dispatch_context_alloc(dp))) { perror("timer"); return 1; }
    for (;;) { dispatch_context_t *n = dispatch_block(c); if (n) dispatch_handler(c = n); }
}
