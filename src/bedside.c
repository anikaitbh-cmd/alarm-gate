/* bedside: stands in for the patient monitor. Waits for the recorded alarm, raises it, then tells the arbiter.
 * RAISE goes to the annunciator first: if everything after it is dead, the alarm still sounds.
 * The arbiter can hang, and a message to a hung server may never return. Only the tell() thread ever waits on it, so a frozen
 * arbiter cannot keep the next patient's alarm from being raised. */
#include "ag.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static int must_open(const char *p, int fl) {
    int fd; while ((fd = open(p, fl|O_CLOEXEC)) == -1) { if (errno != ENOENT) { perror(p); exit(1); } delay(50); } return fd;
}
enum { QUEUE = 8 };   /* a new patient empties it, so it only ever holds one baseline and one alarm */
static struct { int dcmd; ag_bedside_msg m; } q[QUEUE]; static unsigned head, tail;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t more = PTHREAD_COND_INITIALIZER;
static void enqueue(int dcmd, const ag_bedside_msg *m) {
    pthread_mutex_lock(&lock); if (tail-head == QUEUE) head++;
    q[tail % QUEUE].dcmd = dcmd; q[tail++ % QUEUE].m = *m; pthread_cond_signal(&more); pthread_mutex_unlock(&lock);
}
static void *tell(void *arg) {
    (void)arg; int gate = -1;
    for (;;) {
        pthread_mutex_lock(&lock); while (head == tail) pthread_cond_wait(&more, &lock);
        int dcmd = q[head % QUEUE].dcmd; ag_bedside_msg m = q[head++ % QUEUE].m; pthread_mutex_unlock(&lock);
        for (int tries = 0; tries < 2; tries++) {                         /* arbiter restarted? reopen once */
            if (gate == -1) gate = open(AG_GATE_DEV, O_RDWR|O_CLOEXEC);
            uint64_t to = 200000000ull; TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND|_NTO_TIMEOUT_REPLY, NULL, &to, NULL);
            int rc = gate == -1 ? ENOENT : devctl(gate, dcmd, &m, sizeof m, NULL); if (!rc) break;
            ag_log("bedside", "arbiter: %s", strerror(rc)); if (gate != -1) close(gate); gate = -1;
        }
    }
    return NULL;
}
int main(void) {
    ag_trusted("bedside", PRIO_BEDSIDE); int ev = must_open(AG_PATIENT_DIR "/event", O_RDONLY), al = must_open(AG_ALARM_DEV, O_RDWR); ag_event e; pthread_t t;
    if (pthread_create(&t, NULL, tell, NULL)) { perror("thread"); return 1; }
    for (;;) {
        ssize_t n = read(ev, &e, sizeof e);
        if (n == -1 && (errno == EBUSY || errno == EINTR)) { delay(10); continue; }   /* every wait slot taken: ask again. An event that has already happened needs no slot. */
        if (n != sizeof e) break;
        ag_bedside_msg m = { .alarm_type = e.alarm_type }; memcpy(m.record, e.record, 16);
        if (e.event == EV_LOADED) {
            pthread_mutex_lock(&lock); head = tail; pthread_mutex_unlock(&lock);
            devctl(al, DCMD_ALARM_RESET, NULL, 0, NULL); ag_log("bedside", "patient %s", e.record); continue;
        }
        if (e.event == EV_ALARM) {
            union { ag_alarm_raise r; } u = { { .type = e.alarm_type } }; memcpy(u.r.record, e.record, 16); int seq = 0;
            int rc = devctl(al, DCMD_ALARM_RAISE, &u, sizeof u, &seq); if (rc) { ag_log("bedside", "RAISE failed: %s", strerror(rc)); continue; }
            m.seq = (uint32_t)seq;
        }
        enqueue(e.event == EV_ALARM ? DCMD_GATE_ALARM : DCMD_GATE_BASELINE, &m);
    }
    perror("event"); return 1;
}
