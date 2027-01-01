/* Gemeinsame Typen der GBA-Laufzeit */
#ifndef GBA_H
#define GBA_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define SCREEN_W 240
#define SCREEN_H 160
#define CLOCK 16777216
#define FRAME_CYCLES 280896
#define RATE 32768
#define MAX_HD 8

typedef struct {
    u32 r[16];                  /* r[15] bleibt ungenutzt, dafuer pc */
    u32 pc;
    i32 left;                   /* Takte bis zum naechsten Ereignis */
    u32 nf, zf, cf, vf;         /* N = nf >> 31, Z = !zf, C und V als 0/1 */
    u32 t, i, f, mode, spsr;
    u32 bank[6][3];             /* r13, r14, spsr je Betriebsart: usr fiq irq svc abt und */
    u32 high[2][5];             /* r8 bis r12: normal, fiq */
    i32 fs, fj, lit;            /* Takte je Befehl, zusaetzlich je Sprung und je Konstante im laufenden Codebereich */
    u32 rom;                    /* laufender Code liegt im Modul */
    u32 jumped, fall;
} Cpu;

typedef struct { u32 count, reload, ctl; u64 t0; } Timer;
typedef struct { u32 src, dst, n, ctl; } Dma;
typedef struct { u8 q[32]; u32 at, n, half; i32 now; } Fifo;
typedef struct { u32 on, phase, len, vol, env_t, freq, sweep_t, sweep_f, sweep_on, lfsr, wave_pos, neg; u64 t; } Psg;
enum { SAVE_NONE, SAVE_SRAM, SAVE_FLASH64, SAVE_FLASH128, SAVE_EEPROM };
enum { EV_LINE, EV_T0, EV_T1, EV_T2, EV_T3, EV_SIO, EV_N };

/* Der ganze Zustand in einem Stueck: Speicherstand = diese Struktur */
typedef struct {
    Cpu cpu;
    u64 deadline;               /* Zeitpunkt, zu dem cpu.left 0 erreicht */
    u64 ev[EV_N];
    u32 frame, frame_done, irq_line, halt, crashed, bios_word, hblank, wait;
    u16 io[0x200];
    Timer tm[4];
    Dma dma[4];
    i32 ref[2][2];              /* laufende Bezugspunkte der gedrehten Hintergruende */
    Fifo fifo[2];
    Psg psg[4];
    u64 snd_t;
    u32 snd_seq;
    u8 wave_ram[2][16];
    u16 keys;                   /* gedrueckt = 1 */
    u32 save_type, flash_state, flash_bank, flash_id, save_dirty;
    u32 ee_bits, ee_n, ee_addr, ee_mode, ee_pos;
    u64 ee_in, ee_out;
    u32 rtc_on, rtc_cs, rtc_sck, rtc_n, rtc_cmd, rtc_pos, rtc_len, rtc_out, rtc_ctl;
    u8 rtc_buf[8];
    u16 gpio[3];
    i64 clock_base;             /* Uhrzeit beim Start, danach laeuft sie mit den Bildern */
    u8 save[0x20000];
    u8 pal[0x400], oam[0x400], vram[0x18000];
    u8 iwram[0x8000];
    u8 ewram[0x40000];
} Machine;
extern Machine m;
extern u8 *rom;                 /* immer 32 MB, dahinter das Muster des leeren Busses */
extern u32 rom_size;
#define NOW() (m.deadline - (i64)m.cpu.left)

/* bus.c: Zugriffe des Programms, mit Takten */
u32 ld32(Cpu *c, u32 a); u32 ld16(Cpu *c, u32 a); u32 ld8(Cpu *c, u32 a); u32 lds16(Cpu *c, u32 a); u32 lds8(Cpu *c, u32 a);
void st32(Cpu *c, u32 a, u32 v); void st16(Cpu *c, u32 a, u32 v); void st8(Cpu *c, u32 a, u32 v);
/* ohne Takte, ausgerichtet */
u32 rd32(u32 a); u32 rd16(u32 a); u32 rd8(u32 a);
void wr32(u32 a, u32 v); void wr16(u32 a, u32 v); void wr8(u32 a, u32 v);
void costs_update(void);
void code_region(Cpu *c);
i32 access_cost(u32 a, int wide, int seq);
void bus_init(void);
extern u32 pal_dirty, oam_dirty;   /* seit der letzten Bildzeile beschrieben: Palette je 16 Farben, Figuren */
extern u32 time_read;               /* gelesen wurde etwas, das sich auch zwischen zwei Ereignissen aendert */
extern u8 code_iw[0x4000], code_ew[0x20000];    /* Halbwort gehoert zu uebersetztem oder mitgeschriebenem Code */
int rom_load(const char *path);
u8 *ram_at(u32 a, u32 n);                /* EWRAM und IWRAM am Bus vorbei, 0: liegt woanders */

/* io.c */
u32 io_read(u32 a);
void io_write(u32 a, u32 v);
void events(void);
void force(void);
void raise_irq(int bit);
void io_reset(void);
void keys_update(void);
void dma_fifo(int which);
/* ppu.c */
extern int hd;
extern u16 screen[SCREEN_H * MAX_HD * SCREEN_W * MAX_HD];
extern int screen_hd;           /* Vergroesserung, mit der das letzte Bild entstand */
void ppu_line(int y);
void ppu_frame(void);
/* apu.c */
void apu_run(u64 to);
void apu_write(u32 a, u32 v);
u32 apu_read(u32 a);
void apu_reset(void);
void fifo_push(int f, u32 v);
void fifo_timer(int timer);
int audio_take(i16 *out, int max);
extern int audio_on, channel_mask;
void audio_undo(u32 *mark);      /* merkt sich die Stelle im Ton oder kehrt dorthin zurueck */
/* bios.c */
void swi(Cpu *c, u32 n);
void bios_step(Cpu *c);
void machine_reset(void);
/* save.c */
void save_detect(void);
u32 save_read(u32 a);
void save_write(u32 a, u32 v);
u32 eeprom_read(void);
void eeprom_write(u32 v);
void eeprom_length(u32 n);
void gpio_write(u32 a, u32 v);
void save_open(const char *path);
void save_flush(void);
void save_mine(int on);         /* 0: Vorfuehrung oder fremdes Spiel, nichts auf die Platte; 1: eigenen Spielstand wieder einlegen */
void save_keep_old(void);       /* Spielstand vor dem Laden eines Speicherplatzes beiseitelegen */
void clock_now(void);
u64 rom_id(void);
extern int fixed_clock;
/* state.c */
int state_save(const char *path);
int state_load(const char *path);
int state_pack(u8 **out, size_t *n);
int state_unpack(const u8 *d, size_t n);
int state_fits(const u8 *d, size_t n);
/* script.c */
int script_load(const char *path);
void script_step(u32 frame);
int script_record(const char *path);
int recording(void);
int key_number(const char *name);       /* Bit im Tastenregister, -1: unbekannt */
void script_note(u32 frame);
void script_end(u32 frame);
extern u32 script_last, script_to;       /* "BILD end": hier beginnt die Vorfuehrung von vorn */
/* main.c */
typedef struct { const char *name; const u8 *data, *end; } Embedded;
extern const Embedded embedded[];
extern const char *const embedded_args[];
extern const unsigned long long runtime_id, build_id;
FILE *res_open(const char *path, const char *mode);
void game_frame(u16 keys);               /* ein Bild mit diesen Tasten, samt Profil und Mods */
const char *data_dir(void);
extern const char *rom_path;
void rom_title(char *out, int max);
u8 *res_read(const char *path, size_t *n);
#define FNV 0xCBF29CE484222325ull
static inline u64 fnv(const void *p, size_t n, u64 h) { for (const u8 *b = p; n--; b++) h = (h ^ *b) * 0x100000001B3ull; return h; }
#endif
