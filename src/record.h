/* Flat replay file made by tools/wfdb2bin.py. The expert true/false label is NOT in here:
 * nothing that runs on the target can see it. */
#ifndef AG_RECORD_H
#define AG_RECORD_H
#include <stdint.h>
typedef struct { char name[8]; double gain, zero; } ag_sig;                 /* physical = (raw-zero)/gain; raw -32768 = invalid */
typedef struct { char magic[4]; int32_t type, nsig, nsamp; char name[16]; ag_sig sig[4]; } ag_rec;  /* then int16 interleaved */
#define AG_MAGIC "AGR1"
#endif
