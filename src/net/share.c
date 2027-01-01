#include "net/share.h"
#include "lib/extras.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NAME  40                             /* of a device, and of a file */
#define LIST_MOST (256u * 1024 * 1024)       /* larger than any list: something is wrong with it there */
#define CHECK 1024                           /* so much before the place where it goes on has to be alike */

/* ---- the group ---- */
static const char LETTERS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";       /* base32: no 0 and 1 */

void share_code_new(char out[SHARE_CODE], void (*random)(void *buf, size_t n))
{
    uint8_t r[16];
    random(r, sizeof r);
    for (int i = 0, o = 0; i < 16; i++) {
        if (i && i % 4 == 0) out[o++] = '-';
        out[o++] = LETTERS[r[i] & 31];
        out[o] = 0;
    }
}
bool share_code_read(const char *text, uint8_t key[SEAL_KEY], char tidy[SHARE_CODE])
{
    uint8_t c[SEAL_KEY] = "Tape Deck group.";                          /* the rest is the code's 16 letters */
    int n = 0, o = 0;
    for (; *text; text++) {
        char l = *text >= 'a' && *text <= 'z' ? (char)(*text - 32) : *text == '0' ? 'O' : *text == '1' ? 'I' : *text;
        if (l == ' ' || l == '-') continue;
        if (!strchr(LETTERS, l) || n == 16) return false;
        if (n && n % 4 == 0) tidy[o++] = '-';
        tidy[o++] = l;
        c[16 + n++] = (uint8_t)l;
    }
    if (n != 16) return false;
    tidy[o] = 0;
    seal_derive(key, c, (const uint8_t *)"the key of it   ");
    return true;
}
void share_tag(const uint8_t key[SEAL_KEY], char out[SHARE_TAG])
{
    uint8_t t[SEAL_KEY];
    seal_derive(t, key, (const uint8_t *)"its public name ");
    for (int i = 0; i < 8; i++) snprintf(out + 2 * i, 3, "%02x", t[i]);
}

void share_wifi(const uint8_t key[SEAL_KEY], char ssid[33], char pass[65])
{
    static const char easy[] = "abcdefghijkmnpqrstuvwxyz23456789";       /* without l and o, 0 and 1: it may be typed */
    uint8_t t[SEAL_KEY];
    seal_derive(t, key, (const uint8_t *)"its own Wi-Fi   ");
    snprintf(ssid, 33, "Tape Deck %02x%02x", t[0], t[1]);
    for (int i = 0; i < 14; i++) pass[i] = i == 4 || i == 9 ? '-' : easy[t[2 + i] & 31];
    pass[14] = 0;
}

/* ---- sealed pieces: 2 bytes of length, then that many. An empty one ends a list ---- */
#define ANSWERS (1ull << 63)                 /* the two directions never share a number */
static bool say(share_t *s, uint64_t way, size_t n)                    /* n bytes of buf, which are gone afterwards */
{
    const size_t all = n + SEAL_MORE;
    const uint8_t len[2] = { (uint8_t)all, (uint8_t)(all >> 8) };
    seal(s->key, way | s->out++, len, 2, s->buf, n);
    return s->io.write(s->io.arg, len, 2) && s->io.write(s->io.arg, s->buf, all);
}
static bool says(share_t *s, uint64_t way, const char *text) { const size_t n = strlen(text); memcpy(s->buf, text, n); return say(s, way, n); }
static share_end_t hear(share_t *s, uint64_t way)                      /* into buf, a 0 after it */
{
    uint8_t len[2];
    if (!s->io.read(s->io.arg, len, 2)) return SHARE_BROKE_OFF;
    const size_t n = len[0] | (size_t)len[1] << 8;
    if (n < SEAL_MORE || n > SHARE_PIECE + SEAL_MORE) return SHARE_STRANGER;
    if (!s->io.read(s->io.arg, s->buf, n)) return SHARE_BROKE_OFF;
    if (!seal_open(s->key, way | s->in++, len, 2, s->buf, n)) return SHARE_STRANGER;
    s->n = n - SEAL_MORE;
    s->buf[s->n] = 0;
    return SHARE_OK;
}

/* ---- files ---- */
/* Names come from others: nothing that leads out of the folder, and only what is meant to be shared */
static bool good_device(const char *n) { const size_t l = strlen(n); return l > 0 && l < NAME && strspn(n, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") == l; }
/* What songs sound like (lib/sounds.h): tens of MB, where the rest is a few. It comes last, and doesn't count when it is asked whether two devices are
 * alike: nobody is woken for it, or a board would be for every song that the phone has listened to. It has nothing to do with the history either, and
 * stays when that is erased */
static bool heavy(const char *n) { return !strcmp(n, "sounds.rec"); }
/* What a device is called (lib/names.h). It goes along with the rest, and doesn't count either: one with an older version never gets it, and would seem
 * to lack something for good. So its size is said as "0:20", which an older one takes for 0 */
static bool slight(const char *n) { return !strcmp(n, "name.tsv"); }
static bool good_file(const char *n)
{
    if (!strcmp(n, "songs.tsv") || !strcmp(n, "extras.tsv") || !strcmp(n, "tapes.tsv") || !strcmp(n, "have.tsv") || !strcmp(n, "filters.tsv") || slight(n) || !strcmp(n, "sounds.rec")) return true;
    if (strlen(n) != 11 || strcmp(n + 7, ".tsv") || n[4] != '-') return false;                  /* 2026-12.tsv */
    for (int i = 0; i < 7; i++) if (i != 4 && (n[i] < '0' || n[i] > '9')) return false;
    return true;
}
static uint32_t size_of(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode) && st.st_size < 0x7FFFFFFF ? (uint32_t)st.st_size : 0; }

static uint32_t edition(const char *root, const char *dev)
{
    char p[260], b[16] = "";
    snprintf(p, sizeof p, "%s/Sync/%s/edition.txt", root, dev);
    FILE *f = fopen(p, "rb");
    if (f) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    return (uint32_t)strtoul(b, NULL, 10);
}
void share_have(const char *root, const char *only, void (*each)(void *arg, const char *of, uint32_t edition, uint32_t size), void *arg)
{
    char p[300];
    snprintf(p, sizeof p, "%s/Sync", root);
    DIR *all = opendir(p);
    for (struct dirent *d; all && (d = readdir(all));) {
        if (!good_device(d->d_name) || (only && strcmp(only, d->d_name))) continue;
        uint32_t size = 0;
        snprintf(p, sizeof p, "%s/Sync/%s", root, d->d_name);
        DIR *one = opendir(p);
        for (struct dirent *e; one && (e = readdir(one));) {
            if (!good_file(e->d_name) || heavy(e->d_name) || slight(e->d_name)) continue;
            snprintf(p, sizeof p, "%s/Sync/%s/%s", root, d->d_name, e->d_name);
            size += size_of(p);
        }
        if (one) closedir(one);
        each(arg, d->d_name, edition(root, d->d_name), size);
    }
    if (all) closedir(all);
}
/* the CHECK bytes before at, as a number */
static bool check(const char *p, uint32_t at, uint32_t *out)
{
    FILE *f = fopen(p, "rb");
    uint32_t h = 2166136261u, left = at < CHECK ? at : CHECK;
    bool ok = f && fseek(f, (long)(at - left), SEEK_SET) == 0;
    uint8_t b[128];
    while (ok && left) {
        const size_t n = left < sizeof b ? left : sizeof b;
        ok = fread(b, 1, n, f) == n;
        for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
        left -= (uint32_t)n;
    }
    if (f) fclose(f);
    *out = h;
    return ok;
}
/* fields of a line, taken apart in place */
static int fields(char *l, char **f, int most)
{
    int n = 0;
    while (l && n < most) { f[n++] = l; if ((l = strchr(l, '\t'))) *l++ = 0; }
    return n;
}

/* ---- the one that answers ---- */
/* what was in the list, until the other says that it has taken all of it */
typedef struct { struct { char of[NAME]; uint32_t edition, size; } *e; int n; } listed_t;
static void note(listed_t *l, const char *of, uint32_t ed, uint32_t size)
{
    void *m = realloc(l->e, (size_t)(l->n + 1) * sizeof *l->e);
    if (!m) return;                                                      /* then it is thought to have less, which does no harm */
    l->e = m;
    snprintf(l->e[l->n].of, NAME, "%s", of);
    l->e[l->n].edition = ed;
    l->e[l->n++].size = size;
}
static bool list(share_t *s, const char *root, listed_t *listed)
{
    char p[300];
    size_t n = 0;
    bool ok = true;
    snprintf(p, sizeof p, "%s/Sync", root);
    DIR *all = opendir(p);
    for (struct dirent *d; ok && all && (d = readdir(all));) {
        if (!good_device(d->d_name)) continue;
        const uint32_t ed = edition(root, d->d_name);
        uint32_t sum = 0;
        snprintf(p, sizeof p, "%s/Sync/%s", root, d->d_name);
        DIR *one = opendir(p);
        for (struct dirent *e; ok && one && (e = readdir(one));) {
            if (!good_file(e->d_name)) continue;
            snprintf(p, sizeof p, "%s/Sync/%s/%s", root, d->d_name, e->d_name);
            const uint32_t size = size_of(p);
            if (!heavy(e->d_name) && !slight(e->d_name)) sum += size;
            if (n > SHARE_PIECE - 128) { ok = say(s, ANSWERS, n); n = 0; }
            n += (size_t)snprintf((char *)s->buf + n, 128, "%s\t%u\t%s\t%s%u\n", d->d_name, (unsigned)ed, e->d_name, slight(e->d_name) ? "0:" : "", (unsigned)size);
        }
        if (one) closedir(one);
        note(listed, d->d_name, ed, sum);
        /* an erased history has nothing left to list, but that is news as well */
        if (ok && ed) {
            if (n > SHARE_PIECE - 128) { ok = say(s, ANSWERS, n); n = 0; }
            n += (size_t)snprintf((char *)s->buf + n, 128, "%s\t%u\t\t0\n", d->d_name, (unsigned)ed);
        }
    }
    if (all) closedir(all);
    if (ok && n) ok = say(s, ANSWERS, n);
    return ok && say(s, ANSWERS, 0);
}
static bool give(share_t *s, const char *root, char **f)
{
    char p[300], b[40];
    uint32_t from = (uint32_t)strtoul(f[3], NULL, 10), sum;
    const bool good = good_device(f[1]) && good_file(f[2]);
    if (good) snprintf(p, sizeof p, "%s/Sync/%s/%s", root, f[1], f[2]);
    const uint32_t theirs = (uint32_t)strtoul(f[4], NULL, 16), size = good ? size_of(p) : 0;
    if (from > size || !good || !check(p, from, &sum) || sum != theirs) from = 0;               /* theirs isn't the beginning of this one */
    FILE *in = size ? fopen(p, "rb") : NULL;
    const uint32_t end = in && fseek(in, (long)from, SEEK_SET) == 0 ? size : from;
    snprintf(b, sizeof b, "%u\t%u", (unsigned)from, (unsigned)end);
    bool ok = says(s, ANSWERS, b);
    for (uint32_t at = from; ok && at < end;) {                          /* what is added meanwhile comes next time */
        const size_t n = end - at < SHARE_PIECE ? end - at : SHARE_PIECE;
        ok = fread(s->buf, 1, n, in) == n && say(s, ANSWERS, n);
        at += (uint32_t)n;
    }
    if (in) fclose(in);
    return ok;
}

/* a cover or lyrics: how much and its sum, and then the thing itself if the other still wants it */
static bool give_extra(share_t *s, char **f, int n)
{
    extras_want_t w = { .words = !strcmp(f[0], "words") };
    snprintf(w.track, sizeof w.track, "%s", f[1]);
    w.timed = n > 2 && f[2][0] == '1';
    w.ms = n > 3 ? (uint32_t)strtoul(f[3], NULL, 10) : 0;
    size_t len = 0;
    uint8_t *b = extras_give(&w, &len);
    char line[48];
    snprintf(line, sizeof line, "%u\t%016llx", b ? (unsigned)len : 0, b ? (unsigned long long)extras_sum(b, len, 0) : 0);
    bool ok = says(s, ANSWERS, line);
    if (ok && b) ok = hear(s, 0) == SHARE_OK;
    if (ok && b && !strcmp((char *)s->buf, "send")) for (size_t at = 0; ok && at < len;) {
        const size_t k = len - at < SHARE_PIECE ? len - at : SHARE_PIECE;
        memcpy(s->buf, b + at, k);
        ok = say(s, ANSWERS, k);
        at += k;
    }
    free(b);
    return ok;
}

static bool give_knows(share_t *s)
{
    const share_knows_t *k = s->io.knows;
    char l[160];
    size_t n = 0;
    bool ok = true;
    for (int i = 0; ok && k && k->line(k->arg, i, l, sizeof l); i++) {
        if (n > SHARE_PIECE - sizeof l - 1) { ok = say(s, ANSWERS, n); n = 0; }
        n += (size_t)snprintf((char *)s->buf + n, sizeof l + 1, "%s\n", l);
    }
    if (ok && n) ok = say(s, ANSWERS, n);
    return ok && say(s, ANSWERS, 0);
}

static share_end_t answer(share_t *s, const char *root, const char *me, bool *news, listed_t *listed, char who[NAME]);
share_end_t share_answer(share_t *s, const share_io_t *io, const uint8_t key[SEAL_KEY], const char *root, const char *me, bool *news)
{
    *news = false;
    uint8_t hello[20], mine[16], k[SEAL_KEY];
    s->io = *io;
    s->in = s->out = 0;
    if (!io->read(io->arg, hello, sizeof hello)) return SHARE_BROKE_OFF;
    if (memcmp(hello, "TDG1", 4)) return SHARE_STRANGER;      /* version 1, which the App Store has: docs/SYNC.md, "The protocol is fixed". A newer one goes on answering it */
    io->random(mine, sizeof mine);
    seal_derive(k, key, hello + 4);
    seal_derive(s->key, k, mine);
    if (!io->write(io->arg, mine, sizeof mine)) return SHARE_BROKE_OFF;
    listed_t l = { 0 };
    char who[NAME] = "";
    const share_end_t e = answer(s, root, me, news, &l, who);
    if (e == SHARE_OK && io->knows && who[0]) for (int i = 0; i < l.n; i++) io->knows->has(io->knows->arg, who, l.e[i].of, l.e[i].edition, l.e[i].size, false);
    free(l.e);
    return e;
}
static share_end_t answer(share_t *s, const char *root, const char *me, bool *news, listed_t *listed, char who[NAME])
{
    for (bool known = false;;) {
        const share_end_t e = hear(s, 0);
        if (e != SHARE_OK) return e;
        char *f[5], line[128];
        if (s->n >= sizeof line) return SHARE_STRANGER;
        memcpy(line, s->buf, s->n + 1);
        const int n = fields(line, f, 5);
        bool ok;
        if (!known) { if (strcmp(f[0], "hello")) return SHARE_STRANGER; known = true; *news = n > 2 && !strcmp(f[2], "news"); if (n > 1 && good_device(f[1])) snprintf(who, NAME, "%s", f[1]); ok = says(s, ANSWERS, me); }
        else if (!strcmp(f[0], "list")) ok = list(s, root, listed);
        else if (!strcmp(f[0], "knows")) ok = give_knows(s);
        else if (!strcmp(f[0], "get") && n == 5) ok = give(s, root, f);
        else if ((!strcmp(f[0], "art") || !strcmp(f[0], "cover") || !strcmp(f[0], "words")) && n > 1) ok = give_extra(s, f, n);
        else if (!strcmp(f[0], "time")) { char t[64] = ""; if (s->io.now) s->io.now(t, sizeof t); ok = says(s, ANSWERS, t); }
        else if (!strcmp(f[0], "bye")) return SHARE_OK;
        else ok = says(s, ANSWERS, "?");                                  /* from a newer Tape Deck */
        if (!ok) return SHARE_BROKE_OFF;
    }
}

/* ---- the one that asks ---- */
static bool set_edition(const char *root, const char *dev, uint32_t ed)
{
    char p[260], tmp[270];
    snprintf(p, sizeof p, "%s/Sync/%s/edition.txt", root, dev);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fprintf(f, "%u\n", (unsigned)ed) > 0;
    ok = fclose(f) == 0 && ok;
    remove(p);
    return ok && rename(tmp, p) == 0;
}
/* a newer edition: what there is of the older one goes. The number is written last, or a power cut would leave old files under it */
static bool start_anew(const char *root, const char *dev, uint32_t ed)
{
    char p[300];
    bool ok = true;
    for (bool again = true; ok && again;) {                              /* deleting while listing may skip some */
        again = false;
        snprintf(p, sizeof p, "%s/Sync/%s", root, dev);
        DIR *d = opendir(p);
        for (struct dirent *e; d && (e = readdir(d));) {
            if (!good_file(e->d_name) || heavy(e->d_name)) continue;
            snprintf(p, sizeof p, "%s/Sync/%s/%s", root, dev, e->d_name);
            if (remove(p) == 0) again = true; else ok = false;
        }
        if (d) closedir(d);
    }
    return ok && set_edition(root, dev, ed);
}
static share_end_t take(share_t *s, const char *root, const char *dev, const char *name, share_got_t *got)
{
    char p[300], b[128];
    snprintf(p, sizeof p, "%s/Sync/%s/%s", root, dev, name);
    const uint32_t have = size_of(p);
    uint32_t sum;
    if (!check(p, have, &sum)) sum = 0;
    snprintf(b, sizeof b, "get\t%s\t%s\t%u\t%08x", dev, name, (unsigned)have, (unsigned)sum);
    if (!says(s, 0, b)) return SHARE_BROKE_OFF;
    share_end_t e = hear(s, ANSWERS);
    if (e != SHARE_OK) return e;
    char *f[2];
    if (fields((char *)s->buf, f, 2) != 2) return SHARE_STRANGER;
    uint32_t at = (uint32_t)strtoul(f[0], NULL, 10);
    const uint32_t end = (uint32_t)strtoul(f[1], NULL, 10);
    if (at > end || (at != have && at)) return SHARE_STRANGER;
    if (at == end) return SHARE_OK;
    FILE *out = fopen(p, at ? "ab" : "wb");
    bool card = out != NULL;
    while (at < end && (e = hear(s, ANSWERS)) == SHARE_OK) {             /* what has come is the beginning of the file: it goes on from there next time */
        if (!s->n || s->n > end - at) { e = SHARE_STRANGER; break; }
        if (card && fwrite(s->buf, 1, s->n, out) != s->n) card = false;
        if (!card) break;
        at += (uint32_t)s->n;
        *(heavy(name) ? &got->sounds : &got->bytes) += (uint32_t)s->n;
    }
    if (out && fclose(out)) card = false;
    if (!card) return SHARE_CARD;
    if (e == SHARE_OK) got->files++;
    return e;
}
/* The other's list: in s->list, or in the file f if that is too small for it */
typedef struct { share_t *s; size_t n, at; FILE *f; char tmp[260]; } list_t;
static bool list_add(list_t *l, const void *p, size_t n)
{
    if (!l->f && n <= sizeof l->s->list - l->n) { memcpy(l->s->list + l->n, p, n); l->n += n; return true; }
    if (!l->f && (!(l->f = fopen(l->tmp, "w+b")) || fwrite(l->s->list, 1, l->n, l->f) != l->n)) return false;
    return fwrite(p, 1, n, l->f) == n;
}
static void list_first(list_t *l) { l->at = 0; if (l->f) rewind(l->f); }
static bool list_line(list_t *l, char *out, size_t cap)                   /* as fgets() */
{
    if (l->f) return fgets(out, (int)cap, l->f) != NULL;
    size_t k = 0;
    while (l->at < l->n && k < cap - 1) if ((out[k++] = l->s->list[l->at++]) == '\n') break;
    out[k] = 0;
    return k > 0;
}
static void list_gone(list_t *l) { if (l->f) { fclose(l->f); remove(l->tmp); } }

/* what the list says that the other has more of */
static share_end_t take_files(share_t *s, list_t *f, const char *root, const char *me, bool heavies, share_got_t *got)
{
    share_end_t e = SHARE_OK;
    char line[160];
    list_first(f);
    while (e == SHARE_OK && list_line(f, line, sizeof line)) {
        char *w[4], p[300];
        line[strcspn(line, "\n")] = 0;
        if (fields(line, w, 4) != 4 || !good_device(w[0]) || !strcmp(w[0], me) || (w[2][0] && !good_file(w[2])) || heavy(w[2]) != heavies) continue;
        const uint32_t ed = (uint32_t)strtoul(w[1], NULL, 10), size = (uint32_t)strtoul(w[3] + (slight(w[2]) && !strncmp(w[3], "0:", 2) ? 2 : 0), NULL, 10), mine = edition(root, w[0]);
        if (ed < mine) continue;                                          /* the other hasn't heard yet */
        snprintf(p, sizeof p, "%s/Sync/%s", root, w[0]);
        mkdir(p, 0775);
        if (ed > mine && !start_anew(root, w[0], ed)) { e = SHARE_CARD; break; }
        if (!w[2][0] || (!heavies && size > LIST_MOST)) continue;
        snprintf(p, sizeof p, "%s/Sync/%s/%s", root, w[0], w[2]);
        if (size > size_of(p)) e = take(s, root, w[0], w[2], got);
    }
    return e;
}

#define EXTRAS     100                      /* so many at a time */
#define EXTRA_MOST (1024 * 1024)
static share_end_t take_extra(share_t *s, const extras_want_t *w, share_got_t *got, bool *older)
{
    char line[80], *f[2];
    if (w->words) snprintf(line, sizeof line, "words\t%s\t%d\t%u", w->track, w->timed, (unsigned)w->ms);
    else snprintf(line, sizeof line, "art\t%s", w->track);         /* "cover" was the word while a folder's picture went for all albums in it: one that only knows that isn't asked */
    if (!says(s, 0, line)) return SHARE_BROKE_OFF;
    share_end_t e = hear(s, ANSWERS);
    if (e != SHARE_OK) return e;
    if (!strcmp((char *)s->buf, "?")) { *older = true; return SHARE_OK; }
    if (fields((char *)s->buf, f, 2) != 2) return SHARE_STRANGER;
    const uint32_t size = (uint32_t)strtoul(f[0], NULL, 10);
    const uint64_t sum = strtoull(f[1], NULL, 16);
    if (!size) return SHARE_OK;                                          /* it has none either */
    const bool skip = size > EXTRA_MOST || extras_same(w, sum);
    if (!says(s, 0, skip ? "skip" : "send")) return SHARE_BROKE_OFF;
    if (skip) { if (size <= EXTRA_MOST) got->extras++; return SHARE_OK; }
    FILE *out = extras_part();
    bool card = out != NULL;
    for (uint32_t at = 0; at < size; at += (uint32_t)s->n) {
        if ((e = hear(s, ANSWERS)) == SHARE_OK && (!s->n || s->n > size - at)) e = SHARE_STRANGER;
        if (e != SHARE_OK) break;
        if (card && fwrite(s->buf, 1, s->n, out) != s->n) card = false;
    }
    if (out && fclose(out)) card = false;
    if (extras_took(w, sum, e == SHARE_OK && card)) got->extras++;
    return e == SHARE_OK && !card ? SHARE_CARD : e;
}
static share_end_t take_extras(share_t *s, const char *peer, share_got_t *got)
{
    extras_want_t w;
    share_end_t e = SHARE_OK;
    int r = 0;
    bool older = false;                                                  /* a Tape Deck that doesn't know of this yet: asked again next time */
    for (int i = 0; e == SHARE_OK && !older && i < EXTRAS && (r = extras_next(peer, &w)); i++) {
        if (r > 0) { e = take_extra(s, &w, got, &older); continue; }
        if (!says(s, 0, "wait")) e = SHARE_BROKE_OFF;                    /* the answer is a "?", and that will do */
        else e = hear(s, ANSWERS);
    }
    extras_stop(e == SHARE_OK && !older);
    got->more = e == SHARE_OK && !older && r;
    return e;
}

static share_end_t take_time(share_t *s)
{
    char *f[2];
    if (!says(s, 0, "time")) return SHARE_BROKE_OFF;
    const share_end_t e = hear(s, ANSWERS);
    if (e == SHARE_OK && s->n < 64 && fields((char *)s->buf, f, 2) == 2) s->io.told(strtoll(f[0], NULL, 10), f[1]);       /* an older one says "?" */
    return e;
}

/* what the other knows of the others. An older one says "?" */
static share_end_t take_knows(share_t *s, const char *peer)
{
    const share_knows_t *k = s->io.knows;
    if (!says(s, 0, "knows")) return SHARE_BROKE_OFF;
    share_end_t e;
    while ((e = hear(s, ANSWERS)) == SHARE_OK && s->n && strcmp((char *)s->buf, "?"))
        for (char *l = (char *)s->buf, *end; *l && (end = strchr(l, '\n')); l = end + 1) { *end = 0; k->heard(k->arg, l, peer); }
    return e;
}
/* its list, as one number for each device */
static void take_list(share_t *s, list_t *f, const char *peer)
{
    const share_knows_t *k = s->io.knows;
    char line[160], of[NAME] = "";
    uint32_t ed = 0, sum = 0;
    list_first(f);
    k->begin(k->arg, peer);
    for (bool more = true; more;) {
        char *w[4] = { "" };
        more = list_line(f, line, sizeof line);
        if (more && (fields(line, w, 4) != 4 || !good_device(w[0]))) continue;
        if (!more || strcmp(w[0], of)) {
            if (of[0]) k->has(k->arg, peer, of, ed, sum, true);
            if (!more) break;
            snprintf(of, sizeof of, "%s", w[0]);
            sum = 0;
        }
        ed = (uint32_t)strtoul(w[1], NULL, 10);
        if (!heavy(w[2])) sum += (uint32_t)strtoul(w[3], NULL, 10);
    }
}

share_end_t share_ask(share_t *s, const share_io_t *io, const uint8_t key[SEAL_KEY], const char *root, const char *me, bool news, share_got_t *got)
{
    uint8_t hello[20] = "TDG1", theirs[16], k[SEAL_KEY];
    char line[160];
    memset(got, 0, sizeof *got);
    s->io = *io;
    s->in = s->out = 0;
    io->random(hello + 4, 16);
    if (!io->write(io->arg, hello, sizeof hello) || !io->read(io->arg, theirs, sizeof theirs)) return SHARE_BROKE_OFF;
    seal_derive(k, key, hello + 4);
    seal_derive(s->key, k, theirs);
    snprintf(line, sizeof line, "hello\t%s%s", me, news ? "\tnews" : "");
    share_end_t e;
    if (!says(s, 0, line) || !says(s, 0, "list")) return SHARE_BROKE_OFF;
    if ((e = hear(s, ANSWERS)) != SHARE_OK) return e;
    char peer[NAME] = "";
    if (good_device((char *)s->buf)) snprintf(peer, sizeof peer, "%s", (char *)s->buf);

    list_t l = { .s = s }, *f = &l;
    snprintf(l.tmp, sizeof l.tmp, "%s/Sync/.list.tmp", root);
    bool card = true;
    while ((e = hear(s, ANSWERS)) == SHARE_OK && s->n) if (card && !list_add(f, s->buf, s->n)) card = false;
    if (e == SHARE_OK && io->told) e = take_time(s);                      /* before anything is dated by it */
    if (!card || (l.f && fflush(l.f))) e = e == SHARE_OK ? SHARE_CARD : e;
    if (e == SHARE_OK && io->knows && peer[0]) take_list(s, f, peer);
    if (e == SHARE_OK) e = take_files(s, f, root, me, false, got);
    if (e == SHARE_OK && peer[0] && io->knows) e = take_knows(s, peer);
    if (e == SHARE_OK && peer[0]) e = take_extras(s, peer, got);
    if (e == SHARE_OK) e = take_files(s, f, root, me, true, got);
    list_gone(f);
    if (e == SHARE_OK) says(s, 0, "bye");
    return e;
}
