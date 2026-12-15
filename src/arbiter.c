/* arbiter: /dev/alarmgate. Decides whether a held alarm has earned another second of silence.
 *
 * ai_srv is the client here: it asks us for work and stays blocked until we reply with a job. We never send to
 * it, so a hung, dead or hostile AI cannot block this process. (With MsgSend + TimerTimeout the other way round,
 * a server channel created with _NTO_CHF_UNBLOCK could hold us past the timeout.) */
#include "ag.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <sys/resmgr.h>
#include <secpol/secpol.h>

static int alarm_fd, never_quiet[T_COUNT] = { [T_ASYSTOLE] = 1, [T_TACHY] = 1 };   /* too rarely false, or too deadly to miss */
static timer_t t_check, t_deadline; static iofunc_attr_t attr;
static struct { uint32_t seq, nonce; int type, n, waiting, active; char record[16]; uint64_t asked; } H;   /* the hold */
static struct { rcvid_t rcvid; iofunc_ocb_t *ocb; int learn; char record[16]; } AI;
static uint32_t nonce; static ag_gate_state G;
static secpol_permission_t *may_infer, *may_alarm;

static int tell(int dcmd, int arg) { ag_alarm_cmd c = { H.seq, arg }; return devctl(alarm_fd, dcmd, &c, sizeof c, NULL); }
static void end_hold(void) { H.active = H.waiting = 0; ag_arm(t_check, 0); ag_arm(t_deadline, 0); }
static void sound(int why) { if (H.active) { tell(DCMD_ALARM_SOUND, why); end_hold(); } }
static void give_job(int job) {
    ag_ai_job j = { .job = job, .alarm_type = H.type, .nonce = H.nonce, .end_sample = AG_ALARM_SAMPLE + (AG_FIRST_MS + H.n*AG_PERIOD_MS)/4 };
    strlcpy(j.record, job == JOB_LEARN ? AI.record : H.record, sizeof j.record);
    struct { struct _io_devctl_reply o; ag_ai_swap d; } r = { .o.nbytes = sizeof r.d }; r.d.job = j;
    rcvid_t id = AI.rcvid; AI.rcvid = 0; MsgReply(id, EOK, &r, sizeof r);
}
static int on_check(message_context_t *c, int code, unsigned f, void *h) {
    (void)c; (void)code; (void)f; (void)h; if (!H.active) return 0;
    if (!AI.ocb) { sound(WHY_AI_ABSENT); return 0; }
    if (!AI.rcvid) { sound(WHY_AI_LATE); return 0; }                       /* still busy with something else */
    H.nonce = ++nonce; H.waiting = 1; H.asked = ag_ms(); ag_arm(t_deadline, AG_DEADLINE_MS);
    if (H.n+1 < AG_CHECKS) ag_arm(t_check, AG_PERIOD_MS);
    give_job(JOB_CHECK); return 0;
}
static int on_deadline(message_context_t *c, int code, unsigned f, void *h) {
    (void)c; (void)code; (void)f; (void)h; if (H.waiting && ag_ms() >= H.asked+AG_DEADLINE_MS) sound(WHY_AI_LATE); return 0;
}
static int allowed(resmgr_context_t *c, secpol_permission_t *p) {
    return secpol_check_permission(&c->info, secpol_type_id(), p) == 0;
}
static void verdict(const ag_ai_answer *m) {
    if (!H.waiting || m->nonce != H.nonce) return;                        /* stale answer: worth nothing */
    ag_check *k = &G.check[H.n]; H.waiting = 0; ag_arm(t_deadline, 0);
    *k = (ag_check){ m->score, m->limit, (int)(ag_ms()-H.asked), 0, m->pulse_hr, m->ecg_hr, m->ecg_flat, m->match };
    G.checks = H.n+1;
    if (!(m->score >= 0 && m->score <= 1 && m->limit > 0 && m->limit < 1)) { sound(WHY_AI_BAD); return; }
    k->verdict = m->score < m->limit;
    ag_log("arbiter", "check %d/%d: %.3f (quiet below %.3f) in %d ms -> %s", H.n+1, AG_CHECKS, m->score, m->limit, k->ms, k->verdict ? "hold" : "SOUND");
    if (!k->verdict) { sound(WHY_AI_REAL); return; }
    if (++H.n < AG_CHECKS) { if (tell(DCMD_ALARM_RENEW, 0)) end_hold(); } else { tell(DCMD_ALARM_DOWNGRADE, 0); end_hold(); }
}
static void baseline(const ag_bedside_msg *b) { end_hold(); strlcpy(AI.record, b->record, 16); if (AI.rcvid) give_job(JOB_LEARN); else AI.learn = 1; }
static void alarm_raised(const ag_bedside_msg *b) {
    end_hold(); H.seq = b->seq; H.type = b->alarm_type; H.n = 0; H.active = 1; strlcpy(H.record, b->record, 16);
    memset(&G, 0, sizeof G); G.seq = H.seq;
    if (H.type < 0 || H.type >= T_COUNT || never_quiet[H.type]) sound(WHY_TYPE_POLICY); else ag_arm(t_check, AG_FIRST_MS);
}
static int io_devctl(resmgr_context_t *ctp, io_devctl_t *m, iofunc_ocb_t *ocb) {
    int r = iofunc_devctl_default(ctp, m, ocb), dcmd = m->i.dcmd, n = 0; if (r != _RESMGR_DEFAULT) return r;
    void *d = _DEVCTL_DATA(m->i); size_t need = dcmd == DCMD_GATE_AI ? sizeof(ag_ai_swap) : dcmd == DCMD_GATE_GET ? 0 : sizeof(ag_bedside_msg);
    if (m->i.nbytes < need || ctp->info.msglen < (_Ssize64t)(sizeof m->i + need)) return EINVAL;
    switch (dcmd) {
    case DCMD_GATE_GET: G.ai_connected = AI.ocb != NULL; memcpy(d, &G, n = sizeof G); break;
    case DCMD_GATE_BASELINE: case DCMD_GATE_ALARM: {
        if (!allowed(ctp, may_alarm)) return EPERM;
        ag_bedside_msg b = *(ag_bedside_msg *)d; b.record[15] = 0; if (dcmd == DCMD_GATE_ALARM) alarm_raised(&b); else baseline(&b); break; }
    case DCMD_GATE_AI: {
        if (!allowed(ctp, may_infer)) return EPERM;
        if (AI.ocb && AI.ocb != ocb) return EBUSY;                        /* one AI at a time */
        if (AI.rcvid) return EBUSY;
        ag_ai_answer a = ((ag_ai_swap *)d)->answer; AI.ocb = ocb; AI.rcvid = ctp->rcvid; verdict(&a);
        if (AI.learn && !H.waiting) { AI.learn = 0; give_job(JOB_LEARN); }
        return _RESMGR_NOREPLY; }
    default: return ENOSYS;
    }
    memset(&m->o, 0, sizeof m->o); m->o.nbytes = n; return _RESMGR_PTR(ctp, &m->o, sizeof m->o + n);
}
static int io_unblock(resmgr_context_t *ctp, io_pulse_t *m, iofunc_ocb_t *ocb) {
    if (ctp->rcvid == AI.rcvid) { AI.rcvid = 0; MsgError(ctp->rcvid, EINTR); return _RESMGR_NOREPLY; }
    return iofunc_unblock_default(ctp, m, ocb);
}
static int io_close(resmgr_context_t *ctp, void *rsv, iofunc_ocb_t *ocb) {
    if (ocb == AI.ocb) { AI.ocb = NULL; AI.rcvid = 0; ag_log("arbiter", "ai_srv is gone%s", H.active ? " during a hold" : ""); sound(WHY_AI_GONE); }
    return iofunc_close_ocb_default(ctp, rsv, ocb);
}
int main(int argc, char **argv) {
    static resmgr_connect_funcs_t cf; static resmgr_io_funcs_t io; resmgr_attr_t ra = { .nparts_max = 1, .msg_max_size = 2048 };
    for (int o; (o = getopt(argc, argv, "n:")) != -1; ) if (o == 'n' && atoi(optarg) < T_COUNT) never_quiet[atoi(optarg)] = 1;   /* -n TYPE: never quiet it */
    ag_trusted("arbiter", PRIO_ARBITER); dispatch_t *dp = dispatch_create(); if (!dp) { perror("dispatch"); return 1; }
    while ((alarm_fd = open(AG_ALARM_DEV, O_RDWR|O_CLOEXEC)) == -1) { if (errno != ENOENT) { perror(AG_ALARM_DEV); return 1; } delay(50); }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &io); io.devctl = io_devctl; io.unblock = io_unblock; io.close_ocb = io_close;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL);
    may_infer = secpol_get_permission(NULL, "gate", "infer", 0); may_alarm = secpol_get_permission(NULL, "gate", "alarm", 0);
    if (!may_infer || !may_alarm) { perror("permissions"); return 1; }                 /* fail closed */
    int c1 = pulse_attach(dp, MSG_FLAG_ALLOC_PULSE, 0, on_check, NULL), c2 = pulse_attach(dp, MSG_FLAG_ALLOC_PULSE, 0, on_deadline, NULL);
    int co = message_connect(dp, MSG_FLAG_SIDE_CHANNEL); t_check = ag_pulse_timer(co, PRIO_ARBITER, c1); t_deadline = ag_pulse_timer(co, PRIO_ARBITER, c2);
    if (secpol_resmgr_attach(NULL, dp, &ra, AG_GATE_DEV, _FTYPE_ANY, 0, &cf, &io, &attr, NULL) == -1) { perror(AG_GATE_DEV); return 1; }
    dispatch_context_t *c = dispatch_context_alloc(dp);
    for (;;) { dispatch_context_t *n = dispatch_block(c); if (n) dispatch_handler(c = n); }
}
