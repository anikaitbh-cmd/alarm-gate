#include "ag.h"
#include <sys/mman.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/slog2.h>
const char *const ag_chan_dev[4] = { "abp", "ppg", "ecg1", "ecg2" };
const char *const ag_type_name[T_COUNT] = { "Asystole", "Bradycardia", "Tachycardia", "Ventricular flutter/fib", "Ventricular tachycardia" };
const char *const ag_phase_name[4] = { "IDLE", "HELD", "SOUNDING", "UNCONFIRMED" };
const char *const ag_why_name[WHY_COUNT] = { "", "AI says real", "AI answered late", "AI process died", "AI not running", "AI answer malformed",
    "type is never quieted", "lease ran out", "arbiter died", "hold limit reached" };
uint64_t ag_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec*1000ull + t.tv_nsec/1000000; }
static slog2_buffer_t logbuf;
/* Every process calls this before it serves anyone. It used to happen on the first ag_log(), which for the annunciator was
 * the first alarm after boot: registering waits on the logger service, a CPU hog starved the logger, and the alarm stayed
 * silent for 12 s (evidence/hog_boot.txt). Nothing on the alarm path may wait on a process that is not on it. */
void ag_log_open(const char *who) {
    slog2_buffer_set_config_t c = { .num_buffers = 1, .buffer_set_name = who, .verbosity_level = SLOG2_INFO, .buffer_config = { { "alarmgate", 8 } } };
    if (slog2_register(&c, &logbuf, 0)) logbuf = NULL;
}
void ag_trusted(const char *who, int p) {   /* log ready, every page in RAM, fixed priority */
    ag_log_open(who); ag_log(who, "starting");
    if (mlockall(MCL_CURRENT|MCL_FUTURE) == -1) { perror("mlockall"); exit(1); }
    ag_prio(p);
}
void ag_prio(int p) {
    struct sched_param s = { .sched_priority = p };
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &s)) { perror("priority"); exit(1); }   /* wrong priority = do not run */
}
void ag_arm(timer_t t, int ms) {
    struct itimerspec i = { .it_value = { ms/1000, (ms%1000)*1000000L } }; timer_settime(t, 0, &i, NULL);
}
timer_t ag_pulse_timer(int coid, int prio, int code) {
    struct sigevent e; timer_t t;
    SIGEV_PULSE_INIT(&e, coid, prio, code, 0);
    if (coid == -1 || timer_create(CLOCK_MONOTONIC, &e, &t)) { perror("timer"); exit(1); }
    return t;
}
/* slog2 writes to shared memory, so logging can never make an alarm wait for a slow console. View: slog2info -w | grep ag_ */
void ag_log(const char *who, const char *fmt, ...) {
    (void)who; va_list a; uint64_t t = ag_ms(); char b[256];
    va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a);
    if (logbuf) slog2f(logbuf, 0, SLOG2_INFO, "%llu.%03llu %s", (unsigned long long)t/1000, (unsigned long long)t%1000, b);
}
