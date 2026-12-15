/* stdin: {char name[16]; int32 type,pad; double f[159]} rows. stdout: name fold score limit */
#include <stdio.h>
#include <stdint.h>
#include "../src/model.h"
int main(void) {
    struct { char n[16]; int32_t type, pad; double f[159]; } r;
    while (fread(&r, sizeof r, 1, stdin) == 1) {
        double f[164] = {0}; for (int i = 0; i < 159; i++) f[i] = r.f[i];
        f[159+r.type] = 1; float l; int k = model_fold(r.n); double s = model_score(f, r.type, k, &l); printf("%s %d %.9f %.9f\n", r.n, k, s, l);
    }
}
