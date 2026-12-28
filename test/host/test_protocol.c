/* What the devices of a group say to each other, as the apps in the App Store say it: protocol_v1.txt has a whole meeting, byte by byte, what a board
 * says over Bluetooth, and what is made of a group's code. Today's code has to say the very same, and to understand it, from either end. If this fails,
 * don't make the file anew: devices with the older version are out there. docs/SYNC.md, "The protocol is fixed", says how something new gets in.
 *
 * test_protocol <folder> <protocol_v1.txt>; the file is only written if there is none */
#include "net/share.h"
#include "netkit/wake.h"
#include "lib/extras.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int s_bad;
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_bad++; } } while (0)
#define CODE  "K7QM-2XFP-ADTR-HW4C"
#define TRACK "0123456789abcdef0123456789abcdef"
#define COVER 5000                           /* more than one piece */

/* ---- one cover and one song's lyrics ---- */
static int s_left, s_took;
static uint8_t *cover(size_t n) { uint8_t *b = malloc(n); for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(i * 7 + i / 256); return b; }
uint8_t *extras_give(const extras_want_t *w, size_t *len) { return cover(*len = w->words ? 60 : COVER); }
int  extras_next(const char *peer, extras_want_t *w)
{
    OK(!strcmp(peer, "deck-3f2a"));
    memset(w, 0, sizeof *w);
    if (!s_left) return 0;
    snprintf(w->track, sizeof w->track, "%s", TRACK);
    w->words = s_left-- == 1;
    w->timed = w->words;
    w->ms = w->words ? 215000 : 0;
    return 1;
}
void extras_stop(bool all) { OK(all); }
bool extras_same(const extras_want_t *w, uint64_t sum) { (void)w; (void)sum; return false; }
FILE *extras_part(void) { return tmpfile(); }
bool extras_took(const extras_want_t *w, uint64_t sum, bool whole) { (void)w; OK(whole && sum); s_took++; return whole; }
uint64_t extras_sum(const uint8_t *b, size_t n, uint64_t sum) { for (size_t i = 0; i < n; i++) sum = sum * 31 + b[i] + 1; return sum; }

/* ---- a line of the file ---- */
typedef struct { uint8_t b[40000]; size_t n, at; } bytes_t;
static void add(bytes_t *o, const void *p, size_t n) { if (o->n + n <= sizeof o->b) { memcpy(o->b + o->n, p, n); o->n += n; } else OK(!"room"); }
static bool line_of(const char *file, const char *name, bytes_t *o)
{
    FILE *f = fopen(file, "r");
    char is[40];
    bool found = false;
    o->n = o->at = 0;
    while (f && !found && fscanf(f, "%39s", is) == 1) {
        found = !strcmp(is, name);
        int c;
        unsigned v;
        while ((c = fgetc(f)) != '\n' && c != EOF) if (found && c != ' ') { char two[3] = { (char)c, (char)fgetc(f), 0 }; if (sscanf(two, "%2x", &v) == 1) add(o, &(uint8_t){ (uint8_t)v }, 1); }
    }
    if (f) fclose(f);
    return found;
}
static void put_line(FILE *f, const char *name, const bytes_t *b) { fprintf(f, "%s ", name); for (size_t i = 0; i < b->n; i++) fprintf(f, "%02x", b->b[i]); fputc('\n', f); }

/* ---- a wire: to the other one, or against what was written down ---- */
typedef struct { int fd; const bytes_t *in; size_t at; bytes_t out; uint8_t chance; } wire_t;
static bool get(void *arg, void *buf, size_t n)
{
    wire_t *w = arg;
    if (w->in) { if (w->in->n - w->at < n) return false; memcpy(buf, w->in->b + w->at, n); w->at += n; return true; }
    for (uint8_t *b = buf; n;) { const ssize_t k = read(w->fd, b, n); if (k <= 0) return false; b += k; n -= (size_t)k; }
    return true;
}
static bool put(void *arg, const void *buf, size_t n) { wire_t *w = arg; add(&w->out, buf, n); return w->in || write(w->fd, buf, n) == (ssize_t)n; }
static void by_chance_a(void *b, size_t n) { for (size_t i = 0; i < n; i++) ((uint8_t *)b)[i] = (uint8_t)(0x10 + i); }
static void by_chance_b(void *b, size_t n) { for (size_t i = 0; i < n; i++) ((uint8_t *)b)[i] = (uint8_t)(0xC0 - i); }
static void say_time(char *o, size_t n) { snprintf(o, n, "1800000000\tEurope/Berlin"); }
static int s_told, s_has, s_heard;
static void told(int64_t utc, const char *zone) { OK(utc == 1800000000 && !strcmp(zone, "Europe/Berlin")); s_told++; }
static void k_begin(void *a, const char *who) { (void)a; OK(!strcmp(who, "deck-3f2a")); }
static void k_has(void *a, const char *who, const char *of, uint32_t ed, uint32_t size, bool sure) { (void)a; (void)who; (void)ed; (void)size; (void)sure; OK(!strcmp(of, "deck-3f2a")); s_has++; }
static bool k_line(void *a, int i, char *o, size_t n) { (void)a; if (i) return false; snprintf(o, n, "iphone-91bc\tdeck-3f2a\t2\t100"); return true; }
static void k_heard(void *a, const char *l, const char *from) { (void)a; OK(!strcmp(l, "iphone-91bc\tdeck-3f2a\t2\t100") && !strcmp(from, "deck-3f2a")); s_heard++; }
static const share_knows_t KNOWS = { k_begin, k_has, k_line, k_heard, NULL };

/* ---- the two devices ---- The one that asks has the first lines of the other's December */
static char s_a[300], s_b[300];
static uint8_t s_key[SEAL_KEY];
static void lines(const char *root, int n)
{
    char p[400];
    mkdir(root, 0775);
    snprintf(p, sizeof p, "%s/Sync", root); mkdir(p, 0775);
    snprintf(p, sizeof p, "%s/Sync/deck-3f2a", root); mkdir(p, 0775);
    snprintf(p, sizeof p, "%s/Sync/deck-3f2a/edition.txt", root);
    FILE *f = fopen(p, "wb"); fputs("2\n", f); fclose(f);
    snprintf(p, sizeof p, "%s/Sync/deck-3f2a/2026-12.tsv", root);
    f = fopen(p, "wb");
    for (int i = 0; i < n; i++) fprintf(f, "2026-12-%02d\t20:%02d:00\ta song that was played, number %d\n", i % 28 + 1, i % 60, i);
    fclose(f);
}
static bool alike(void)
{
    char cmd[900];
    snprintf(cmd, sizeof cmd, "cmp -s '%s/Sync/deck-3f2a/2026-12.tsv' '%s/Sync/deck-3f2a/2026-12.tsv'", s_a, s_b);
    return system(cmd) == 0;
}
static void answers(wire_t *w)
{
    share_t *s = malloc(sizeof *s);
    bool news = false;
    OK(share_answer(s, &(share_io_t){ get, put, by_chance_b, w, say_time, NULL, &KNOWS }, s_key, s_b, "deck-3f2a", &news) == SHARE_OK && news);
    free(s);
}
static void *answers_too(void *w) { answers(w); return NULL; }
static void asks(wire_t *w)
{
    share_got_t got;
    share_t *s = malloc(sizeof *s);
    lines(s_a, 20);
    s_left = 2; s_took = s_told = s_heard = 0;
    OK(share_ask(s, &(share_io_t){ get, put, by_chance_a, w, NULL, told, &KNOWS }, s_key, s_a, "mac-07de", true, &got) == SHARE_OK);
    OK(got.files == 1 && got.extras == 2 && s_took == 2 && s_told == 1 && s_heard == 1 && alike());
    free(s);
}

/* ---- Bluetooth, and what the code makes ---- */
static void others(const char *name, bytes_t *o)
{
    static const uint8_t no[WAKE_NO] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    wake_board_t board;
    uint8_t says[WAKE_SAYS], ask[WAKE_ASKS], give[WAKE_GIVES], air[WAKE_AIR], flags;
    char tag[SHARE_TAG], ssid[33], pass[65], code[WAKE_CODE + 1];
    wake_ask_t what;
    uint8_t minutes;
    o->n = o->at = 0;
    wake_says(&board, s_key, WAKE_ONLINE | WAKE_OWN, no, says);
    wake_ask(s_key, says, WAKE_MAKE, 10, ask);
    if (!strcmp(name, "key")) add(o, s_key, sizeof s_key);
    if (!strcmp(name, "tag")) { share_tag(s_key, tag); add(o, tag, strlen(tag)); }
    if (!strcmp(name, "wifi")) { share_wifi(s_key, ssid, pass); add(o, ssid, strlen(ssid) + 1); add(o, pass, strlen(pass)); }
    if (!strcmp(name, "air")) { wake_air(air, s_key, "deck-3f2a", 0x5A, WAKE_PAIR); add(o, air, sizeof air); }
    if (!strcmp(name, "says")) { add(o, says, sizeof says); OK(wake_heard(s_key, says, sizeof says, &flags) && flags == (WAKE_ONLINE | WAKE_OWN)); }
    if (!strcmp(name, "ask")) { add(o, ask, sizeof ask); OK(wake_asked(&board, s_key, ask, sizeof ask, &what, &minutes) && what == WAKE_MAKE && minutes == 10); }
    if (!strcmp(name, "give")) { wake_give(s_key, no, CODE, give); add(o, give, sizeof give); OK(wake_given(s_key, give, sizeof give, code) && !strcmp(code, CODE)); }
    if (!strcmp(name, "services")) add(o, WAKE_SERVICE WAKE_STATE WAKE_ASK WAKE_JOIN, strlen(WAKE_SERVICE WAKE_STATE WAKE_ASK WAKE_JOIN));
}
static const char *const OTHERS[] = { "key", "tag", "wifi", "air", "says", "ask", "give", "services" };
#define N_OTHERS (sizeof OTHERS / sizeof *OTHERS)

int main(int argc, char **argv)
{
    static bytes_t is, was, asked, answered;
    static wire_t a, b;
    char tidy[SHARE_CODE];
    if (argc < 3) return 2;
    snprintf(s_a, sizeof s_a, "%s/a", argv[1]);
    snprintf(s_b, sizeof s_b, "%s/b", argv[1]);
    OK(share_code_read(CODE, s_key, tidy) && !strcmp(tidy, CODE));
    lines(s_b, 300);

    if (access(argv[2], F_OK)) {
        int fd[2];
        pthread_t t;
        socketpair(AF_UNIX, SOCK_STREAM, 0, fd);
        a.fd = fd[0]; b.fd = fd[1];
        pthread_create(&t, NULL, answers_too, &b);
        asks(&a);
        shutdown(fd[0], SHUT_RDWR);
        pthread_join(t, NULL);
        FILE *f = s_bad ? NULL : fopen(argv[2], "w");
        if (!f) return 1;
        for (size_t i = 0; i < N_OTHERS; i++) { others(OTHERS[i], &is); put_line(f, OTHERS[i], &is); }
        put_line(f, "asked", &a.out);
        put_line(f, "answered", &b.out);
        fclose(f);
        printf("protocol: written, %zu and %zu bytes\n", a.out.n, b.out.n);
        return 0;
    }
    for (size_t i = 0; i < N_OTHERS; i++) {
        others(OTHERS[i], &is);
        if (!line_of(argv[2], OTHERS[i], &was) || is.n != was.n || memcmp(is.b, was.b, is.n)) { printf("FAIL: \"%s\" isn't what it was in version 1\n", OTHERS[i]); s_bad++; }
    }
    OK(line_of(argv[2], "asked", &asked) && line_of(argv[2], "answered", &answered));
    /* a version 1 asks today's; today's asks a version 1 */
    b = (wire_t){ .in = &asked };
    answers(&b);
    if (b.at != asked.n || b.out.n != answered.n || memcmp(b.out.b, answered.b, answered.n)) { printf("FAIL: what is answered isn't what it was in version 1\n"); s_bad++; }
    a = (wire_t){ .in = &answered };
    asks(&a);
    if (a.at != answered.n || a.out.n != asked.n || memcmp(a.out.b, asked.b, asked.n)) { printf("FAIL: what is asked isn't what it was in version 1\n"); s_bad++; }
    if (!s_bad) printf("protocol: OK, as version 1 says it\n");
    return s_bad != 0;
}
