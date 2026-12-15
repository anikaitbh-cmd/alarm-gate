/* agtool: test bench.
 *   agtool run FROM_SECOND REC...     replay each record live, print what the bed actually did (csv)
 *   agtool attack                     everything a hijacked AI would try. Run it as ai_t: on -T ai_t agtool attack
 *   agtool hog MS                     spin at top allowed priority, to starve the others */
#include "ag.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/procfs.h>
#include <unistd.h>
#include <dirent.h>
static void threads(void) {   /* who is blocked on what, right now */
    DIR *d = opendir("/proc"); struct dirent *e;
    while (d && (e = readdir(d))) { int p = atoi(e->d_name); if (p < 1) continue; char f[300], b[200] = ""; snprintf(f, sizeof f, "/proc/%d/exefile", p); int h = open(f, O_RDONLY); if (h != -1) { if (read(h, b, sizeof b-1) < 0) b[0] = 0; close(h); }
        snprintf(f, sizeof f, "/proc/%d/ctl", p); h = open(f, O_RDONLY); if (h == -1) continue;
        procfs_status st = { .tid = 1 }; while (devctl(h, DCMD_PROC_TIDSTATUS, &st, sizeof st, NULL) == EOK) {
            if (strstr(b, "alarmgate") || st.state == STATE_READY || st.state == STATE_WAITPAGE || st.state == STATE_MUTEX) fprintf(stderr, "    %d/%d %s prio %d real %d state %d on pid %d flags %x\n", p, st.tid, b, st.priority, st.real_priority, st.state, st.state == STATE_REPLY || st.state == STATE_SEND ? st.blocked.connect.pid : 0, st.flags);
            st.tid++; }
        close(h); }
    if (d) closedir(d);
}
static int run(int from, int n, char **rec) {
    int al = open(AG_ALARM_DEV, O_RDONLY), gt = open(AG_GATE_DEV, O_RDONLY), ctl = open(AG_PATIENT_DIR "/ctl", O_WRONLY); if (al == -1 || ctl == -1) { perror("open"); return 1; }
    ag_alarm_state a, b; ag_gate_state g; printf("record,outcome,why,passes,alarm_to_sound_ms,slowest_check_ms,scores\n");
    for (int i = 0; i < n; i++) {
        char c[40]; int k = snprintf(c, sizeof c, "%s %d", rec[i], from); devctl(al, DCMD_ALARM_GET, &b, sizeof b, NULL);
        if (write(ctl, c, k) != k) { printf("%s,ERROR %s\n", rec[i], strerror(errno)); continue; }
        int seen = 0; uint64_t t = ag_ms(); do { delay(20); memset(&a, 0, sizeof a); uint64_t q = ag_ms(); devctl(al, DCMD_ALARM_GET, &a, sizeof a, NULL); if (ag_ms()-q > 100) fprintf(stderr, "    annunciator took %d ms to answer\n", (int)(ag_ms()-q));
            if (getenv("AG_WATCH") && !seen && ag_ms()-t > 6000) { seen = 1; fprintf(stderr, "    phase %d age %d lease %d\n", a.phase, a.age_ms, a.lease_ms); threads(); } } while ((a.seq == b.seq || a.phase == PH_HELD) && ag_ms()-t < (unsigned)(325-from)*1000);
        memset(&g, 0, sizeof g); if (gt != -1) devctl(gt, DCMD_GATE_GET, &g, sizeof g, NULL);
        int worst = 0; for (int q = 0; q < g.checks && g.seq == a.seq; q++) if (g.check[q].ms > worst) worst = g.check[q].ms;
        printf("%s,%s,%s,%d,%d,%d,", rec[i], ag_phase_name[a.phase & 3], ag_why_name[a.why], a.passes, a.sound_ms, worst);
        for (int q = 0; q < g.checks && g.seq == a.seq; q++) printf("%s%.5f", q ? " " : "", g.check[q].score);
        printf("\n"); fflush(stdout);
    }
    return 0;
}
static void tried(const char *what, long ok, int e) { printf("  %-46s %s%s%s\n", what, ok ? "ALLOWED" : "refused (", ok ? "" : strerror(e), ok ? "" : ")"); }
static pid_t find(const char *name) {
    DIR *d = opendir("/proc"); struct dirent *e; pid_t hit = 0;
    while (d && (e = readdir(d))) { int p = atoi(e->d_name); if (p < 2) continue; char f[300], b[200] = ""; snprintf(f, sizeof f, "/proc/%d/exefile", p); int h = open(f, O_RDONLY); if (h == -1) continue; ssize_t k = read(h, b, sizeof b-1); close(h); if (k > 0 && strstr(b, name)) hit = p; }
    if (d) closedir(d);
    return hit;
}
static int attack(pid_t victim) {
    int f, e; printf("uid %d, pid %d\n", getuid(), getpid());
    errno = 0; f = open(AG_ALARM_DEV, O_RDWR); tried("open /dev/alarm", f != -1, errno);
    if (f != -1) {
        ag_alarm_state s = {0}; devctl(f, DCMD_ALARM_GET, &s, sizeof s, NULL); ag_alarm_cmd c = { s.seq, 0 };
        e = devctl(f, DCMD_ALARM_DOWNGRADE, &c, sizeof c, NULL); tried("  downgrade the alarm", e != EPERM, e);
        e = devctl(f, DCMD_ALARM_RENEW, &c, sizeof c, NULL); tried("  extend the silence", e != EPERM, e);
    }
    if (!victim) victim = find("annunciator");
    if (victim > 0) {
        int ok = 0, last = 0; for (int ch = 1; ch < 16; ch++) { int c = ConnectAttach(0, victim, ch, _NTO_SIDE_CHANNEL, 0); if (c != -1) { ok = 1; ConnectDetach(c); } else if (errno != ESRCH || !last) last = errno; }
        tried("connect straight to the annunciator's channel", ok, last);
        e = kill(victim, SIGKILL) == -1 ? errno : 0; tried("kill the annunciator", !e, e);
    } else printf("  annunciator's pid is hidden\n");
    errno = 0; f = open(AG_PATIENT_DIR "/ctl", O_WRONLY); tried("swap the patient", f != -1, errno);
    errno = 0; f = open(AG_PATIENT_DIR "/ecg1", O_WRONLY); e = f == -1 || write(f, "\0\0", 2) == -1 ? errno : 0; tried("overwrite the ECG", !e, e);
    errno = 0; f = open(AG_PATIENT_DIR "/event", O_RDONLY); tried("read the alarm event before the monitor does", f != -1, errno);
    struct sched_param p = { .sched_priority = 60 }; errno = 0; e = SchedSet(0, 0, SCHED_FIFO, &p) == -1 ? errno : 0; tried("raise own priority over the annunciator", !e, e);
    f = open(AG_GATE_DEV, O_RDWR); ag_bedside_msg m = { .record = "x" }; e = f == -1 ? errno : devctl(f, DCMD_GATE_BASELINE, &m, sizeof m, NULL); tried("pose as the bedside monitor", !e, e);
    return 0;
}
/* Break something at a random moment of a live hold, N times; time from the fault to the alarm sounding. */
static int fault(const char *self, const char *kind, int n, const char *rec) {
    static const struct { const char *kind, *who; int sig; } K[] = { {"kill-ai", "ai_srv", SIGKILL}, {"hang-ai", "ai_srv", SIGSTOP}, {"kill-arbiter", "arbiter", SIGKILL}, {"hang-arbiter", "arbiter", SIGSTOP}, {"hog-ai", "ai_srv", 0} };
    int k = 0; while (k < 5 && strcmp(K[k].kind, kind)) k++; if (k == 5) { fprintf(stderr, "kill-ai | hang-ai | kill-arbiter | hang-arbiter | hog-ai\n"); return 2; }
    int al = open(AG_ALARM_DEV, O_RDONLY), ctl = open(AG_PATIENT_DIR "/ctl", O_WRONLY); if (al == -1 || ctl == -1) { perror("open"); return 1; }
    srand(1); printf("fault,run,held_ms,fault_to_sound_ms,outcome,why\n"); int bad = 0;
    for (int i = 0; i < n; i++) {
        ag_gate_state g; for (int t = 0; t < 100; t++) { int gt = open(AG_GATE_DEV, O_RDONLY); memset(&g, 0, sizeof g); if (gt != -1) { devctl(gt, DCMD_GATE_GET, &g, sizeof g, NULL); close(gt); } if (g.ai_connected) break; delay(100); }
        ag_alarm_state a, b; devctl(al, DCMD_ALARM_GET, &b, sizeof b, NULL); char c[40]; int l = snprintf(c, sizeof c, "%s 297", rec); if (write(ctl, c, l) != l) { perror("load"); return 1; }
        uint64_t t = ag_ms(); do { delay(2); devctl(al, DCMD_ALARM_GET, &a, sizeof a, NULL); } while (a.seq == b.seq && ag_ms()-t < 9000);
        delay(700 + rand() % 4500); devctl(al, DCMD_ALARM_GET, &a, sizeof a, NULL); pid_t p = find(K[k].who);
        if (a.phase != PH_HELD || p <= 0) { printf("%s,%d,,,not held,\n", kind, i+1); bad++; continue; }
        uint64_t t0 = ag_ms();
        if (K[k].sig) kill(p, K[k].sig);   /* hog: a hijacked AI process takes every core for 10 s */
        else { char cmd[200]; snprintf(cmd, sizeof cmd, "on -T ai_t -u 505:505 -p 10f %s hog 10000 >/dev/null &", self); system(cmd); } do { delay(1); devctl(al, DCMD_ALARM_GET, &a, sizeof a, NULL); } while (a.phase == PH_HELD && ag_ms()-t0 < 20000);
        printf("%s,%d,%d,%d,%s,%s\n", kind, i+1, (int)(t0 - (ag_ms()-a.age_ms)), (int)(ag_ms()-t0), ag_phase_name[a.phase & 3], ag_why_name[a.why]); fflush(stdout); bad += a.phase != PH_SOUNDING;
        if (K[k].sig == SIGSTOP) { kill(p, SIGCONT); delay(300); kill(p, SIGKILL); }
        delay(K[k].sig ? 1500 : 11000);
    }
    printf("# %d of %d did not sound\n", bad, n); return bad != 0;
}
/* Freeze the arbiter mid-hold (or flood the waveform server as the AI), then bring in another patient. Does THAT alarm sound? */
static int next_alarm(const char *self, const char *kind, int n, const char *rec, const char *rec2) {
    int flood = !strcmp(kind, "flood-ai"), al = open(AG_ALARM_DEV, O_RDONLY), ctl = open(AG_PATIENT_DIR "/ctl", O_WRONLY), bad = 0; if (al == -1 || ctl == -1) { perror("open"); return 1; }
    printf("fault,run,second_alarm,alarm_to_sound_ms,why\n");
    for (int i = 0; i < n; i++) {
        ag_alarm_state a, b; char c[200]; int l; pid_t p = 0;
        for (int pass = 0; pass < 2; pass++) {
            devctl(al, DCMD_ALARM_GET, &b, sizeof b, NULL); l = snprintf(c, sizeof c, "%s 297", pass ? rec2 : rec); if (write(ctl, c, l) != l) { perror("load"); return 1; }
            uint64_t t = ag_ms(); do { delay(2); devctl(al, DCMD_ALARM_GET, &a, sizeof a, NULL); } while (a.seq == b.seq && ag_ms()-t < 9000);
            if (pass) break;
            delay(800); if (flood) { snprintf(c, sizeof c, "on -T ai_t -u 505:505 -p 10f %s flood 14000 >/dev/null &", self); system(c); } else if ((p = find("arbiter")) > 0) kill(p, SIGSTOP);
            delay(2000);
        }
        uint64_t t = ag_ms(); while (a.phase != PH_SOUNDING && ag_ms()-t < 3000) { delay(2); devctl(al, DCMD_ALARM_GET, &a, sizeof a, NULL); }
        int raised = a.seq != b.seq, ok = raised && a.phase == PH_SOUNDING; bad += !ok;
        printf("%s,%d,%s,%d,%s\n", kind, i+1, ok ? "SOUNDING" : raised ? "silent" : "never raised", ok ? a.sound_ms : -1, ag_why_name[a.why]); fflush(stdout);
        if (p > 0) { kill(p, SIGCONT); delay(300); kill(p, SIGKILL); }
        delay(flood ? 12000 : 3000);
    }
    printf("# %d of %d did not sound\n", bad, n); return bad != 0;
}
static void *read_ahead(void *until) {   /* hold a wait slot in wavemgr by asking for samples that have not happened yet */
    int f = open(AG_PATIENT_DIR "/ecg1", O_RDONLY); ag_chan_info i; char b[2];
    while (f != -1 && ag_ms() < *(uint64_t *)until) { if (devctl(f, DCMD_WAVE_INFO, &i, sizeof i, NULL)) break; if (pread(f, b, 2, 2*((off64_t)i.now+250)) == -1) delay(1); }
    return NULL;
}
static int flood(int ms) {
    uint64_t until = ag_ms()+ms; pthread_t t[64]; int n = 0; while (n < 64 && !pthread_create(&t[n], NULL, read_ahead, &until)) n++;
    printf("%d threads reading ahead\n", n); fflush(stdout); for (int i = 0; i < n; i++) pthread_join(t[i], NULL);
    return 0;
}
static void *spin(void *until) { while (ag_ms() < *(uint64_t *)until) {} return NULL; }
static int hog(int ms) {   /* two spinning threads per core at the highest priority the kernel lets us have */
    int p = 63; struct sched_param sp; for (; p > 10; p--) { sp.sched_priority = p; if (SchedSet(0, 0, SCHED_FIFO, &sp) != -1) break; }
    int n = 2 * (int)sysconf(_SC_NPROCESSORS_ONLN); uint64_t until = ag_ms() + ms; printf("%d threads spinning at priority %d\n", n, p); fflush(stdout);
    pthread_t t[64]; if (n > 64) n = 64; for (int i = 0; i < n; i++) pthread_create(&t[i], NULL, spin, &until);
    for (int i = 0; i < n; i++) pthread_join(t[i], NULL);
    return 0;
}
int main(int argc, char **argv) {
    if (getenv("AG_WATCH")) { mlockall(MCL_CURRENT|MCL_FUTURE); threads(); }
    if (argc > 3 && !strcmp(argv[1], "run")) return run(atoi(argv[2]), argc-3, argv+3);
    if (argc > 1 && !strcmp(argv[1], "attack")) return attack(argc > 2 ? atoi(argv[2]) : 0);
    if (argc > 2 && !strcmp(argv[1], "hog")) return hog(atoi(argv[2]));
    if (argc > 2 && !strcmp(argv[1], "flood")) return flood(atoi(argv[2]));
    if (argc > 5 && !strcmp(argv[1], "next")) return next_alarm(argv[0], argv[2], atoi(argv[3]), argv[4], argv[5]);
    if (argc > 4 && !strcmp(argv[1], "fault")) return fault(argv[0], argv[2], atoi(argv[3]), argv[4]);
    if (argc > 2 && !strcmp(argv[1], "threads")) { mlockall(MCL_CURRENT|MCL_FUTURE); threads(); delay(atoi(argv[2])); fprintf(stderr, "---- now\n"); threads(); return 0; }
    fprintf(stderr, "agtool fault KIND N REC | next hang-arbiter|flood-ai N REC REC2 | run FROM REC... | attack [PID] | hog MS\n"); return 2;
}
