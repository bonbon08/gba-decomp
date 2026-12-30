/* Linkkabel. Alle GBAs rechnen in Abschnitten gleicher Laenge und tauschen am Ende jedes Abschnitts ihre Leitungen aus.
 * Ein Abschnitt ist hoechstens so lang wie eine Uebertragung, deshalb trifft diese auf allen Seiten zum richtigen Zeitpunkt ein.
 * Bei traeger Verbindung werden die Abschnitte laenger; dann dauern die Uebertragungen laenger, aber nichts geht verloren. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "cpu.h"
#include "link.h"
#include "platform.h"
#define IO(a) m.io[(a) >> 1]
#define PATIENCE 10000                  /* ms ohne Nachricht, dann gilt das Kabel als gezogen */
enum { F_START = 1, F_BYE = 2 };
typedef struct { u32 seq; u16 cnt, rcnt, send; u8 id, flags; u32 data, at, quantum; } Msg;      /* 24 Byte, Bytefolge wie im GBA */
typedef struct { char magic[4]; u8 kind, id, players, wanted; char title[40]; } Hello;
enum { H_JOIN, H_WELCOME, H_FULL, H_SEARCH, H_HERE };
_Static_assert(sizeof(Msg) == 24 && sizeof(Hello) == 48, "Aufbau der Nachrichten");

int link_state, link_port = 46467, link_id, link_players, link_wanted = 2;
int (*link_idle)(void);
static int listener = -1, beacon = -1, seeker = -1, line[LINK_MAX] = {-1, -1, -1, -1};      /* Gastgeber: je Gast; Gast: line[0] */
static u8 part[LINK_MAX][sizeof(Msg)];
static int part_n[LINK_MAX];
static Msg box[LINK_MAX][4];            /* je GBA die letzten Abschnitte */
static u8 have[LINK_MAX][4];
static u32 seq, quantum;
static u64 begun, barrier, started, done;       /* Zeiten dieses GBA */
static int starting_, kind;             /* 1: Mehrspieler, 2: 8 oder 32 Bit */
static u16 result[4];
static u32 result32;
static float wait_ms;                   /* gemittelte Wartezeit je Abschnitt */
static u64 joined_at;
static char note[160];
static int noted;

static u64 ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ull + t.tv_nsec / 1000000; }
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void say(const char *s) { snprintf(note, sizeof note, "%s", s); noted = 1; }
const char *link_message(void) { if (!noted) return 0; noted = 0; return note; }
static void shut(int *s) { if (*s >= 0) close(*s); *s = -1; }
static void smooth_line(int s) {
    int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
}
static int put(int s, const void *d, size_t n) {
    const u8 *p = d;
    for (u64 t = ms(); n; ) {
        ssize_t k = send(s, p, n, MSG_NOSIGNAL);
        if (k > 0) { p += k; n -= k; continue; }
        if (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) return 0;
        if (ms() - t > PATIENCE) return 0;
        struct pollfd f = {s, POLLOUT, 0};
        poll(&f, 1, 20);
    }
    return 1;
}
static Hello hello(int what) {
    Hello h = {{'G', 'B', 'L', '1'}, what, 0, 1, link_wanted, ""};
    for (int i = 1; i < LINK_MAX; i++) h.players += line[i] >= 0;
    rom_title(h.title, sizeof h.title);
    return h;
}
static int hello_ok(const Hello *h) { return !memcmp(h->magic, "GBL1", 4); }

/* --- Verbindung --------------------------------------------------------- */
static void unplug(void) {              /* GBA-Seite: wie ein gezogener Stecker */
    if (link_state == LINK_ON) {
        int busy = done != ~0ull || starting_;
        done = ~0ull; starting_ = 0;
        m.ev[EV_SIO] = ~0ull;
        if (busy) { IO(0x120) = IO(0x122) = IO(0x124) = IO(0x126) = 0xFFFF; m.ev[EV_SIO] = NOW() + 64; }
        force();
    }
    for (int i = 0; i < LINK_MAX; i++) shut(&line[i]);
    shut(&listener); shut(&beacon);
    link_state = LINK_OFF; link_players = link_id = 0;
}
void link_leave(void) {
    if (link_state == LINK_ON) {
        Msg b = {.seq = seq, .id = link_id, .flags = F_BYE};
        for (int i = 0; i < LINK_MAX; i++) if (line[i] >= 0) put(line[i], &b, sizeof b);
    }
    unplug();
}
static void lost(const char *why) { unplug(); say(why); }
static void begin(int id, int players) {
    link_id = id; link_players = players; link_state = LINK_ON;
    memset(have, 0, sizeof have); memset(part_n, 0, sizeof part_n);
    seq = 0; quantum = 65536; wait_ms = 0; done = ~0ull; starting_ = 0;
    shut(&listener); shut(&beacon);
    IO(0x128) &= ~0x80;
    link_rebase();
    char s[100];
    snprintf(s, sizeof s, "Linkkabel verbunden: du bist GBA %d von %d", id + 1, players);
    say(s);
}
void link_rebase(void) {                /* nach dem Verbinden und nach einem Neustart des Spiels */
    if (link_state != LINK_ON) return;
    starting_ = 0; done = ~0ull;
    begun = NOW();
    m.ev[EV_SIO] = barrier = begun + quantum;
    force();
}
int link_host(int players) {
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(link_port), .sin_addr.s_addr = INADDR_ANY};
    int on = 1;
    link_leave();
    link_wanted = players < 2 ? 2 : players > LINK_MAX ? LINK_MAX : players;
    if ((listener = socket(AF_INET, SOCK_STREAM, 0)) < 0) { say("Kein Netzwerk"); return 0; }
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    if (bind(listener, (void *)&a, sizeof a) || listen(listener, 4)) {
        snprintf(note, sizeof note, "Anschluss %d ist belegt: %s", link_port, strerror(errno)); noted = 1;
        shut(&listener);
        return 0;
    }
    fcntl(listener, F_SETFL, fcntl(listener, F_GETFL, 0) | O_NONBLOCK);
    if ((beacon = socket(AF_INET, SOCK_DGRAM, 0)) >= 0) {        /* Antwort auf Suchanfragen; ohne geht es auch */
        setsockopt(beacon, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
        if (bind(beacon, (void *)&a, sizeof a)) shut(&beacon); else fcntl(beacon, F_SETFL, fcntl(beacon, F_GETFL, 0) | O_NONBLOCK);
    }
    link_state = LINK_WAITING;
    return 1;
}
int link_join(const char *address) {
    char host[64], port[8];
    link_leave();
    snprintf(host, sizeof host, "%s", address);
    char *colon = strrchr(host, ':');
    snprintf(port, sizeof port, "%d", link_port);
    if (colon) { *colon = 0; snprintf(port, sizeof port, "%.7s", colon + 1); }
    struct addrinfo want = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *a = 0;
    if (!*host || getaddrinfo(host, port, &want, &a) || !a) { say("Adresse nicht gefunden"); return 0; }
    line[0] = socket(AF_INET, SOCK_STREAM, 0);
    if (line[0] >= 0) smooth_line(line[0]);
    int bad = line[0] < 0 || (connect(line[0], a->ai_addr, a->ai_addrlen) && errno != EINPROGRESS);
    freeaddrinfo(a);
    if (bad) { shut(&line[0]); say("Dort wartet niemand"); return 0; }
    link_state = LINK_JOINING; joined_at = ms(); part_n[0] = -1;
    return 1;
}
static void host_poll(void) {
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    Hello q;
    if (beacon >= 0 && recvfrom(beacon, &q, sizeof q, 0, (void *)&from, &fl) == sizeof q && hello_ok(&q) && q.kind == H_SEARCH) {
        Hello h = hello(H_HERE);
        sendto(beacon, &h, sizeof h, 0, (void *)&from, fl);
    }
    int s = accept(listener, 0, 0), players = 1;
    if (s >= 0) {
        smooth_line(s);
        int i = 1;
        while (i < link_wanted && line[i] >= 0) i++;
        if (i < link_wanted) { line[i] = s; part_n[i] = 0; } else close(s);
    }
    static u8 in[LINK_MAX][sizeof(Hello)];
    for (int i = 1; i < link_wanted; i++) if (line[i] >= 0) {
        ssize_t k = part_n[i] < (int)sizeof(Hello) ? recv(line[i], in[i] + part_n[i], sizeof(Hello) - part_n[i], 0) : recv(line[i], &q, 1, MSG_PEEK);
        if (!k || (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) { shut(&line[i]); continue; }
        if (k > 0 && part_n[i] < (int)sizeof(Hello) && (part_n[i] += k) == sizeof(Hello)) {
            Hello h;
            memcpy(&h, in[i], sizeof h);
            if (!hello_ok(&h) || h.kind != H_JOIN) { shut(&line[i]); continue; }
        }
        players += line[i] >= 0 && part_n[i] == sizeof(Hello);
    }
    if (players < link_wanted) return;
    for (int i = 1; i < link_wanted; i++) {
        Hello h = hello(H_WELCOME);
        h.id = i; h.players = link_wanted;
        if (!put(line[i], &h, sizeof h)) { shut(&line[i]); return; }
    }
    begin(0, link_wanted);
}
static void join_poll(void) {
    static u8 in[sizeof(Hello)];
    if (part_n[0] < 0) {
        struct pollfd f = {line[0], POLLOUT, 0};
        int err = 0;
        socklen_t n = sizeof err;
        if (poll(&f, 1, 0) > 0) {
            getsockopt(line[0], SOL_SOCKET, SO_ERROR, &err, &n);
            Hello h = hello(H_JOIN);
            if (err || !put(line[0], &h, sizeof h)) { lost("Dort wartet niemand"); return; }
            part_n[0] = 0;
        } else if (ms() - joined_at > 5000) lost("Keine Antwort");
        return;
    }
    ssize_t k = recv(line[0], in + part_n[0], sizeof in - part_n[0], 0);
    if (!k || (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) { lost("Dort ist kein Platz mehr frei"); return; }
    if (k > 0 && (part_n[0] += k) == sizeof in) {
        Hello h;
        memcpy(&h, in, sizeof h);
        if (hello_ok(&h) && h.kind == H_WELCOME && h.players >= 2 && h.players <= LINK_MAX && h.id > 0 && h.id < h.players) begin(h.id, h.players);
        else lost("Die Gegenseite spricht eine andere Sprache");
    }
}
void link_poll(void) {
    if (link_state == LINK_WAITING) host_poll();
    else if (link_state == LINK_JOINING) join_poll();
}
int link_search(LinkGame *out, int max) {
    static LinkGame seen[8];
    static u64 heard[8], asked;
    int on = 1, n = 0;
    if (seeker < 0) {
        if ((seeker = socket(AF_INET, SOCK_DGRAM, 0)) < 0) return 0;
        setsockopt(seeker, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
        fcntl(seeker, F_SETFL, fcntl(seeker, F_GETFL, 0) | O_NONBLOCK);
        memset(heard, 0, sizeof heard); asked = 0;
    }
    if (ms() - asked > 700) {
        Hello q = {{'G', 'B', 'L', '1'}, H_SEARCH, 0, 0, 0, ""};
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(link_port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        asked = ms();
        sendto(seeker, &q, sizeof q, 0, (void *)&a, sizeof a);
        a.sin_addr.s_addr = INADDR_BROADCAST;
        sendto(seeker, &q, sizeof q, 0, (void *)&a, sizeof a);
    }
    Hello h;
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    while (recvfrom(seeker, &h, sizeof h, 0, (void *)&from, &fl) == sizeof h) {
        if (!hello_ok(&h) || h.kind != H_HERE) continue;
        char ip[64];
        snprintf(ip, sizeof ip, "%s", inet_ntoa(from.sin_addr));
        int i = 0, old = 0;
        while (i < 8 && !(heard[i] && !strcmp(seen[i].address, ip))) i++;
        if (i == 8) { for (int k = 1; k < 8; k++) if (heard[k] < heard[old]) old = k; i = old; }
        heard[i] = ms();
        snprintf(seen[i].address, sizeof seen[i].address, "%s", ip);
        h.title[sizeof h.title - 1] = 0;
        snprintf(seen[i].title, sizeof seen[i].title, "%s", h.title);
        seen[i].players = h.players; seen[i].wanted = h.wanted;
    }
    for (int i = 0; i < 8 && n < max; i++) if (heard[i] && ms() - heard[i] < 2500) {
        int twice = 0;
        for (int k = 0; k < n; k++) twice |= !strcmp(out[k].title, seen[i].title) && (!strcmp(out[k].address, "127.0.0.1") || !strcmp(seen[i].address, "127.0.0.1"));
        if (!twice) out[n++] = seen[i];
    }
    return n;
}
void link_search_end(void) { shut(&seeker); }

/* --- Austausch am Ende eines Abschnitts ---------------------------------- */
static int take(int from) {             /* liest, was da ist; 0: Leitung tot */
    for (;;) {
        ssize_t k = recv(line[from], part[from] + part_n[from], sizeof(Msg) - part_n[from], 0);
        if (!k || (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) return 0;
        if (k < 0) return 1;
        if ((part_n[from] += k) < (int)sizeof(Msg)) continue;
        part_n[from] = 0;
        Msg g;
        memcpy(&g, part[from], sizeof g);
        if (g.id >= link_players || g.id == link_id || (!link_id && g.id != from)) return 0;
        if (!link_id) for (int i = 1; i < link_players; i++) if (i != from && !put(line[i], &g, sizeof g)) return 0;
        if (g.flags & F_BYE) return 0;
        if (g.seq - seq > 3) return 0;
        box[g.id][g.seq & 3] = g; have[g.id][g.seq & 3] = 1;
    }
}
static int all_here(void) { for (int i = 0; i < link_players; i++) if (i != link_id && !have[i][seq & 3]) return 0; return 1; }
static int multi(const Msg *g) { return !(g->rcnt & 0x8000) && (g->cnt & 0x3000) == 0x2000; }
static int normal(const Msg *g) { return !(g->rcnt & 0x8000) && !(g->cnt & 0x2000); }
static u32 duration(u32 cnt, int players) {
    static const u32 t[4][3] = {{63427, 94884, 125829}, {16241, 24104, 31457}, {10998, 16241, 20972}, {5755, 8376, 10486}};
    return t[cnt & 3][players - 2];
}
static u32 plan(const Msg *all) {       /* Laenge des naechsten Abschnitts, bestimmt der erste GBA */
    int in_multi = 0, in_normal = 0;
    for (int i = 0; i < link_players; i++) { in_multi += multi(&all[i]); in_normal += normal(&all[i]) && all[i].cnt & 0x80; }
    u32 q = in_multi > 1 && multi(&all[0]) ? duration(all[0].cnt, link_players) : in_normal ? 2048 : 65536;
    u32 slow = wait_ms * FRAME_CYCLES / 8;                       /* hoechstens 8 ms je Bild warten */
    if (q < slow) q = slow;
    return q > 65536 ? 65536 : q;
}
static int exchange(void) {
    Msg me = {seq, IO(0x128), IO(0x134), IO(0x12A), link_id, starting_ ? F_START : 0, IO(0x120) | (u32)IO(0x122) << 16, (u32)(started - begun), quantum};
    static Msg last[LINK_MAX];
    if (!link_id && seq) me.quantum = plan(last);
    double t0 = now_ms();
    for (int i = 0; i < LINK_MAX; i++) if (line[i] >= 0 && !put(line[i], &me, sizeof me)) return 0;
    for (;;) {
        for (int i = 0; i < LINK_MAX; i++) if (line[i] >= 0 && !take(i)) return 0;
        if (all_here()) break;
        double w = now_ms() - t0;
        if (w > PATIENCE || (w > 100 && link_idle && link_idle())) return 0;
        struct pollfd f[LINK_MAX];
        int n = 0;
        for (int i = 0; i < LINK_MAX; i++) if (line[i] >= 0) f[n++] = (struct pollfd){line[i], POLLIN, 0};
        poll(f, n, 20);
    }
    double w = now_ms() - t0;
    if (w < 50) wait_ms += (w - wait_ms) * 0.05f;                /* Gedenkpausen der anderen zaehlen nicht */
    for (int i = 0; i < link_players; i++) { last[i] = i == link_id ? me : box[i][seq & 3]; have[i][seq & 3] = 0; }
    /* --- beginnt eine Uebertragung? --- */
    const Msg *a = last;
    if (done == ~0ull) {
        if (a[0].flags & F_START && multi(&a[0])) {
            for (int i = 0; i < 4; i++) result[i] = i < link_players && multi(&a[i]) ? a[i].send : 0xFFFF;
            if (multi(&me)) { kind = 1; done = begun + a[0].at + duration(a[0].cnt, link_players); IO(0x128) |= 0x80; IO(0x120) = IO(0x122) = IO(0x124) = IO(0x126) = 0xFFFF; }
        } else for (int c = 0; c < link_players; c++) if (a[c].flags & F_START && normal(&a[c]) && a[c].cnt & 1) {
            const Msg *p = &a[(link_id + link_players - 1) % link_players];                 /* jeder hoert seinen Vorgaenger */
            int wide = a[c].cnt >> 12 & 1;
            if (normal(&me) && me.cnt & 0x80 && (me.cnt >> 12 & 1) == wide) {
                result32 = !normal(p) || (p->cnt >> 12 & 1) != wide || !(p->cnt & 0x80) ? ~0u : wide ? p->data : p->send;
                kind = 2;
                done = begun + a[c].at + (wide ? 32 : 8) * (a[c].cnt & 2 ? 8 : 64);
            }
            break;
        }
    }
    if (done != ~0ull && done < barrier + 1024) done = barrier + 1024;      /* wer die Leitung abfragt, muss "beschaeftigt" sehen koennen */
    starting_ = 0;
    quantum = a[0].quantum < 1024 ? 1024 : a[0].quantum > 65536 ? 65536 : a[0].quantum;
    seq++;
    return 1;
}
static void finish(void) {
    done = ~0ull;
    if (kind == 1 && (IO(0x128) & 0x3000) == 0x2000) { for (int i = 0; i < 4; i++) IO(0x120 + 2 * i) = result[i]; IO(0x128) = (IO(0x128) & ~0xF8) | link_id << 4; }
    else if (kind == 2 && !(IO(0x128) & 0x2000)) {
        if (IO(0x128) >> 12 & 1) { IO(0x120) = result32; IO(0x122) = result32 >> 16; } else IO(0x12A) = result32 & 0xFF;
        IO(0x128) &= ~0x80;
    } else return;
    if (IO(0x128) & 0x4000) raise_irq(7);
}
void link_event(void) {
    u64 t = NOW();
    if (t >= done) finish();
    if (t >= barrier) {
        if (!exchange()) { lost("Das Linkkabel wurde gezogen"); return; }
        begun = barrier;
        barrier += quantum;
    }
    m.ev[EV_SIO] = done < barrier ? done : barrier;
}
/* SIOCNT, wie das Spiel es liest */
u32 link_status(u32 cnt) {
    if (IO(0x134) & 0x8000) return cnt;
    if ((cnt & 0x3000) == 0x2000) {
        int ready = seq > 0 && (cnt & 0x3000) == 0x2000;
        for (int i = 0; i < link_players && ready; i++) if (i != link_id) ready = multi(&box[i][(seq - 1) & 3]);
        return (cnt & ~0x4Cu) | (link_id != 0) << 2 | ready << 3;
    }
    if (!(cnt & 0x2000) && seq) {                                /* SI zeigt SO des Vorgaengers */
        const Msg *p = &box[(link_id + link_players - 1) % link_players][(seq - 1) & 3];
        return (cnt & ~4u) | (p->cnt >> 3 & 1 || !normal(p)) << 2;
    }
    return cnt;
}
void link_control(u32 v) {
    u32 old = IO(0x128);
    int busy = done != ~0ull || starting_;
    if ((v & 0x3000) == 0x2000) {
        IO(0x128) = (v & ~0xF8u) | (old & 0x70) | (busy ? 0x80 : 0);
        if (v & 0x80 && !busy && !link_id) { starting_ = 1; started = NOW(); IO(0x128) |= 0x80; }
        return;
    }
    IO(0x128) = v;
    if (v & 0x80 && v & 1 && !(v & 0x2000) && !busy) { starting_ = 1; started = NOW(); }
}

/* --- Getrennte Spielstaende ------------------------------------------------ */
int save_seat;                          /* 0: noch nicht vergeben, sonst 1 bis 4 */
const char *save_base(void) {
    static char s[40];
    static u64 id;
    if (!save_seat || id != rom_id()) {
        id = rom_id();
        for (save_seat = 1; save_seat <= LINK_MAX; save_seat++) {
            char p[1100];
            if (!data_dir()) { save_seat = 1; break; }
            snprintf(p, sizeof p, "%s/%016llx-%d.offen", data_dir(), (unsigned long long)id, save_seat);
            int f = open(p, O_CREAT | O_RDWR | O_CLOEXEC, 0644);     /* bleibt offen, solange das Programm laeuft */
            if (f < 0 || platform_lock(f)) break;
            close(f);
        }
        if (save_seat > LINK_MAX) save_seat = LINK_MAX;
        if (save_seat == 1) snprintf(s, sizeof s, "%016llx", (unsigned long long)id);
        else snprintf(s, sizeof s, "%016llx-%d", (unsigned long long)id, save_seat);
    }
    return s;
}
