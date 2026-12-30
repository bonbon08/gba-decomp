#ifndef RECOMP_H
#define RECOMP_H
#include "gba.h"
typedef struct { u32 start, end; void (*fn)(Cpu *, u32); const u8 *bytes; } Chunk;     /* bytes: 0 im Modul, sonst zu vergleichender Inhalt */
typedef struct { u32 addr, chunk, at; } Entry;     /* Bit 0 der Adresse: Thumb */
extern const Chunk chunks[];
extern const Entry entries[];
extern const int n_chunks, n_entries;
extern int use_translated;
extern u64 n_interp, n_native, t_interp, t_idle;
extern u32 *interp_count;
void recomp_init(void);
void recomp_flush(void);
void code_written(u32 a, u32 n);
void trace_start(void);
int trace_save(const char *path);
void run_frame(void);
void irq_enter(Cpu *c);
void stats_print(void);
#endif
