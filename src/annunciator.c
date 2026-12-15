/* annunciator: owns /dev/alarm. The highest-priority process and the smallest.
 *
 * An alarm is on screen the moment it is raised. Staying silent is a lease: each passed check buys AG_LEASE_MS
 * more, up to AG_HOLD_MAX_MS. When the lease runs out the alarm sounds. No one has to notice a failure,
 * because failing to act is what makes the noise. */
#include "ag.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/resmgr.h>
#include <secpol/secpol.h>

static ag_alarm_state S; static uint64_t t_raise, t_lease; static timer_t lease; static iofunc_attr_t attr;
static void *holder;                       /* the open file that last renewed: if it closes, sound */
static secpol_permission_t *may_raise, *may_control, *may_ack;

static void say(const char *what) {
    ag_log("annunciator", "%s seq=%u %s %s%s%s +%llu ms", what, S.seq, S.record, ag_type_name[S.type],
        S.why ? ", " : "", ag_why_name[S.why], (unsigned long long)(ag_ms()-t_raise));
}
static void sound(int why) {
    if (S.phase != PH_HELD) return;
    ag_arm(lease, 0); S.phase = PH_SOUNDING; S.why = why; S.sound_ms = (int)(ag_ms()-t_raise); holder = NULL; say("SOUND");
}
static void give_lease(int ms) {
    int left = AG_HOLD_MAX_MS - (int)(ag_ms()-t_raise); if (ms > left) ms = left;
    if (ms <= 0) { sound(WHY_HOLD_CAP); return; }
    t_lease = ag_ms()+ms; ag_arm(lease, ms);
}
static int lease_pulse(message_context_t *c, int code, unsigned f, void *h) {
    (void)c; (void)code; (void)f; (void)h; if (S.phase == PH_HELD && ag_ms() >= t_lease) sound(WHY_LEASE); return 0;
}
static int allowed(resmgr_context_t *c, secpol_permission_t *p) {
    return secpol_check_permission(&c->info, secpol_type_id(), p) == 0;
}
static int io_devctl(resmgr_context_t *ctp, io_devctl_t *m, iofunc_ocb_t *ocb) {
    int r = iofunc_devctl_default(ctp, m, ocb); if (r != _RESMGR_DEFAULT) return r;
    void *d = _DEVCTL_DATA(m->i); uint32_t ret = 0; int n = 0; ag_alarm_cmd *cmd = d; int dcmd = m->i.dcmd;
    size_t need = dcmd == DCMD_ALARM_RAISE ? sizeof(ag_alarm_raise) : dcmd == DCMD_ALARM_GET || dcmd == DCMD_ALARM_RESET ? 0 : sizeof *cmd;
    if (m->i.nbytes < need || ctp->info.msglen < (_Ssize64t)(sizeof m->i + need)) return EINVAL;
    switch (dcmd) {
    case DCMD_ALARM_GET: {
        ag_alarm_state o = S; uint64_t now = ag_ms(); o.age_ms = S.phase ? (int)(now-t_raise) : 0;
        o.lease_ms = S.phase == PH_HELD && t_lease > now ? (int)(t_lease-now) : 0; memcpy(d, &o, n = sizeof o); break; }
    case DCMD_ALARM_RAISE: {
        if (!allowed(ctp, may_raise)) return EPERM;
        ag_alarm_raise *a = d; if (a->type < 0 || a->type >= T_COUNT) return EINVAL;
        uint32_t q = S.seq+1; memset(&S, 0, sizeof S); S.seq = q; S.type = a->type; S.phase = PH_HELD; S.sound_ms = -1;
        strlcpy(S.record, a->record, sizeof S.record); t_raise = ag_ms(); holder = NULL; say("RAISED");
        give_lease(AG_FIRST_MS+AG_DEADLINE_MS+AG_GRACE_MS); ret = q; break; }
    case DCMD_ALARM_RENEW: case DCMD_ALARM_SOUND: case DCMD_ALARM_DOWNGRADE:
        if (!allowed(ctp, may_control)) return EPERM;
        if (cmd->seq != S.seq || S.phase != PH_HELD) return ESTALE;       /* too late: it already sounded */
        if (dcmd == DCMD_ALARM_SOUND) { sound(cmd->arg > 0 && cmd->arg < WHY_COUNT ? cmd->arg : WHY_AI_BAD); break; }
        S.passes++; holder = ocb;
        if (dcmd == DCMD_ALARM_RENEW) { give_lease(AG_LEASE_MS); break; }
        if (S.passes < AG_CHECKS) { sound(WHY_HOLD_CAP); return EPROTO; }  /* no shortcut to quiet */
        ag_arm(lease, 0); S.phase = PH_UNCONFIRMED; holder = NULL; say("UNCONFIRMED (silent, stays on screen)"); break;
    case DCMD_ALARM_ACK:
        if (!allowed(ctp, may_ack)) return EPERM;
        if (cmd->seq != S.seq || S.phase == PH_HELD) return ESTALE;
        say("ACK by nurse"); S.phase = PH_IDLE; break;
    case DCMD_ALARM_RESET:
        if (!allowed(ctp, may_raise)) return EPERM;
        ag_arm(lease, 0); holder = NULL; S.phase = PH_IDLE; S.why = 0; break;
    default: return ENOSYS;
    }
    memset(&m->o, 0, sizeof m->o); m->o.ret_val = ret; m->o.nbytes = n; return _RESMGR_PTR(ctp, &m->o, sizeof m->o + n);
}
static int io_read(resmgr_context_t *ctp, io_read_t *m, iofunc_ocb_t *ocb) {           /* cat /dev/alarm */
    int nb, r = iofunc_read_verify(ctp, m, ocb, &nb); if (r) return r;
    if ((m->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    char b[160]; int n = snprintf(b, sizeof b, "%s seq=%u record=%s type=\"%s\" passes=%d why=\"%s\"\n", ag_phase_name[S.phase], S.seq, S.record,
        ag_type_name[S.type], S.passes, ag_why_name[S.why]);
    if (ocb->offset) n = 0;
    if (n > nb) n = nb;
    ocb->offset += n; _IO_SET_READ_NBYTES(ctp, n); if (n) { MsgReply(ctp->rcvid, n, b, n); return _RESMGR_NOREPLY; } return _RESMGR_NPARTS(0);
}
static int io_close(resmgr_context_t *ctp, void *rsv, iofunc_ocb_t *ocb) {
    if (ocb == holder) sound(WHY_ARBITER_GONE);
    return iofunc_close_ocb_default(ctp, rsv, ocb);
}
int main(void) {
    static resmgr_connect_funcs_t cf; static resmgr_io_funcs_t io; resmgr_attr_t ra = { .nparts_max = 1, .msg_max_size = 2048 };
    ag_trusted("annunciator", PRIO_ANNUNCIATOR); dispatch_t *dp = dispatch_create(); if (!dp) { perror("dispatch"); return 1; }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &io); io.devctl = io_devctl; io.read = io_read; io.close_ocb = io_close;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);
    may_raise = secpol_get_permission(NULL, "alarm", "raise", 0); may_control = secpol_get_permission(NULL, "alarm", "control", 0);
    may_ack = secpol_get_permission(NULL, "alarm", "ack", 0);
    if (!may_raise || !may_control || !may_ack) { perror("permissions"); return 1; }   /* fail closed */
    if (secpol_resmgr_attach(NULL, dp, &ra, AG_ALARM_DEV, _FTYPE_ANY, 0, &cf, &io, &attr, NULL) == -1) { perror(AG_ALARM_DEV); return 1; }
    int code = pulse_attach(dp, MSG_FLAG_ALLOC_PULSE, 0, lease_pulse, NULL); dispatch_context_t *c = dispatch_context_alloc(dp);
    S.sound_ms = -1; lease = ag_pulse_timer(message_connect(dp, MSG_FLAG_SIDE_CHANNEL), PRIO_ANNUNCIATOR, code);
    for (;;) { dispatch_context_t *n = dispatch_block(c); if (n) dispatch_handler(c = n); }
}
