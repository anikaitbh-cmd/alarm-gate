#include "feats.h"
#include "filters.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MIND(a,b) ((a)<(b)?(a):(b))
#define MAXD(a,b) ((a)>(b)?(a):(b))
#define MINGAP 62                     /* 0.25 s refractory between beats */
#define FLOOR  1e-3                   /* 1 uV (or 0.001 mmHg): below this a "beat" is rounding noise on a dead lead */
enum { NCH = 13, NE = 22, NP = 9 };

/* ---------- small statistics ---------- */
static int cmpd(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y);
}
static double mean(const double *v, int n) { double s = 0; for (int i = 0; i < n; i++) s += v[i]; return s / n; }
static double var(const double *v, int n) {
    double m = mean(v, n), s = 0; for (int i = 0; i < n; i++) s += (v[i]-m)*(v[i]-m); return s / n;
}
static double vmin(const double *v, int n) { double m = v[0]; for (int i = 1; i < n; i++) if (v[i] < m) m = v[i]; return m; }
static double vmax(const double *v, int n) { double m = v[0]; for (int i = 1; i < n; i++) if (v[i] > m) m = v[i]; return m; }
static double ptp(const double *v, int n) { return vmax(v, n) - vmin(v, n); }
static double pct_sorted(const double *s, int n, double p) {   /* linear interpolation between ranks */
    double r = p / 100 * (n-1); int i = (int)floor(r); double f = r - i;
    return i+1 < n ? s[i] + (s[i+1]-s[i])*f : s[n-1];
}
/* sorted copy; caller frees */
static double *sorted(const double *v, int n) {
    double *s = malloc(sizeof *s * (n ? n : 1)); if (!s) return NULL;
    memcpy(s, v, sizeof *s * n); qsort(s, n, sizeof *s, cmpd); return s;
}
static double pct(const double *v, int n, double p) {
    double *s = sorted(v, n); if (!s) return NAN; double r = pct_sorted(s, n, p); free(s); return r;
}
static double median(const double *v, int n) {
    double *s = sorted(v, n); if (!s) return NAN;
    double r = n % 2 ? s[n/2] : (s[n/2-1] + s[n/2]) / 2; free(s); return r;
}
/* min or max of the k-point moving average */
static double roll(const double *v, int n, int k, int want_max) {
    if (n < k) return NAN;
    double best = 0;
    for (int i = 0; i + k <= n; i++) { double m = mean(v+i, k); if (!i || (want_max ? m > best : m < best)) best = m; }
    return best;
}

/* ---------- zero-phase filter (odd extension, steady-state start) ---------- */
static void run_iir(const ag_iir *f, double *x, int n, double x0) {
    double z[5] = {0}; int m = f->n;
    for (int i = 0; i < m-1; i++) z[i] = f->zi[i] * x0;
    for (int i = 0; i < n; i++) {
        double in = x[i], y = f->b[0]*in + z[0];
        for (int k = 1; k < m-1; k++) z[k-1] = f->b[k]*in + z[k] - f->a[k]*y;
        z[m-2] = f->b[m-1]*in - f->a[m-1]*y;
        x[i] = y;
    }
}
static void rev(double *x, int n) { for (int i = 0, j = n-1; i < j; i++, j--) { double t = x[i]; x[i] = x[j]; x[j] = t; } }
static int filtfilt(const ag_iir *f, const double *x, int n, double *y) {
    int p = 3 * f->n, m = n + 2*p; double *e = malloc(sizeof *e * m); if (!e) return -1;
    for (int i = 0; i < p; i++) { e[i] = 2*x[0] - x[p-i]; e[n+p+i] = 2*x[n-1] - x[n-2-i]; }
    memcpy(e+p, x, sizeof *e * n);
    run_iir(f, e, m, e[0]); rev(e, m); run_iir(f, e, m, e[0]); rev(e, m);
    for (int i = 0; i < n; i++) y[i] = rint(e[p+i]*1e6)/1e6;   /* snap to 1 nV: equal peaks must tie the same way on every CPU */
    free(e); return 0;
}
/* 0.1 s centered moving average of |x| */
static int envelope(double *y, int n) {
    enum { W = 25 }; double *c = malloc(sizeof *c * n); if (!c) return -1;
    for (int i = 0; i < n; i++) c[i] = fabs(y[i]);
    for (int i = 0; i < n; i++) {              /* plain sum, not a running one: a flat lead must stay exactly flat */
        double s = 0; for (int k = MAXD(0, i-W/2); k < MIND(n, i+W/2+1); k++) s += c[k];
        y[i] = s / W;
    }
    free(c); return 0;
}

/* ---------- peak finder ---------- */
typedef struct { double v; int i; } pkref;
static int cmppk(const void *a, const void *b) {
    const pkref *p = a, *q = b; if (p->v != q->v) return p->v < q->v ? -1 : 1; return p->i - q->i;
}
/* Local maxima at least MINGAP apart (tallest kept), then height or prominence. Returns count. */
static int peaks(const double *y, int n, double height, double prom, int *out, int max) {
    int *pk = malloc(sizeof *pk * (n/2+1)), np = 0; if (!pk) return -1;
    for (int i = 1; i < n-1; ) {
        if (y[i-1] < y[i]) {
            int a = i+1; while (a < n-1 && y[a] == y[i]) a++;
            if (y[a] < y[i]) { int mid = (i + a-1) / 2; if (!(y[mid] < height)) pk[np++] = mid; i = a; }
        }
        i++;
    }
    char *keep = malloc(np+1); pkref *o = malloc(sizeof *o * (np+1));
    if (!keep || !o) { free(pk); free(keep); free(o); return -1; }
    for (int i = 0; i < np; i++) { keep[i] = 1; o[i].v = y[pk[i]]; o[i].i = i; }
    qsort(o, np, sizeof *o, cmppk);
    for (int r = np-1; r >= 0; r--) {
        int j = o[r].i; if (!keep[j]) continue;
        for (int k = j-1; k >= 0 && pk[j]-pk[k] < MINGAP; k--) keep[k] = 0;
        for (int k = j+1; k < np && pk[k]-pk[j] < MINGAP; k++) keep[k] = 0;
    }
    int c = 0;
    for (int j = 0; j < np && c < max; j++) {
        if (!keep[j]) continue;
        int p = pk[j];
        if (prom >= 0) {
            double l = y[p], r = y[p];
            for (int i = p; i >= 0 && y[i] <= y[p]; i--) if (y[i] < l) l = y[i];
            for (int i = p; i < n && y[i] <= y[p]; i++) if (y[i] < r) r = y[i];
            if (y[p] - MAXD(l, r) < prom) continue;
        }
        out[c++] = p;
    }
    free(pk); free(keep); free(o); return c;
}

/* ---------- beats in one channel ---------- */
typedef struct { int n; double t[AG_MAXPK], amp[AG_MAXPK]; } beatlist;
/* x must already have NaN replaced by 0 */
static int find_beats(const double *x, int n, int ecg, beatlist *b) {
    b->n = 0; if (ptp(x, n) < 1e-6) return 0;
    double *y = malloc(sizeof *y * n); int *pk = malloc(sizeof *pk * AG_MAXPK);
    if (!y || !pk) { free(y); free(pk); return -1; }
    filtfilt(ecg ? &AG_BP_5_25 : &AG_BP_05_8, x, n, y); if (ecg) envelope(y, n);
    double *s = sorted(y, n), sc = pct_sorted(s, n, 95) - pct_sorted(s, n, 5); free(s);
    int c = peaks(y, n, ecg ? FLOOR : -INFINITY, MAXD(.35*sc, FLOOR), pk, AG_MAXPK);
    for (int i = 0; i < c; i++) { b->t[i] = pk[i] / (double)AG_FS; b->amp[i] = y[pk[i]]; }
    b->n = c; free(y); free(pk); return c;
}
static double rate_run(const double *t, int n, int k, int want_max) {
    if (n <= k) return 60*(n-1) / (t[n-1]-t[0]);
    double best = 0;
    for (int i = 0; i < n-k; i++) { double h = 60*k / (t[i+k]-t[i]); if (!i || (want_max ? h > best : h < best)) best = h; }
    return best;
}
static void chan_feats(const double *x, int ecg, double *f) {
    for (int i = 0; i < NCH; i++) f[i] = NAN;
    if (!x) return;
    const int n = AG_WIN; static _Thread_local beatlist b; double ibi[AG_MAXPK];
    if (find_beats(x, n, ecg, &b) < 3) return;
    int m = b.n; for (int i = 0; i < m-1; i++) ibi[i] = b.t[i+1]-b.t[i];
    double med = median(ibi, m-1), reg = 0, gap = MAXD(MAXD(vmax(ibi, m-1), b.t[0]), n/(double)AG_FS - b.t[m-1]);
    for (int i = 0; i < m-1; i++) reg += fabs(ibi[i]-med) < .2*med;
    double *hp = malloc(sizeof *hp * n); if (!hp) return;
    filtfilt(&AG_HP_20, x, n, hp);
    double mu = mean(x, n), vx = var(x, n), sd = sqrt(vx) + 1e-9, k4 = 0, flat = 0;
    for (int i = 0; i < n; i++) { double z = (x[i]-mu)/sd; k4 += z*z*z*z; }
    for (int i = 0; i < n-1; i++) flat += fabs(x[i+1]-x[i]) < 1e-9;
    f[0] = m; f[1] = 60/med; f[2] = reg/(m-1); f[3] = sqrt(var(ibi, m-1))/mean(ibi, m-1); f[4] = gap;
    f[5] = rate_run(b.t, m, 4, 0); f[6] = rate_run(b.t, m, 4, 1); f[7] = rate_run(b.t, m, 12, 1);
    f[8] = sqrt(var(b.amp, m))/(fabs(mean(b.amp, m))+1e-9); f[9] = vmin(b.amp, m)/(median(b.amp, m)+1e-9);
    f[10] = var(hp, n)/(vx+1e-12); f[11] = k4/n; f[12] = flat/(n-1);
    free(hp);
}

/* ---------- heartbeat shape against the patient's own normal beat ---------- */
static int qrs(const double *x, int n, int *pk) {
    enum { C = 8*AG_FS }; double *e = malloc(sizeof *e * n); int c = 0; if (!e) return 0;
    filtfilt(&AG_BP_5_25, x, n, e); envelope(e, n);
    for (int i = 0; i < n; i += C) {           /* threshold per 8 s, so one artifact cannot hide the rest */
        int m = MIND(C, n-i); if (m < AG_FS) continue;
        int k = peaks(e+i, m, MAXD(.4*pct(e+i, m, 97), FLOOR), -1, pk+c, AG_MAXPK-c);
        for (int j = 0; j < k; j++) pk[c+j] += i;
        c += k;
    }
    free(e); return c;
}
typedef double beat[AG_QLEN];
static int cut(const double *y, int n, const int *pk, int np, beat *B, int *at) {
    enum { H = 40, G = 15 }; int c = 0;
    for (int j = 0; j < np; j++) {
        int p = pk[j], q = p-G; if (p-G-H < 0 || p+G+H >= n) continue;
        for (int i = p-G; i <= p+G; i++) if (fabs(y[i]) > fabs(y[q])) q = i;
        memcpy(B[c], y+q-H, sizeof(beat)); at[c++] = p;
    }
    return c;
}
static double width(const double *b) {         /* share of the beat window holding 80% of its energy */
    double tot = 0, e = 0; int c = 0; for (int i = 0; i < AG_QLEN; i++) tot += b[i]*b[i];
    for (int i = 0; i < AG_QLEN; i++) { e += b[i]*b[i]; double r = e/(tot+1e-12); c += r > .1 && r < .9; }
    return c / (double)AG_QLEN;
}
static double corr(const double *b, const double *t) {
    double mb = mean(b, AG_QLEN), mt = mean(t, AG_QLEN), s = 0, nb = 0, nt = 0;
    for (int i = 0; i < AG_QLEN; i++) { double u = b[i]-mb, v = t[i]-mt; s += u*v; nb += u*u; nt += v*v; }
    return s / (sqrt(nb)*sqrt(nt) + 1e-12);
}
static void learn_ecg(const double *x, int n, ag_ecg_base *b) {
    b->ok = 0; if (!x) return;
    double *y = malloc(sizeof *y * n), *v = malloc(sizeof *v * AG_MAXPK), *c = malloc(sizeof *c * AG_MAXPK);
    int *pk = malloc(sizeof *pk * AG_MAXPK), *at = malloc(sizeof *at * AG_MAXPK); beat *B = malloc(sizeof *B * AG_MAXPK);
    if (!y || !v || !c || !pk || !at || !B) goto done;
    filtfilt(&AG_BP_05_40, x, n, y);
    int np = qrs(x, n, pk), m = cut(y, n, pk, np, B, at); if (m < 20) goto done;
    for (int i = 0; i < AG_QLEN; i++) { for (int j = 0; j < m; j++) v[j] = B[j][i]; b->t[i] = median(v, m); }
    for (int r = 0; r < 2; r++) {              /* refine: keep only beats that look like the template */
        int g = 0; for (int j = 0; j < m; j++) { c[j] = corr(B[j], b->t); g += c[j] > .8; }
        if (g < 10) break;
        for (int i = 0; i < AG_QLEN; i++) { int k = 0; for (int j = 0; j < m; j++) if (c[j] > .8) v[k++] = B[j][i]; b->t[i] = median(v, k); }
    }
    b->good = 0; for (int j = 0; j < m; j++) { c[j] = corr(B[j], b->t); b->good += c[j] > .8; }
    b->good /= m; b->q = median(c, m);
    for (int j = 0; j < m; j++) v[j] = width(B[j]);
    b->w = median(v, m);
    for (int j = 0; j < m; j++) v[j] = ptp(B[j], AG_QLEN);
    b->a = median(v, m);
    for (int j = 0; j < np-1; j++) v[j] = (pk[j+1]-pk[j])/(double)AG_FS;
    b->rr = median(v, np-1);
    int k = 0; for (int i = 0; i < n-2*AG_FS; i += 2*AG_FS) v[k++] = sqrt(var(y+i, 2*AG_FS));
    b->sd = median(v, k); b->ok = 1;
done:
    free(y); free(v); free(c); free(pk); free(at); free(B);
}
/* Fibrillation looks like one slow sine: power in 2-8 Hz, and how pure the strongest tone is. */
static void vf_spectrum(const double *y, double *vf, double *pur) {
    enum { N = 4*AG_FS, K0 = 4, K1 = 160 }; static double cs[N], sn[N], hann[N]; static int ready;
    if (!ready) { for (int i = 0; i < N; i++) { cs[i] = cos(2*M_PI*i/N); sn[i] = sin(2*M_PI*i/N); hann[i] = .5-.5*cos(2*M_PI*i/(N-1)); } ready = 1; }
    double P[K1] = {0}, w[N], tot = 1e-12, band = 0; int k = 0; double top = 0;
    for (int i = 0; i < N; i++) w[i] = y[i]*hann[i];
    for (int q = K0; q < K1; q++) {
        double re = 0, im = 0; int j = 0;
        for (int i = 0; i < N; i++) { re += w[i]*cs[j]; im += w[i]*sn[j]; j += q; if (j >= N) j -= N; }
        P[q] = re*re + im*im; tot += P[q];
        if (q >= 8 && q <= 32) { band += P[q]; if (P[q] > top) { top = P[q]; k = q; } }
    }
    double s = 0; if (k) for (int q = k-2; q <= k+2; q++) s += P[q];
    *vf = band/tot; *pur = s/tot;
}
static int win_ecg(const double *x, const ag_ecg_base *b, double *f, double *et) {
    for (int i = 0; i < NE; i++) f[i] = NAN;
    const int n = AG_WIN; if (!x || !b->ok || ptp(x, n) < 1e-6) return 0;
    double y[AG_WIN], v[AG_MAXPK], c[AG_MAXPK], a[AG_MAXPK], w[AG_MAXPK]; int pk[AG_MAXPK], at[AG_MAXPK], k = 0;
    static _Thread_local beat B[AG_MAXPK];
    filtfilt(&AG_BP_05_40, x, n, y);
    int np = qrs(x, n, pk), m = cut(y, n, pk, np, B, at);
    for (int i = 0; i <= n-2*AG_FS; i += AG_FS/2) v[k++] = sqrt(var(y+i, 2*AG_FS))/(b->sd+1e-9);
    f[0] = b->q; f[1] = b->good; f[2] = 60/b->rr; f[3] = vmin(v, k); f[4] = vmax(v, k); f[5] = median(v, k);
    f[6] = f[7] = -1;
    for (int i = 0; i <= n-4*AG_FS; i += AG_FS) { vf_spectrum(y+i, &f[8], &f[9]); f[6] = MAXD(f[6], f[8]); f[7] = MAXD(f[7], f[9]); }
    for (int j = 0; j < m; j++) et[j] = at[j]/(double)AG_FS;
    if (m < 4) return m;
    int run = 0, lng = 0; double ab = 0, abr = 0, hr = NAN;
    for (int j = 0; j < m; j++) {
        c[j] = corr(B[j], b->t); w[j] = width(B[j])/(b->w+1e-9); a[j] = ptp(B[j], AG_QLEN)/(b->a+1e-9);
        run = c[j] < .7 ? run+1 : 0; ab += c[j] < .7; if (run > lng) lng = run;
        if (j >= 4) { double h = 60.*4/(at[j]-at[j-4])*AG_FS; hr = j == 4 ? h : MAXD(hr, h); if (run >= 5) abr = MAXD(abr, h); }
    }
    f[10] = mean(c, m); f[11] = roll(c, m, 5, 0); f[12] = mean(c+m-4, 4); f[13] = ab/m; f[14] = lng;
    f[15] = abr;                               /* rate inside runs of 5 abnormal beats: the definition of VT */
    f[16] = roll(w, m, 5, 1); f[17] = median(w, m); f[18] = roll(a, m, 5, 1); f[19] = vmin(a, m); f[20] = hr;
    for (int j = 0; j < m-1; j++) v[j] = 60/((at[j+1]-at[j])/(double)AG_FS);
    f[21] = median(v, m-1)*b->rr/60; return m;
}
static double match(const double *a, int na, const double *b, int nb, double tol) {
    if (na < 3 || nb < 3) return NAN;
    int s = 0;
    for (int i = 0; i < na; i++) { double d = INFINITY; for (int j = 0; j < nb; j++) d = MIND(d, fabs(a[i]-b[j])); s += d < tol; }
    return 2.*s/(na+nb);
}

/* ---------- pulse wave against its own baseline ---------- */
static void learn_pulse(const double *x, int n, ag_pulse_base *p) {
    p->ok = 0; if (!x) return;
    beatlist *b = malloc(sizeof *b); double v[AG_MAXPK]; if (!b) return;
    if (find_beats(x, n, 0, b) >= 20) {
        for (int i = 0; i < b->n-1; i++) v[i] = b->t[i+1]-b->t[i];
        p->ibi = median(v, b->n-1); p->amp = median(b->amp, b->n); p->level = median(x, n); p->ok = 1;
    }
    free(b);
}
static void win_pulse(const double *x, const ag_pulse_base *p, const double *et, int ne, double *f) {
    for (int i = 0; i < NP; i++) f[i] = NAN;
    static _Thread_local beatlist b; double ib[AG_MAXPK], A[AG_MAXPK], dl[AG_MAXPK];
    if (!x || !p->ok || find_beats(x, AG_WIN, 0, &b) < 4) return;
    int m = b.n, k = 0; for (int i = 0; i < m-1; i++) ib[i] = b.t[i+1]-b.t[i];
    for (int i = 0; i < m; i++) A[i] = b.amp[i]/(p->amp+1e-9);
    if (ne > 3) {
        for (int i = 0; i < m; i++) {
            double d = INFINITY; for (int j = 0; j < ne; j++) { double u = b.t[i]-et[j]; if (u > 0 && u < .8 && u < d) d = u; }
            if (d < INFINITY) dl[k++] = d;
        }
        if (k > 3) f[6] = sqrt(var(dl, k));
    }
    f[0] = median(ib, m-1)/p->ibi; f[1] = vmax(ib, m-1)/p->ibi; f[2] = roll(A, m, 3, 0); f[3] = median(A, m);
    f[4] = mean(x, AG_WIN)/(fabs(p->level)+1e-9); f[5] = pct(x, AG_WIN, 95); f[7] = m/(double)MAXD(ne, 1); f[8] = mean(ib+m-4, 3)/p->ibi;
}

/* ---------- public ---------- */
static double *clean(const double *x, int n) {
    if (!x) return NULL;
    double *y = malloc(sizeof *y * n); if (y) for (int i = 0; i < n; i++) y[i] = isfinite(x[i]) ? x[i] : 0;
    return y;
}
int ag_learn_baseline(double *const x[AG_NCHAN], ag_baseline *b) {
    for (int c = 0; c < AG_NCHAN; c++) {
        double *y = clean(x[c], AG_BASE); if (x[c] && !y) return -1;
        if (c < AG_ECG1) learn_pulse(y, AG_BASE, &b->pulse[c]); else learn_ecg(y, AG_BASE, &b->ecg[c-AG_ECG1]);
        free(y);
    }
    return 0;
}
int ag_features(double *const in[AG_NCHAN], const ag_baseline *b, double out[AG_NFEAT]) {
    double *x[AG_NCHAN] = {0}, e[2][NCH], E[2][NE], et[2][AG_MAXPK], *f = out; int ne[2], rc = -1;
    for (int c = 0; c < AG_NCHAN; c++) if (in[c] && !(x[c] = clean(in[c], AG_WIN))) goto done;
    chan_feats(x[AG_ABP], 0, f); chan_feats(x[AG_PLETH], 0, f+NCH);
    chan_feats(x[AG_ECG1], 1, e[0]); chan_feats(x[AG_ECG2], 1, e[1]);
    int s = (isnan(e[1][2]) ? -1 : e[1][2]) > (isnan(e[0][2]) ? -1 : e[0][2]);     /* steadier lead first */
    memcpy(f+2*NCH, e[s], sizeof e[0]); memcpy(f+3*NCH, e[!s], sizeof e[0]); f += 4*NCH;
    int r = (b->ecg[1].ok ? b->ecg[1].q : -1) > (b->ecg[0].ok ? b->ecg[0].q : -1); /* cleaner baseline first */
    for (int i = 0; i < 2; i++) { int l = i ^ r; ne[i] = win_ecg(x[AG_ECG1+l], &b->ecg[l], E[i], et[i]); }
    for (int i = 0; i < NE; i++) { f[i] = E[0][i]; f[NE+i] = E[1][i]; f[2*NE+i] = fmin(E[0][i], E[1][i]); f[3*NE+i] = fmax(E[0][i], E[1][i]); }
    f += 4*NE; *f++ = match(et[0], ne[0], et[1], ne[1], .15);
    win_pulse(x[AG_ABP], &b->pulse[0], et[0], ne[0], f); win_pulse(x[AG_PLETH], &b->pulse[1], et[0], ne[0], f+NP);
    for (int i = 0; i < AG_NFEAT; i++) if (!isfinite(out[i])) out[i] = NAN;
    rc = 0;
done:
    for (int c = 0; c < AG_NCHAN; c++) free(x[c]);
    return rc;
}
