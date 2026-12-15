/* Alarm Gate: waveform features used by the alarm model.
 * Same definitions as the Python training code; test/compare.py checks them record by record. */
#ifndef AG_FEATS_H
#define AG_FEATS_H
#define AG_FS      250
#define AG_WIN     (16*AG_FS)        /* trailing window the model looks at */
#define AG_BASE    (184*AG_FS)       /* patient's own baseline: 100 s..284 s, before the alarm */
#define AG_QLEN    81                /* samples per cut-out heartbeat */
#define AG_NFEAT   159
#define AG_MAXSIG  4
#define AG_MAXPK   1024
enum { AG_ABP, AG_PLETH, AG_ECG1, AG_ECG2, AG_NCHAN };   /* channel slots; a missing channel is NULL */

typedef struct { int ok; double t[AG_QLEN], q, good, w, a, rr, sd; } ag_ecg_base;
typedef struct { int ok; double ibi, amp, level; } ag_pulse_base;
typedef struct { ag_ecg_base ecg[2]; ag_pulse_base pulse[2]; } ag_baseline;

/* x[c]: AG_BASE samples (baseline) / AG_WIN samples (window) in physical units, NaN = invalid. */
int  ag_learn_baseline(double *const x[AG_NCHAN], ag_baseline *b);
int  ag_features(double *const x[AG_NCHAN], const ag_baseline *b, double out[AG_NFEAT]);
#endif
