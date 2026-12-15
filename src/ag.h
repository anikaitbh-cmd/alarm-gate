/* Alarm Gate: shared types. Who may talk to whom (enforced by policy/alarmgate.secpol):
 *
 *   wavemgr  /dev/patient/{ecg1,ecg2,abp,ppg,event,ctl}   the patient, replayed in real time
 *      |  event            \ waveforms, read-only
 *   bedside -- RAISE --> annunciator  /dev/alarm          owns the alarm; silence is a lease that runs out
 *      |                    ^
 *      +---- alarm ----> arbiter  /dev/alarmgate          renews the lease only after a passed check
 *                           ^
 *                        ai_srv                           asks for work, answers; cannot open /dev/alarm
 *
 * Every send goes up in trust. Nothing that matters ever waits for ai_srv. */
#ifndef AG_H
#define AG_H
#include <devctl.h>
#include <stdint.h>
#include <sys/neutrino.h>
#include <time.h>

#define AG_ALARM_DEV   "/dev/alarm"
#define AG_GATE_DEV    "/dev/alarmgate"
#define AG_PATIENT_DIR "/dev/patient"
#define AG_ALARM_SAMPLE (300*250)          /* every record's monitor alarm fires at 5:00 */

/* Timing of one hold. The last check is 5.5 s after the alarm. */
#define AG_CHECKS        6                 /* passes needed before an alarm is downgraded */
#define AG_FIRST_MS    500                 /* alarm -> first check */
#define AG_PERIOD_MS  1000                 /* between checks */
#define AG_DEADLINE_MS 300                 /* check -> verdict */
#define AG_GRACE_MS    100
#define AG_LEASE_MS   (AG_PERIOD_MS + AG_DEADLINE_MS + AG_GRACE_MS)   /* hardest limit on unearned silence */
#define AG_HOLD_MAX_MS (AG_FIRST_MS + (AG_CHECKS-1)*AG_PERIOD_MS + AG_DEADLINE_MS + AG_GRACE_MS)

enum { PRIO_ANNUNCIATOR = 45, PRIO_ARBITER = 42, PRIO_BEDSIDE = 40, PRIO_WAVEMGR = 38, PRIO_AI = 10, PRIO_GATEWAY = 9 };
enum { T_ASYSTOLE, T_BRADY, T_TACHY, T_VF, T_VT, T_COUNT };

typedef enum { PH_IDLE, PH_HELD, PH_SOUNDING, PH_UNCONFIRMED } ag_phase;
typedef enum {
    WHY_NONE, WHY_AI_REAL,                 /* the model thinks it is real */
    WHY_AI_LATE, WHY_AI_GONE, WHY_AI_ABSENT, WHY_AI_BAD,   /* no, dead, missing or malformed answer */
    WHY_TYPE_POLICY,                       /* this alarm type is never quieted */
    WHY_LEASE,                             /* nobody renewed the lease: arbiter hung */
    WHY_ARBITER_GONE, WHY_HOLD_CAP, WHY_COUNT
} ag_why;

/* ---- /dev/alarm (annunciator) ---- */
typedef struct {
    uint32_t seq; int32_t type, phase, why, passes, lease_ms, age_ms, sound_ms;   /* sound_ms: alarm -> sound */
    char record[16];
} ag_alarm_state;
typedef struct { uint32_t seq; int32_t arg; } ag_alarm_cmd;
typedef struct { int32_t type; char record[16]; } ag_alarm_raise;
#define DCMD_ALARM_GET       __DIOF(_DCMD_MISC, 1, ag_alarm_state)
#define DCMD_ALARM_RAISE     __DIOTF(_DCMD_MISC, 2, ag_alarm_raise)     /* returns seq in devctl info */
#define DCMD_ALARM_RENEW     __DIOT(_DCMD_MISC, 3, ag_alarm_cmd)
#define DCMD_ALARM_SOUND     __DIOT(_DCMD_MISC, 4, ag_alarm_cmd)        /* arg = ag_why */
#define DCMD_ALARM_DOWNGRADE __DIOT(_DCMD_MISC, 5, ag_alarm_cmd)
#define DCMD_ALARM_ACK       __DIOT(_DCMD_MISC, 6, ag_alarm_cmd)        /* the nurse */
#define DCMD_ALARM_RESET     __DION(_DCMD_MISC, 7)                      /* new patient record */

/* ---- /dev/alarmgate (arbiter) ---- */
typedef struct { float score, limit; int32_t ms, verdict; float pulse_hr, ecg_hr, ecg_flat, match; } ag_check;  /* verdict: 1 quiet, 0 real, -1 none */
typedef struct { uint32_t seq; int32_t checks, ai_connected; ag_check check[AG_CHECKS]; } ag_gate_state;
#define DCMD_GATE_GET        __DIOF(_DCMD_MISC, 16, ag_gate_state)

/* the bedside's two messages */
typedef struct { uint32_t seq; int32_t alarm_type; char record[16]; } ag_bedside_msg;
#define DCMD_GATE_BASELINE   __DIOT(_DCMD_MISC, 17, ag_bedside_msg)     /* five minutes of normal rhythm available */
#define DCMD_GATE_ALARM      __DIOT(_DCMD_MISC, 18, ag_bedside_msg)
/* ai_srv's only message: here is my last answer, give me the next job. Blocks until there is one. */
typedef struct { uint32_t nonce; float score, limit, pulse_hr, ecg_hr, ecg_flat, match; } ag_ai_answer;   /* nonce 0 = no answer */
enum { JOB_LEARN = 1, JOB_CHECK };
typedef struct { int32_t job, alarm_type, end_sample; uint32_t nonce; char record[16]; } ag_ai_job;
typedef union { ag_ai_answer answer; ag_ai_job job; } ag_ai_swap;
#define DCMD_GATE_AI         __DIOTF(_DCMD_MISC, 19, ag_ai_swap)

/* ---- /dev/patient (wavemgr) ---- */
typedef struct { int32_t present, nsamp, now; char label[8]; double gain, zero; } ag_chan_info;
#define DCMD_WAVE_INFO       __DIOF(_DCMD_MISC, 32, ag_chan_info)
enum { EV_LOADED = 1, EV_BASELINE, EV_ALARM };
typedef struct { int32_t event, alarm_type, sample; char record[16]; } ag_event;

extern const char *const ag_chan_dev[4], *const ag_type_name[T_COUNT], *const ag_why_name[WHY_COUNT], *const ag_phase_name[4];
uint64_t ag_ms(void);                                    /* monotonic milliseconds */
void ag_log_open(const char *who);
void ag_trusted(const char *who, int prio);            /* log open, locked in memory, SCHED_FIFO */
void ag_prio(int prio);                                  /* SCHED_FIFO */
void ag_arm(timer_t t, int ms);                          /* one-shot; 0 disarms */
timer_t ag_pulse_timer(int coid, int prio, int code);
void ag_log(const char *who, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#endif
