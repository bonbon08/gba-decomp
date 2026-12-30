#define _GNU_SOURCE
/* Netzwerkspiel im Gleichschritt, siehe net.h. Unverschluesselt: nur mit Leuten spielen, denen man vertraut. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#ifndef __SWITCH__
#include <ifaddrs.h>
#endif
#include <net/if.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "gba.h"
#include "net.h"
#include "platform.h"
#include "mods.h"
#include "profile.h"

#define PROTO 1
#define MAGIC 0x4E414247u                    /* "GBAN" */
#define RING 256
#define HASH_EVERY 100
#define QUIET 10000                          /* so lange darf ein Rechner schweigen (ms) */
#define SMALL 256                            /* mehr schickt ein Mitspieler nie am Stueck */
enum { T_HELLO = 1, T_WELCOME, T_REFUSE, T_LOBBY, T_PING, T_PONG, T_STATE, T_INPUT, T_FRAME, T_HASH, T_BYE };
typedef struct { u8 type, epoch; u16 zero; u32 len; } Head;
typedef struct { u32 magic, proto; u64 id; } Hello;
typedef struct { Hello h; u32 players, port; u64 game; } Offer;    /* game: Zufallszahl, damit ein Rechner mit mehreren Netzen einmal erscheint */
typedef struct { u32 frame; NetInput in; } MsgInput;
typedef struct { u32 frame; NetInput in[NET_MAX]; } MsgFrame;
typedef struct { u32 frame, zero; u64 hash; } MsgHash;
typedef struct { NetRules rules; u32 seat, delay, resync; int rule_state[PROFILE_COUNTERS]; } Start;

typedef struct {
    int fd, seat, ready, connecting;         /* seat 0: noch keiner */
    u8 *in, *out;
    size_t in_n, in_max, out_n, out_max, out_pos;
    u64 heard, pinged;
    int rtt;
    MsgHash check;
} Peer;
static Peer peer[NET_MAX - 1];               /* beim Mitspieler nur peer[0]: der Gastgeber */
static int listener = -1, beacon = -1, seeker = -1, lobby_n;
int net_state, net_seat, net_port = NET_PORT, net_resyncs;
static NetRules rules;
static u8 epoch;
static u32 frame, merged_to;                 /* naechstes zu rechnendes Bild; bis hierhin sind alle Eingaben da */
static int delay = 3;
static NetInput inputs[NET_MAX][RING], merged[RING][NET_MAX];
static u32 have[NET_MAX];                    /* Eingaben von Platz k liegen bis zu diesem Bild vor */
static u8 seated[NET_MAX];
static MsgHash own[8];
static NetInput mine;
static u64 lag_since, own_game;
static char message[160];

static u64 ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ull + t.tv_nsec / 1000000; }
static void say(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(message, sizeof message, f, a); va_end(a); }
const char *net_message(void) { static char out[160]; if (!*message) return 0; strcpy(out, message); *message = 0; return out; }
int net_players(void) { if (net_state == NET_WAITING) return lobby_n; int n = 0; if (net_state == NET_PLAYING) { for (int k = 0; k < NET_MAX; k++) n += seated[k]; return n; } for (int i = 0; i < NET_MAX - 1; i++) n += peer[i].ready; return n + 1; }
u32 net_frame(void) { return frame; }
int net_delay(void) { return delay; }
int net_behind(void) { return net_state == NET_PLAYING ? (int)(merged_to - frame) : 0; }
int net_lag(void) { return lag_since ? (int)(ms() - lag_since) : 0; }
/* Uebersetzter Code rechnet taktgleich wie der Interpreter: nur Laufzeit, Modul und Mods muessen gleich sein */
u64 net_id(void) {
    static u64 h;
    if (h) return h;
    u64 a[3] = {runtime_id, rom_id(), mods_hash};
    return h = fnv(a, sizeof a, FNV);
}

/* -- Verbindungen ------------------------------------------------------ */
static void plain(int fd) {
    int one = 1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
}
static void close_fd(int *fd) { if (*fd >= 0) close(*fd); *fd = -1; }
static void drop(Peer *p) { if (p->fd > 0) close(p->fd); free(p->in); free(p->out); memset(p, 0, sizeof *p); }
static int grow(u8 **b, size_t *max, size_t want) {
    if (want <= *max) return 1;
    size_t size = *max ? *max : 4096;
    while (size < want) size *= 2;
    u8 *n = realloc(*b, size);
    if (!n) return 0;
    *b = n; *max = size;
    return 1;
}
static void flush_out(Peer *p) {
    while (p->fd > 0 && !p->connecting && p->out_pos < p->out_n) {
        ssize_t n = send(p->fd, p->out + p->out_pos, p->out_n - p->out_pos, MSG_NOSIGNAL);
        if (n <= 0) return;                  /* Fehler zeigt sich beim Lesen */
        p->out_pos += n;
    }
    p->out_n = p->out_pos = 0;
}
static void post2(Peer *p, int type, const void *a, size_t an, const void *b, size_t bn) {
    Head h = {type, epoch, 0, an + bn};
    if (p->fd <= 0 || !grow(&p->out, &p->out_max, p->out_n + sizeof h + an + bn)) return;
    memcpy(p->out + p->out_n, &h, sizeof h); p->out_n += sizeof h;
    if (an) memcpy(p->out + p->out_n, a, an);
    if (bn) memcpy(p->out + p->out_n + an, b, bn);
    p->out_n += an + bn;
    flush_out(p);
}
static void post(Peer *p, int type, const void *a, size_t n) { post2(p, type, a, n, 0, 0); }
static void tell_lobby(void) { u8 n = net_players(); for (int i = 0; i < NET_MAX - 1; i++) if (peer[i].ready) post(&peer[i], T_LOBBY, &n, 1); }

int net_host(void) {
    net_leave();
    int fd = socket(AF_INET6, SOCK_STREAM, 0), one = 1, zero = 0;
    if (fd >= 0) {
        struct sockaddr_in6 a = {.sin6_family = AF_INET6, .sin6_port = htons(net_port), .sin6_addr = in6addr_any};
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof zero);
        if (bind(fd, (void *)&a, sizeof a)) close_fd(&fd);
    }
    if (fd < 0 && (fd = socket(AF_INET, SOCK_STREAM, 0)) >= 0) {
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(net_port)};
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (bind(fd, (void *)&a, sizeof a)) close_fd(&fd);
    }
    if (fd < 0 || listen(fd, 4)) { say("Anschluss %d ist belegt: %s", net_port, strerror(errno)); close_fd(&fd); return 0; }
    plain(listener = fd);
    if ((beacon = socket(AF_INET, SOCK_DGRAM, 0)) >= 0) {        /* Antwort auf Suchanfragen; ohne geht es auch */
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(net_port)};
        setsockopt(beacon, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        if (bind(beacon, (void *)&a, sizeof a)) close_fd(&beacon); else plain(beacon);
    }
    struct timespec now_t;
    clock_gettime(CLOCK_REALTIME, &now_t);
    own_game = fnv(&now_t, sizeof now_t, FNV + getpid());
    net_state = NET_HOSTING;
    net_seat = 0;
    return 1;
}
int net_join(const char *address) {
    char host[200], port[12];
    struct addrinfo want = {.ai_socktype = SOCK_STREAM}, *list, *a;
    net_leave();
    while (*address == ' ') address++;
    snprintf(host, sizeof host, "%s", address);
    host[strcspn(host, " \r\n")] = 0;
    snprintf(port, sizeof port, "%d", net_port);
    char *end = *host == '[' ? strchr(host, ']') : 0, *colon = end ? strchr(end, ':') : strchr(host, ':') == strrchr(host, ':') ? strchr(host, ':') : 0;
    if (colon) { snprintf(port, sizeof port, "%.11s", colon + 1); *colon = 0; }
    if (end) { *end = 0; memmove(host, host + 1, strlen(host)); }
    if (!*host || getaddrinfo(host, port, &want, &list)) { say("Adresse „%.60s“ nicht gefunden", host); return 0; }
    for (a = list; a && a->ai_family != AF_INET; a = a->ai_next) {}
    if (!a) a = list;
    int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
    if (fd >= 0) {
        plain(fd);
        if (connect(fd, a->ai_addr, a->ai_addrlen) && errno != EINPROGRESS) close_fd(&fd);
    }
    freeaddrinfo(list);
    if (fd < 0) { say("Keine Verbindung: %s", strerror(errno)); return 0; }
    peer[0] = (Peer){.fd = fd, .connecting = 1, .heard = ms()};
    net_state = NET_JOINING;
    return 1;
}
void net_leave(void) {
    for (int i = 0; i < NET_MAX - 1; i++) if (peer[i].fd > 0) { post(&peer[i], T_BYE, 0, 0); drop(&peer[i]); }
    close_fd(&listener); close_fd(&beacon);
    net_state = NET_OFF; net_seat = 0; lobby_n = 0; lag_since = 0;
}
static void lost(Peer *p, const char *why) {     /* Verbindung zu einem Rechner ist weg */
    if (net_state != NET_PLAYING || net_seat) {
        if (net_state == NET_HOSTING) { int was = p->ready; drop(p); if (was) tell_lobby(); return; }
        net_leave();
        say("%s", why);
        return;
    }
    say("Spieler %d ist weg", p->seat + 1);
    seated[p->seat] = 0;
    drop(p);
}

/* -- Spielablauf ------------------------------------------------------- */
static void begin(const Start *s, const u8 *state, size_t n) {
    static NetInput none;
    rules = s->rules;
    delay = s->delay < 1 ? 1 : s->delay > 20 ? 20 : s->delay;
    frame = 0;
    merged_to = delay;
    for (int f = 0; f < RING; f++) for (int k = 0; k < NET_MAX; k++) merged[f][k] = inputs[k][f] = none;
    for (int k = 0; k < NET_MAX; k++) have[k] = delay;
    memset(own, 0, sizeof own);
    for (int i = 0; i < NET_MAX - 1; i++) peer[i].check.frame = 0;
    mine = none;
    lag_since = 0;
    if (net_seat) save_mine(0);                  /* gespielt wird mit dem Spielstand des Gastgebers; nur bei ihm landet er auf der Platte */
    int ok = state_unpack(state, n);             /* auch der Gastgeber: danach gleicht sich alles, was nicht im Zustand steht */
    profile_counters((int *)s->rule_state, 1);
    if (!ok) { net_leave(); say("Stand vom Gastgeber passt nicht"); return; }
    net_state = NET_PLAYING;
}
static int send_start(int resync) {
    Start s = {.rules = rules, .delay = delay, .resync = resync};
    u8 *data;
    size_t n;
    if (!state_pack(&data, &n)) { say("Kein Speicher frei"); return 0; }
    epoch++;
    profile_counters(s.rule_state, 0);
    for (int i = 0; i < NET_MAX - 1; i++) if (peer[i].ready) { s.seat = peer[i].seat; post2(&peer[i], T_STATE, &s, sizeof s, data, n); }
    s.seat = 0;
    begin(&s, data, n);
    free(data);
    return net_state == NET_PLAYING;
}
int net_start(NetRules r, int from_here) {
    if (net_seat || (net_state != NET_HOSTING && net_state != NET_PLAYING)) return 0;
    int seat = 0, worst = 0;
    if (net_state == NET_HOSTING) {
        memset(seated, 0, sizeof seated);
        seated[0] = 1;
        for (int i = 0; i < NET_MAX - 1; i++) {
            if (peer[i].fd > 0 && !peer[i].ready) drop(&peer[i]);
            if (peer[i].ready) { peer[i].seat = ++seat; seated[seat] = 1; if (peer[i].rtt > worst) worst = peer[i].rtt; }
        }
        close_fd(&listener); close_fd(&beacon);
        delay = worst / 17 + 2;
        if (delay > 10) delay = 10;
        net_resyncs = 0;
        rules = r;
        rules.players = seat + 1;
    }
    if (!from_here) { machine_reset(); profile_reset(); }
    return send_start(0);
}
/* Gastgeber: Bilder, fuer die alle Eingaben da sind, an alle verteilen */
static void compose(void) {
    while (net_state == NET_PLAYING && !net_seat) {
        for (int k = 0; k < NET_MAX; k++) if (seated[k] && have[k] <= merged_to) return;
        MsgFrame msg = {merged_to};
        for (int k = 0; k < NET_MAX; k++) {
            if (seated[k]) msg.in[k] = inputs[k][merged_to % RING];        /* wer ging, laesst los */
        }
        memcpy(merged[merged_to % RING], msg.in, sizeof msg.in);
        merged_to++;
        for (int i = 0; i < NET_MAX - 1; i++) if (peer[i].ready) post(&peer[i], T_FRAME, &msg, sizeof msg);
    }
}
void net_keys(u16 keys) { mine.keys = keys & 0x3FF; }
int net_turn(void) { return net_state == NET_PLAYING && rules.turns ? (int)(frame / (rules.turns * 60u) % rules.players) : -1; }
static u64 checksum(void) { u64 t = NOW(); return fnv(m.iwram, sizeof m.iwram, fnv(m.ewram, sizeof m.ewram, fnv(&t, 8, fnv(&m.cpu.pc, 4, FNV)))); }
static void compare(void) {
    for (int i = 0; i < NET_MAX - 1; i++) if (peer[i].ready && peer[i].check.frame) for (int k = 0; k < 8; k++)
        if (own[k].frame == peer[i].check.frame) {
            int same = own[k].hash == peer[i].check.hash;
            peer[i].check.frame = 0;
            if (same) break;
            fprintf(stderr, "[netz] Bild %u weicht bei Platz %d ab\n", own[k].frame, peer[i].seat);
            net_resyncs++;
            send_start(1);
            return;
        }
}
int net_advance(void) {
    if (net_state != NET_PLAYING) return 0;
    if (frame >= merged_to) { if (!lag_since) lag_since = ms(); return 0; }
    lag_since = 0;
    if (frame && frame % HASH_EVERY == 0) {
        MsgHash h = {frame, 0, checksum()};
        if (net_seat) post(&peer[0], T_HASH, &h, sizeof h);
        else { own[frame / HASH_EVERY % 8] = h; u32 f = frame; u8 e = epoch; compare(); if (e != epoch || f != frame || net_state != NET_PLAYING) return 0; }
    }
    MsgInput msg = {frame + delay, mine};      /* eigene Eingabe fuer ein spaeteres Bild */
    if (net_seat) post(&peer[0], T_INPUT, &msg, sizeof msg);
    else { inputs[0][msg.frame % RING] = msg.in; have[0] = msg.frame + 1; compose(); }
    int turn = net_turn();
    u16 keys = 0;
    for (int k = 0; k < NET_MAX; k++) if (turn < 0 || turn == k) keys |= merged[frame % RING][k].keys;
    frame++;
    game_frame(keys);
    return 1;
}

/* -- Nachrichten ------------------------------------------------------- */
static void got(Peer *p, const Head *h, const u8 *d) {
    int host = !net_seat && net_state != NET_JOINING && net_state != NET_WAITING;
    switch (h->type) {
    case T_PING: post(p, T_PONG, d, h->len); return;
    case T_PONG: if (h->len == 8) { u64 t; memcpy(&t, d, 8); int r = ms() - t; p->rtt = p->rtt && p->rtt < r ? (p->rtt * 3 + r) / 4 : r; } return;
    case T_BYE: lost(p, "Der Gastgeber hat das Spiel beendet"); return;
    }
    if (host) {
        if (h->type == T_HELLO && h->len == sizeof(Hello) && net_state == NET_HOSTING && !p->ready) {
            Hello x;
            memcpy(&x, d, sizeof x);
            u8 why = x.magic != MAGIC || x.proto != PROTO ? 1 : x.id != net_id() ? 2 : 0;
            if (why) { post(p, T_REFUSE, &why, 1); shutdown(p->fd, SHUT_WR); return; }
            p->ready = 1;
            post(p, T_WELCOME, 0, 0);
            tell_lobby();
        } else if (net_state == NET_PLAYING && p->ready && h->epoch == epoch) {
            if (h->type == T_INPUT && h->len == sizeof(MsgInput)) {
                MsgInput in;
                memcpy(&in, d, sizeof in);
                if (in.frame != have[p->seat] || in.frame >= merged_to + RING / 2) return;
                inputs[p->seat][in.frame % RING] = in.in;
                have[p->seat]++;
                compose();
            } else if (h->type == T_HASH && h->len == sizeof(MsgHash)) { memcpy(&p->check, d, sizeof p->check); }
        }
        return;
    }
    if (h->type == T_WELCOME && net_state == NET_JOINING) { net_state = NET_WAITING; net_seat = 1; lobby_n = 2; }
    else if (h->type == T_REFUSE && h->len == 1) {
        net_leave();
        say(d[0] == 2 ? "Der Gastgeber hat eine andere Fassung: beide brauchen dieselbe Programmdatei" : "Der Gastgeber spricht ein anderes Protokoll");
    } else if (h->type == T_LOBBY && h->len == 1) lobby_n = d[0];
    else if (h->type == T_STATE && h->len > sizeof(Start) && (net_state == NET_WAITING || net_state == NET_PLAYING)) {
        Start s;
        memcpy(&s, d, sizeof s);
        if (s.seat < 1 || s.seat >= NET_MAX || s.rules.players < 2 || s.rules.players > NET_MAX) return;
        epoch = h->epoch;
        net_seat = s.seat;
        for (int k = 0; k < NET_MAX; k++) seated[k] = k < s.rules.players;
        if (s.resync) net_resyncs++;
        begin(&s, d + sizeof s, h->len - sizeof s);
    } else if (h->type == T_FRAME && h->len == sizeof(MsgFrame) && net_state == NET_PLAYING && h->epoch == epoch) {
        MsgFrame f;
        memcpy(&f, d, sizeof f);
        if (f.frame != merged_to || merged_to - frame >= RING) return;
        memcpy(merged[merged_to++ % RING], f.in, sizeof f.in);
    }
}
static void serve(Peer *p) {
    u64 t = ms();
    if (p->connecting) {
        struct pollfd f = {p->fd, POLLOUT, 0};
        if (poll(&f, 1, 0) > 0) {
            int e = 0;
            socklen_t n = sizeof e;
            getsockopt(p->fd, SOL_SOCKET, SO_ERROR, &e, &n);
            if (e) { net_leave(); say("Keine Verbindung: %s", strerror(e)); return; }
            p->connecting = 0; p->heard = t;
            Hello h = {MAGIC, PROTO, net_id()};
            post(p, T_HELLO, &h, sizeof h);
        } else if (t - p->heard > QUIET) { net_leave(); say("Keine Antwort von dieser Adresse"); }
        return;
    }
    flush_out(p);
    int alone = net_state == NET_HOSTING || (net_state == NET_PLAYING && !net_seat);      /* Gastgeber: Mitspieler schicken nur Kurzes */
    size_t limit = alone ? SMALL : 64u << 20;
    for (int round = 0; round < 64 && p->fd > 0; round++) {
        if (!grow(&p->in, &p->in_max, p->in_n + 65536)) { lost(p, "Kein Speicher frei"); return; }
        ssize_t n = recv(p->fd, p->in + p->in_n, 65536, 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
        if (n <= 0) { lost(p, "Verbindung zum Gastgeber verloren"); return; }
        p->heard = t;
        p->in_n += n;
        size_t at = 0;
        while (p->fd > 0 && p->in_n - at >= sizeof(Head)) {
            Head h;
            memcpy(&h, p->in + at, sizeof h);
            if (h.len > limit) { lost(p, "Unverständliche Daten vom Gastgeber"); return; }
            if (p->in_n - at < sizeof h + h.len) break;
            got(p, &h, p->in + at + sizeof h);
            at += sizeof h + h.len;
        }
        if (p->fd <= 0) return;
        memmove(p->in, p->in + at, p->in_n -= at);
    }
    if (t - p->pinged > 500) { p->pinged = t; post(p, T_PING, &t, 8); }
    if (t - p->heard > QUIET) lost(p, "Der Gastgeber antwortet nicht mehr");
}
void net_poll(void) {
    if (net_state == NET_OFF) return;
    if (listener >= 0) for (int fd; (fd = accept(listener, 0, 0)) >= 0;) {
        int i = 0;
        while (i < NET_MAX - 1 && peer[i].fd > 0) i++;
        if (i == NET_MAX - 1) { close(fd); continue; }
        plain(fd);
        peer[i] = (Peer){.fd = fd, .heard = ms()};
    }
    if (beacon >= 0) {
        struct sockaddr_in from;
        socklen_t n = sizeof from;
        Hello q;
        while (recvfrom(beacon, &q, sizeof q, 0, (void *)&from, &n) == sizeof q) if (q.magic == MAGIC && q.proto == PROTO) {
            Offer a = {{MAGIC, PROTO, net_id()}, net_players(), net_port, own_game};
            sendto(beacon, &a, sizeof a, 0, (void *)&from, n);
            n = sizeof from;
        }
    }
    for (int i = 0; i < NET_MAX - 1; i++) if (peer[i].fd > 0) serve(&peer[i]);
    if (net_state == NET_PLAYING && !net_seat) { compose(); compare(); }
}

/* -- Suche ------------------------------------------------------------- */
int net_search(NetGame *out, int max) {
    static NetGame found[8];
    static u64 seen[8], ids[8], asked;
    static int n;
    u64 t = ms();
    if (seeker < 0) {
        int one = 1;
        if ((seeker = socket(AF_INET, SOCK_DGRAM, 0)) < 0) return 0;
        setsockopt(seeker, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
        plain(seeker);
        n = 0; asked = 0;
    }
    if (t - asked > 1000) {
        Hello q = {MAGIC, PROTO, 0};
        asked = t;
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(net_port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        sendto(seeker, &q, sizeof q, 0, (void *)&a, sizeof a);
#ifdef __SWITCH__
        a.sin_addr.s_addr = INADDR_BROADCAST;
        sendto(seeker, &q, sizeof q, 0, (void *)&a, sizeof a);
#else
        struct ifaddrs *list = 0;
        getifaddrs(&list);
        for (struct ifaddrs *i = list; i; i = i->ifa_next) if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && i->ifa_flags & IFF_BROADCAST && i->ifa_flags & IFF_UP && i->ifa_broadaddr) {
            a.sin_addr = ((struct sockaddr_in *)i->ifa_broadaddr)->sin_addr;
            sendto(seeker, &q, sizeof q, 0, (void *)&a, sizeof a);
        }
        if (list) freeifaddrs(list);
#endif
    }
    Offer r;
    struct sockaddr_in from;
    for (socklen_t fl = sizeof from; recvfrom(seeker, &r, sizeof r, 0, (void *)&from, &fl) == sizeof r; fl = sizeof from) {
        if (r.h.magic != MAGIC || r.port > 65535 || r.players > NET_MAX) continue;
        NetGame g = {.fits = r.h.id == net_id(), .players = r.players};
        char ip[40];
        inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
        if (r.port == NET_PORT) snprintf(g.address, sizeof g.address, "%s", ip); else snprintf(g.address, sizeof g.address, "%s:%u", ip, r.port);
        int k = 0;
        while (k < n && ids[k] != r.game) k++;
        if (k == 8) continue;
        if (k == n) { n++; found[k] = g; ids[k] = r.game; }
        found[k].players = g.players; seen[k] = t;
    }
    for (int k = 0; k < n; k++) if (t - seen[k] > 3500) { n--; memmove(found + k, found + k + 1, (n - k) * sizeof *found); memmove(seen + k, seen + k + 1, (n - k) * sizeof *seen); memmove(ids + k, ids + k + 1, (n - k) * sizeof *ids); k--; }
    if (n < max) max = n;
    memcpy(out, found, max * sizeof *out);
    return max;
}
void net_search_end(void) { close_fd(&seeker); }
void net_addresses(char *out, int max) {
    int used = 0;
    *out = 0;
#ifdef __SWITCH__
    struct in_addr own = {.s_addr = platform_address()};
    if (own.s_addr && own.s_addr != htonl(INADDR_LOOPBACK)) used = snprintf(out, max, "%s", inet_ntoa(own));
#else
    struct ifaddrs *list = 0;
    getifaddrs(&list);
    for (struct ifaddrs *i = list; i; i = i->ifa_next) if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && i->ifa_flags & IFF_UP && i->ifa_flags & IFF_BROADCAST && !(i->ifa_flags & IFF_LOOPBACK) && strncmp(i->ifa_name, "docker", 6) && strncmp(i->ifa_name, "virbr", 5) && strncmp(i->ifa_name, "br-", 3)) {
        char ip[40];
        inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, ip, sizeof ip);
        if (used + (int)strlen(ip) + 3 < max) used += snprintf(out + used, max - used, "%s%s", used ? ", " : "", ip);
    }
    if (list) freeifaddrs(list);
#endif
    if (!used) snprintf(out, max, "kein Netzwerk");
}
