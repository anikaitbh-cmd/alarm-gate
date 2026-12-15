#ifndef AG_MODEL_H
#define AG_MODEL_H
int model_fold(const char *record);          /* the cross-validation fold that never trained on this record */
/* P(alarm is real), average of a shared and a per-alarm-type boosted-tree model. *limit: quiet only below this. */
double model_score(const double *f, int type, int fold, float *limit);
#endif
