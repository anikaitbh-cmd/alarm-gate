/* ai_srv: the model. Lowest priority, read-only view of the patient, no route to the alarm.
 * Learns this patient's normal heartbeat once, then answers one question per check: does this still look false? */
#include "ag.h"
#include "feats.h"
#include "model.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static ag_baseline base; static char learned[16]; static int fd[4] = { -1, -1, -1, -1 }; static ag_chan_info ci[4];

static double *grab(int c, int from, int n) {                              /* physical units, NaN = lead off */
    if (!ci[c].present) return NULL;
    int16_t *r = malloc(2L*n); double *x = malloc(sizeof *x * n); int got = 0;
    while (r && x && got < 2*n) { ssize_t k = pread(fd[c], (char *)r+got, 2*n-got, 2L*from+got); if (k <= 0) break; got += k; }
    if (!r || !x || got < 2*n) { free(r); free(x); return NULL; }
    for (int i = 0; i < n; i++) x[i] = r[i] == -32768 ? NAN : (r[i]-ci[c].zero)/ci[c].gain;
    free(r); return x;
}
static void drop(double **x) { for (int c = 0; c < 4; c++) free(x[c]); }
static void learn(const char *rec) {
    double *x[4]; uint64_t t = ag_ms();
    for (int c = 0; c < 4; c++) { if (fd[c] != -1) devctl(fd[c], DCMD_WAVE_INFO, &ci[c], sizeof ci[c], NULL); x[c] = grab(c, 100*AG_FS, AG_BASE); }
    ag_learn_baseline(x, &base); drop(x); memcpy(learned, rec, 16);
    ag_log("ai_srv", "learned %s's normal beat in %llu ms, model fold %d", rec, (unsigned long long)(ag_ms()-t), model_fold(rec));
}
int main(void) {
    ag_log_open("ai_srv"); ag_prio(PRIO_AI); int gate;
    while ((gate = open(AG_GATE_DEV, O_RDWR|O_CLOEXEC)) == -1) { if (errno != ENOENT) { perror(AG_GATE_DEV); return 1; } delay(50); }
    for (int c = 0; c < 4; c++) { char p[64]; snprintf(p, sizeof p, AG_PATIENT_DIR "/%s", ag_chan_dev[c]); while ((fd[c] = open(p, O_RDONLY|O_CLOEXEC)) == -1) { if (errno != ENOENT) { perror(p); return 1; } delay(50); } }
    ag_ai_swap w = {0}; ag_log("ai_srv", "ready");
    for (;;) {
        int rc = devctl(gate, DCMD_GATE_AI, &w, sizeof w, NULL); if (rc) { fprintf(stderr, "arbiter: %s\n", strerror(rc)); return 1; }
        ag_ai_job j = w.job; ag_ai_answer m = {0}; memset(&w, 0, sizeof w);
        if (j.job == JOB_LEARN) { learn(j.record); continue; }
        if (memcmp(learned, j.record, 16)) learn(j.record);                /* restarted mid-record */
        double *x[4], f[AG_NFEAT+T_COUNT] = {0}; for (int c = 0; c < 4; c++) x[c] = grab(c, j.end_sample-AG_WIN, AG_WIN);
        m.nonce = j.nonce; m.score = 1; m.limit = .5f;   /* default: real */
        if (!ag_features(x, &base, f)) {
            f[AG_NFEAT+j.alarm_type] = 1; float lim; m.score = (float)model_score(f, j.alarm_type, model_fold(j.record), &lim); m.limit = lim;
            m.pulse_hr = (float)(isnan(f[1]) ? f[14] : f[1]); m.ecg_hr = (float)f[27]; m.ecg_flat = (float)f[38]; m.match = (float)f[52+10];
        }
        drop(x); w.answer = m;
    }
}
