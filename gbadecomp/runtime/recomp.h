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
void recomp_init(void);                 /* auch nach recomp_add */
int recomp_add(const Chunk *c, int nc, const Entry *e, int ne);
int recomp_one(Chunk k, u32 addr);      /* ein Stueck waehrend des Spiels dazu; bytes gehoert danach recomp.c */
extern int jit_on;                      /* jit.c: Unbekanntes sofort in Maschinenbefehle uebersetzen */
extern u32 jit_made;
int jit_try(Cpu *c);
int recomp_describe(const char *path);
void recomp_rom_changed(u32 a, u32 n);  /* Modulbereich geaendert (Mod): was davon abhaengt, rechnet ab jetzt der Interpreter */
extern const Embedded tools[];          /* Uebersetzer als Python-Quelltext und die C-Koepfe, fuer learn.c */
extern int trace_count, trace_most, verify_every;
void run_frame_verified(void);          /* --verify: dasselbe Bild auch mit dem Interpreter, muss gleich ausgehen */
int verify_result(void);
void recomp_flush(void);
void code_written(u32 a, u32 n);
void trace_start(void);
int trace_save(const char *path);
void run_frame(void);
void irq_enter(Cpu *c);
void stats_print(void);
#endif
