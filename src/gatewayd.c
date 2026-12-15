/* gatewayd: the screen at the nurses' station. A small HTTP server; the page streams /stream.
 * It can show everything and acknowledge an alarm. It cannot hold or downgrade one. */
#include "ag.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
/* The page is linked into the program: the policy gives this process no way to open a file. */
__asm__(".section .rodata\npage: .incbin \"web/index.html\"\npage_end: .byte 0\n.text");
extern const char page[], page_end[]; static _Atomic int clients;
typedef struct { char b[32768]; int n; } buf;
static void put(buf *o, const char *f, ...) {
    va_list a; va_start(a, f); int n = vsnprintf(o->b+o->n, sizeof o->b-o->n, f, a); va_end(a);
    if (n > 0 && o->n+n < (int)sizeof o->b) o->n += n;
}
static int all(int s, const char *b, int n) { while (n > 0) { ssize_t k = send(s, b, n, 0); if (k <= 0) return -1; b += k; n -= k; } return 0; }
static float num(float x) { return x == x && x < 1e9f && x > -1e9f ? x : -1; }
/* The arbiter can hang, and a message to a hung server never returns. Only this thread ever waits on it, so the alarm on
 * the screen does not: the stream copies the last answer and calls the arbiter dead once that answer is AG_STALE old. */
#define AG_STALE 500
static pthread_mutex_t gate_lock = PTHREAD_MUTEX_INITIALIZER; static ag_gate_state gate_last; static uint64_t gate_at;
static void *watch_gate(void *arg) {
    (void)arg; int gt = -1;
    for (;; delay(20)) {
        ag_gate_state g = {0}; uint64_t t = ag_ms(); if (gt == -1 && (gt = open(AG_GATE_DEV, O_RDONLY)) == -1) continue;
        if (devctl(gt, DCMD_GATE_GET, &g, sizeof g, NULL)) { close(gt); gt = -1; continue; }
        pthread_mutex_lock(&gate_lock); gate_last = g; gate_at = t; pthread_mutex_unlock(&gate_lock);
    }
    return NULL;
}
static void stream(int s) {
    int w[4], al = open(AG_ALARM_DEV, O_RDONLY), last = -1; long pos[4] = {0}; buf *o = malloc(sizeof *o);
    for (int c = 0; c < 4; c++) { char p[64]; snprintf(p, sizeof p, AG_PATIENT_DIR "/%s", ag_chan_dev[c]); w[c] = open(p, O_RDONLY|O_NONBLOCK); }
    const char *h = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n\r\n"; if (!o || all(s, h, strlen(h))) goto out;
    for (;;) {
        ag_alarm_state a = {0}; ag_gate_state g = {0}; ag_chan_info ci[4] = {{0}}; o->n = 0;
        int ea = devctl(al, DCMD_ALARM_GET, &a, sizeof a, NULL);
        uint64_t t = ag_ms(); int eg, newer = 0;   /* give the arbiter 80 ms to say which check led to this state, then go without it */
        for (int i = 0; i < 9 && !newer; i++) {
            if (i) delay(10);
            pthread_mutex_lock(&gate_lock); g = gate_last; newer = gate_at >= t; eg = !gate_at || ag_ms()-gate_at > AG_STALE; pthread_mutex_unlock(&gate_lock);
        }
        for (int c = 0; c < 4; c++) devctl(w[c], DCMD_WAVE_INFO, &ci[c], sizeof ci[c], NULL);
        int now = ci[0].now, fresh = last < 0 || now < last || now > last+2000; last = now;
        put(o, "data:{\"now\":%d,\"fresh\":%d,\"annunciator\":%d,\"arbiter\":%d,\"ai\":%d,", now, fresh, !ea, !eg, g.ai_connected);
        put(o, "\"alarm\":{\"seq\":%u,\"phase\":\"%s\",\"type\":\"%s\",\"why\":\"%s\",\"passes\":%d,\"lease\":%d,\"age\":%d,\"sound\":%d,\"record\":\"%s\"},\"checks\":[",
            a.seq, ag_phase_name[a.phase & 3], a.type >= 0 && a.type < T_COUNT ? ag_type_name[a.type] : "", a.why >= 0 && a.why < WHY_COUNT ? ag_why_name[a.why] : "",
            a.passes, a.lease_ms, a.age_ms, a.sound_ms, a.record);
        for (int i = 0; i < g.checks && i < AG_CHECKS && g.seq == a.seq; i++) {
            ag_check *k = &g.check[i]; put(o, "%s{\"score\":%.4f,\"limit\":%.4f,\"ms\":%d,\"ok\":%d,\"pulse\":%.0f,\"ecg\":%.0f,\"flat\":%.2f}", i ? "," : "", num(k->score), num(k->limit), k->ms, k->verdict, num(k->pulse_hr), num(k->ecg_hr), num(k->ecg_flat));
        }
        put(o, "],\"waves\":[");
        for (int c = 0; c < 4; c++) {
            if (fresh) pos[c] = now > 2000 ? now-2000 : 0;
            int16_t v[500]; put(o, "%s{\"label\":\"%s\",\"on\":%d,\"at\":%ld,\"v\":[", c ? "," : "", ci[c].label, ci[c].present, pos[c]);
            if (ci[c].present) { ssize_t k = pread(w[c], v, sizeof v, 2*pos[c]); for (int i = 0; i < k/2; i++) put(o, i ? ",%d" : "%d", v[i]); if (k > 0) pos[c] += k/2; }
            put(o, "]}");
        }
        put(o, "]}\n\n"); if (all(s, o->b, o->n)) break;
        delay(100);
    }
out: for (int c = 0; c < 4; c++) close(w[c]);
    close(al);
    free(o);
}
static void reply(int s, const char *st, const char *type, const char *b, int n) {
    char h[200]; int k = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n", st, type, n); if (!all(s, h, k)) all(s, b, n);
}
static void text(int s, const char *st, const char *b) { reply(s, st, "text/plain", b, strlen(b)); }
static void *serve(void *arg) {
    int s = (int)(intptr_t)arg, n = 0; char r[2048], rec[16]; unsigned q; int at;
    while (n < (int)sizeof r-1) { ssize_t k = recv(s, r+n, sizeof r-1-n, 0); if (k <= 0) goto out; n += k; r[n] = 0; if (strstr(r, "\r\n\r\n")) break; }
    r[n] = 0;
    if (!strncmp(r, "GET / ", 6)) {
        reply(s, "200 OK", "text/html; charset=utf-8", page, (int)(page_end-page));
    } else if (!strncmp(r, "GET /stream ", 12)) stream(s);
    else if (sscanf(r, "POST /load/%15[a-z0-9]/%d ", rec, &at) == 2) {
        char c[40]; int f = open(AG_PATIENT_DIR "/ctl", O_WRONLY), k = snprintf(c, sizeof c, "%s %d", rec, at); ssize_t w = f == -1 ? -1 : write(f, c, k);
        text(s, w == k ? "200 OK" : "404 Not Found", w == k ? "ok" : strerror(errno)); if (f != -1) close(f);
    } else if (sscanf(r, "POST /ack/%u ", &q) == 1) {
        ag_alarm_cmd c = { q, 0 }; int f = open(AG_ALARM_DEV, O_RDWR), e = f == -1 ? errno : devctl(f, DCMD_ALARM_ACK, &c, sizeof c, NULL);
        text(s, e ? "409 Conflict" : "200 OK", e ? strerror(e) : "ok"); if (f != -1) close(f);
    } else text(s, "404 Not Found", "not found");
out: close(s); clients--; return NULL;
}
int main(void) {
    ag_log_open("gatewayd"); ag_prio(PRIO_GATEWAY); signal(SIGPIPE, SIG_IGN); int l = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(8080) }; setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (l == -1 || bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 8)) { perror("port 8080"); return 1; }
    pthread_t gw; if (pthread_create(&gw, NULL, watch_gate, NULL)) { perror("gate thread"); return 1; }
    for (;;) {
        int s = accept(l, NULL, NULL); pthread_t t; if (s == -1) continue;
        struct timeval tv = { 5, 0 }; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (clients >= 8 || pthread_create(&t, NULL, serve, (void *)(intptr_t)s)) { close(s); continue; }
        clients++; pthread_detach(t);
    }
}
