/* Devices of a group, as folders, that meet in pairs over a socket: they all end up with the same, whoever met whom, wherever it broke off */
#include "net/share.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

/* covers and lyrics have a test of their own, test/ui/test_extras.c */
#include "lib/extras.h"
uint8_t *extras_give(const extras_want_t *w, size_t *len) { (void)w; (void)len; return NULL; }
static int s_wants; static bool s_all;        /* so many things to ask for; whether they were dealt with */
int  extras_next(const char *peer, extras_want_t *w) { (void)peer; memset(w, 0, sizeof *w); if (!s_wants) return 0; s_wants--; return 1; }
void extras_stop(bool all) { s_all = all; }
bool extras_same(const extras_want_t *w, uint64_t sum) { (void)w; (void)sum; return false; }
FILE *extras_part(void) { return NULL; }
bool extras_took(const extras_want_t *w, uint64_t sum, bool whole) { (void)w; (void)sum; (void)whole; return false; }
uint64_t extras_sum(const uint8_t *b, size_t n, uint64_t sum) { (void)b; (void)n; return sum; }

static int s_bad;
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_bad++; } } while (0)
static char s_at[200];
static uint8_t s_key[SEAL_KEY];
#define DEVS 4
static const char *const DEV[DEVS] = { "iphone-91bc", "mac-07de", "deck-3f2a", "mac-1111" };

/* ---- a connection that can break off or change a byte ---- */
typedef struct { int fd; long left, bend; } wire_t;                      /* left: bytes until it breaks; bend: until one is changed. -1: never */
static bool get(void *arg, void *buf, size_t n)
{
    for (uint8_t *b = buf; n;) { const ssize_t k = read(((wire_t *)arg)->fd, b, n); if (k <= 0) return false; b += k; n -= (size_t)k; }
    return true;
}
static bool put(void *arg, const void *buf, size_t n)
{
    wire_t *w = arg;
    uint8_t *b = malloc(n ? n : 1);
    memcpy(b, buf, n);
    if (w->bend >= 0) { if ((size_t)w->bend < n) b[w->bend] ^= 4; w->bend = (size_t)w->bend < n ? -1 : w->bend - (long)n; }
    size_t m = n;
    if (w->left >= 0) { if ((size_t)w->left < n) m = (size_t)w->left; w->left -= (long)m; }
    bool ok = m == 0 || write(w->fd, b, m) == (ssize_t)m;
    free(b);
    if (m < n) { shutdown(w->fd, SHUT_RDWR); ok = false; }
    return ok;
}
static void by_chance(void *b, size_t n) { for (size_t i = 0; i < n; i++) ((uint8_t *)b)[i] = (uint8_t)rand(); }

static bool s_old;                           /* the one that answers is from before covers and lyrics (run.sh makes it from today's) */
share_end_t old_answer(share_t *s, const share_io_t *io, const uint8_t key[SEAL_KEY], const char *root, const char *me, bool *news);
typedef struct { wire_t w; char root[256]; const char *me; const uint8_t *key; share_end_t end; bool news; } side_t;
static void *answers(void *arg)
{
    side_t *a = arg;
    share_t *s = malloc(sizeof *s);
    a->end = (s_old ? old_answer : share_answer)(s, &(share_io_t){ get, put, by_chance, &a->w }, a->key, a->root, a->me, &a->news);
    shutdown(a->w.fd, SHUT_RDWR);
    free(s);
    return NULL;
}
static share_end_t meet(int who, int whom, const uint8_t *key, long left, long bend, share_got_t *got)       /* who asks whom */
{
    int fd[2];
    socketpair(AF_UNIX, SOCK_STREAM, 0, fd);
    /* a changed length has both waiting for the other: over after some silence, as on the network (net/group) */
    for (int i = 0; i < 2; i++) setsockopt(fd[i], SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){ .tv_sec = 1 }, sizeof(struct timeval));
    side_t b = { .w = { fd[1], left, bend }, .me = DEV[whom], .key = s_key };
    snprintf(b.root, sizeof b.root, "%s/%d", s_at, whom);
    char root[256];
    snprintf(root, sizeof root, "%s/%d", s_at, who);
    pthread_t t;
    pthread_create(&t, NULL, answers, &b);
    wire_t w = { fd[0], -1, -1 };
    share_t *s = malloc(sizeof *s);
    const share_end_t e = share_ask(s, &(share_io_t){ get, put, by_chance, &w }, key, root, DEV[who], who == 2, got);
    free(s);
    shutdown(fd[0], SHUT_RDWR);
    pthread_join(t, NULL);
    if (e == SHARE_OK) OK(b.news == (who == 2));
    close(fd[0]); close(fd[1]);
    return e;
}

/* ---- what is on them ---- */
static void name(char *p, size_t n, int on, int of, const char *file) { snprintf(p, n, "%s/%d/Sync/%s%s%s", s_at, on, DEV[of], file ? "/" : "", file ? file : ""); }
static void write_to(int on, int of, const char *file, int lines, bool anew)
{
    static int no;
    char p[300];
    name(p, sizeof p, on, of, file);
    FILE *f = fopen(p, anew ? "wb" : "ab");
    if (!f) { perror(p); exit(1); }
    for (int i = 0; i < lines; i++) fprintf(f, "%d\t%s wrote line %d, and it is not a short one\n", rand(), DEV[of], no++);
    fclose(f);
}
static bool alike(int a, int b, int of, const char *file)
{
    char p[300], cmd[700];
    name(p, sizeof p, a, of, file);
    int n = snprintf(cmd, sizeof cmd, "cmp -s '%s' ", p);
    name(p, sizeof p, b, of, file);
    snprintf(cmd + n, sizeof cmd - (size_t)n, "'%s'", p);
    return system(cmd) == 0;
}
static bool there(int on, int of, const char *file) { char p[300]; name(p, sizeof p, on, of, file); return access(p, F_OK) == 0; }

int main(int argc, char **argv)
{
    (void)argc;
    snprintf(s_at, sizeof s_at, "%s", argv[1]);
    srand(3);
    char code[SHARE_CODE], tidy[SHARE_CODE], loose[40], tag[SHARE_TAG], tag2[SHARE_TAG];
    uint8_t other[SEAL_KEY], same[SEAL_KEY];
    share_code_new(code, by_chance);
    OK(strlen(code) == 19 && share_code_read(code, s_key, tidy) && !strcmp(code, tidy));
    for (int i = 0, o = 0; i < 20; i++) if (code[i] != '-') { loose[o++] = code[i] == 'O' ? '0' : code[i] >= 'A' ? (char)(code[i] + 32) : code[i]; }
    OK(share_code_read(loose, same, tidy) && !memcmp(same, s_key, SEAL_KEY) && !strcmp(code, tidy));
    OK(!share_code_read("ABCD-EFGH", other, tidy) && !share_code_read("ABCD-EFGH-IJKL-MNO!", other, tidy) && !share_code_read("ABCD-EFGH-IJKL-MNOPQ", other, tidy));
    share_code_new(code, by_chance); OK(share_code_read(code, other, tidy));
    share_tag(s_key, tag); share_tag(other, tag2); OK(strlen(tag) == 16 && strcmp(tag, tag2));

    for (int i = 0; i < DEVS; i++) {
        char p[300];
        snprintf(p, sizeof p, "%s/%d", s_at, i); mkdir(p, 0775);
        snprintf(p, sizeof p, "%s/%d/Sync", s_at, i); mkdir(p, 0775);
        name(p, sizeof p, i, i, NULL); mkdir(p, 0775);
    }
    static const char *const FILES[] = { "2026-11.tsv", "2026-12.tsv", "songs.tsv", "tapes.tsv" };
    share_got_t got;
    write_to(0, 0, "2026-12.tsv", 300, false);
    write_to(0, 0, "undated.tsv", 3, false);
    write_to(1, 1, "2026-12.tsv", 5, false);

    /* once; then nothing is new; then only the new lines */
    OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && got.files == 1 && alike(0, 1, 0, "2026-12.tsv") && !there(1, 0, "undated.tsv") && !there(1, 0, "../.list.tmp"));
    OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && got.files == 0 && got.bytes == 0);
    write_to(0, 0, "2026-12.tsv", 1, false);
    OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && got.files == 1 && got.bytes < 100 && alike(0, 1, 0, "2026-12.tsv"));
    /* one that was off hears of the phone from the Mac */
    OK(meet(2, 1, s_key, -1, -1, &got) == SHARE_OK && got.files == 2 && alike(0, 2, 0, "2026-12.tsv") && alike(1, 2, 1, "2026-12.tsv"));
    /* covers and lyrics: so many at a time; an older one doesn't know of them, which is no fault, and it is asked again next time */
    s_wants = 150; OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && got.more && s_all && s_wants == 50);
    OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && !got.more && s_all && !s_wants);
    s_old = true; s_wants = 5; OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && !got.more && !s_all && s_wants == 4);
    s_old = false; s_wants = 0;
    /* a stranger gets nothing, either way */
    OK(meet(3, 0, other, -1, -1, &got) != SHARE_OK && !got.files && !there(3, 0, NULL));

    /* its history erased: the copies go too, and an old copy doesn't bring it back */
    char p[300];
    name(p, sizeof p, 0, 0, "2026-12.tsv"); remove(p);
    name(p, sizeof p, 0, 0, "edition.txt"); FILE *f = fopen(p, "wb"); fputs("1\n", f); fclose(f);
    OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && !there(1, 0, "2026-12.tsv"));
    OK(there(2, 0, "2026-12.tsv") && meet(1, 2, s_key, -1, -1, &got) == SHARE_OK && !there(1, 0, "2026-12.tsv"));
    OK(meet(2, 1, s_key, -1, -1, &got) == SHARE_OK && !there(2, 0, "2026-12.tsv"));
    /* the same name with other lines, longer or not */
    write_to(0, 0, "2026-12.tsv", 40, true); OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && alike(0, 1, 0, "2026-12.tsv"));
    write_to(0, 0, "2026-12.tsv", 90, true); OK(meet(1, 0, s_key, -1, -1, &got) == SHARE_OK && alike(0, 1, 0, "2026-12.tsv"));

    /* a year of it: anybody writes, anybody meets anybody, and most connections break off or are tampered with */
    int cut = 0, bent = 0;
    for (int i = 0; i < 1500; i++) {
        const int d = rand() % DEVS, a = rand() % DEVS, b = (a + 1 + rand() % (DEVS - 1)) % DEVS;
        write_to(d, d, FILES[rand() % 3], rand() % 40, false);
        const long left = rand() % 3 ? rand() % 20000 : -1, bend = rand() % 4 ? -1 : rand() % 20000;
        const share_end_t e = meet(a, b, s_key, left, bend, &got);
        cut += e == SHARE_BROKE_OFF;
        bent += e == SHARE_STRANGER;
        OK(e != SHARE_CARD);
    }
    for (int round = 0; round < 2; round++) for (int a = 0; a < DEVS; a++) for (int b = 0; b < DEVS; b++) if (a != b) OK(meet(a, b, s_key, -1, -1, &got) == SHARE_OK);
    for (int of = 0; of < DEVS; of++) for (int on = 0; on < DEVS; on++) for (int k = 0; k < 3; k++) OK(alike(of, on, of, FILES[k]));
    printf("  1500 meetings, %d broken off, %d tampered with: all alike. Memory: %u bytes\n", cut, bent, (unsigned)sizeof(share_t));
    if (!s_bad) printf("share: OK\n");
    return s_bad != 0;
}
