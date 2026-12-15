/* featdump rec.agr... -> stdout: for each record, name then per check second 159 doubles (binary) */
#include "../src/feats.h"
#include "../src/record.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
int main(int c, char **v) {
    double tb = 0, tf = 0; int nf = 0;
    for (int a = 1; a < c; a++) {
        ag_rec h; FILE *f = fopen(v[a], "rb"); if (!f || fread(&h, sizeof h, 1, f) != 1) return 1;
        int16_t *d = malloc(2L*h.nsig*h.nsamp); if (fread(d, 2L*h.nsig, h.nsamp, f) != (size_t)h.nsamp) return 1;
        fclose(f); double *x[AG_NCHAN] = {0}, *w[AG_NCHAN]; int e = AG_ECG1;
        for (int i = 0; i < h.nsig; i++) {
            char *n = h.sig[i].name; int s = !strcmp(n, "ABP") ? AG_ABP : !strcmp(n, "PLETH") ? AG_PLETH : !strcmp(n, "RESP") ? -1 : e < AG_NCHAN ? e++ : -1;
            if (s < 0) continue;
            x[s] = malloc(sizeof(double)*h.nsamp);
            for (int k = 0; k < h.nsamp; k++) { int q = d[k*h.nsig+i]; x[s][k] = q == -32768 ? NAN : (q-h.sig[i].zero)/h.sig[i].gain; }
        }
        ag_baseline b; for (int s = 0; s < AG_NCHAN; s++) w[s] = x[s] ? x[s]+100*AG_FS : NULL;
        clock_t t0 = clock(); ag_learn_baseline(w, &b); tb += clock()-t0;
        int T = h.nsamp > 301*AG_FS ? 6 : 1; fwrite(h.name, 16, 1, stdout); fwrite(&T, 4, 1, stdout);
        for (int t = 0; t < T; t++) {
            int end = (int)((300+t+.5)*AG_FS); if (end > h.nsamp) end = h.nsamp;
            for (int s = 0; s < AG_NCHAN; s++) w[s] = x[s] ? x[s]+end-AG_WIN : NULL;
            double o[AG_NFEAT]; t0 = clock(); ag_features(w, &b, o); tf += clock()-t0; nf++; fwrite(o, sizeof o, 1, stdout);
        }
        for (int s = 0; s < AG_NCHAN; s++) free(x[s]);
        free(d);
    }
    fprintf(stderr, "baseline %.1f ms, check %.2f ms average\n", 1e3*tb/CLOCKS_PER_SEC/(c-1), 1e3*tf/CLOCKS_PER_SEC/nf); return 0;
}
