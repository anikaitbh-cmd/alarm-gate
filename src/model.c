#include "model.h"
#include <math.h>
#include <string.h>
typedef struct { float value; short feat; unsigned char nan_left, leaf; unsigned short left, right; double thr; } node;
typedef struct { int tree0, ntree; double base; } booster;      /* ntree 0 = too little data: always "real" */
#include "model_trees.h"
static double run(const booster *b, const double *f) {
    if (!b->ntree) return 1;
    double s = b->base;
    for (int t = b->tree0; t < b->tree0+b->ntree; t++) {
        const node *n0 = NODES + ROOT[t], *n = n0;
        while (!n->leaf) { double v = f[n->feat]; n = n0 + ((!isfinite(v) ? n->nan_left : v <= n->thr) ? n->left : n->right); }
        s += n->value;
    }
    return 1/(1+exp(-s));
}
int model_fold(const char *r) {
    int lo = 0, hi = NREC-1;
    while (lo <= hi) { int m = (lo+hi)/2, c = strcmp(r, RECS[m].name); if (!c) return RECS[m].fold; if (c < 0) hi = m-1; else lo = m+1; }
    return 0;
}
double model_score(const double *f, int type, int fold, float *limit) {
    *limit = LIMIT[fold]; return (run(&SHARED[fold], f) + run(&PERTYPE[fold][type], f)) / 2;
}
