#include "lib/last_of.h"
#include "lib/tapes.h"
#include "lib/device.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "songid/song_id.h"
#include "rec/rec_files.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STAMP  "#TAPEDECK:"                  /* ID, version, sum of the songs, and the file's name when that was written */
#define LINE   512
#define TEXT   300                           /* "Artist - Title" */
#define DEVS   32
#define NAME   40                            /* of a device */
#define PATH   300
#define LATER_MS 11000                       /* the same song may be so much longer or shorter in another file */
#define EPOCH_2025 1735689600

typedef struct { char k; bool old, settled; uint8_t dev; uint32_t time, at; uint64_t tape, ver, from, songs; } rec_t;    /* k: Tape, Gone, Kept; at: where in the file */
typedef struct { uint64_t tape, ver, songs; char given[64]; } stamp_t;
typedef struct { char name[64]; stamp_t s; uint64_t songs; bool busy, fill, off; } local_t;    /* s.tape 0: it has none */
typedef struct { uint64_t tape, ver; } here_t;
typedef struct { int secs; bool any; char text[TEXT], track[SONG_ID_TEXT], path[LINE]; } entry_t;
typedef struct { FILE *f; char line[LINE]; bool again; stamp_t s; } reader_t;
typedef struct { char no[8], origin[NAME], label[64]; uint32_t n; } head_t;
typedef struct {
    char     dev[DEVS][NAME];
    int      ndev, me;
    rec_t   *r;
    uint32_t n, cap;
    local_t *l;
    uint32_t nl, capl;
    here_t  *here;
    uint32_t nhere;
    bool     odd;                            /* there is a file with too long a name: a tape that is missing may be that one */
    bool     changed, sick;                  /* sick: no memory, or the card won't: nothing more is decided on that ground */
    entry_t  e;
    reader_t in;
    char     line[LINE + 64], p[PATH], q[PATH + 8], lib[LIB_PATH_MAX];
} work_t;

static char s_root[128], s_dir[160];
static _Atomic uint32_t s_own;
static uint64_t s_seen;                      /* what everything looked like when there was nothing to do */

uint32_t tapes_own(void) { return s_own; }
/* A file of 4 GB of whatever was on the card, as a fault of January 2027 made it (lib/last_of.h): it goes, and the others throw away what they have
 * of it. The tapes themselves are in their own files, and are written down anew */
static void mend(void)
{
    char dir[240], p[PATH], b[6] = "";
    if (!device_dir(s_root, dir, sizeof dir) || snprintf(p, sizeof p, "%s/tapes.tsv", dir) >= PATH) return;
    FILE *f = fopen(p, "rb");
    if (!f) return;
    const bool any = fread(b, 1, 5, f) > 0;
    fclose(f);
    if (any && strcmp(b, "tape\t") && strcmp(b, "gone\t") && strcmp(b, "kept\t") && device_next_edition(dir)) remove(p);
}
void tapes_init(const char *root, const char *dir)
{
    snprintf(s_root, sizeof s_root, "%s", root);
    snprintf(s_dir, sizeof s_dir, "%s", dir);
    s_seen = 0;
    mend();
}

/* ---- small things ---- */
static uint64_t sum(uint64_t h, const char *s) { return rf_fnv1a64(h, s, strlen(s) + 1); }
static uint64_t not0(uint64_t h) { return h ? h : 1; }
/* no line breaks and tabs; cut between letters */
static void clean(char *out, size_t cap, const char *in)
{
    size_t n = 0;
    for (; *in && n + 1 < cap; in++) out[n++] = (uint8_t)*in < ' ' ? ' ' : *in;
    if (*in) { while (n && ((uint8_t)*in & 0xC0) == 0x80) { in--; n--; } }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}
static bool finish(FILE *f) { const bool ok = fflush(f) == 0 && !ferror(f) && fsync(fileno(f)) == 0; return fclose(f) == 0 && ok; }
static bool sync_file(work_t *w, int dev, char p[PATH]) { return snprintf(p, PATH, "%s/Sync/%s/tapes.tsv", s_root, w->dev[dev]) < PATH; }
static bool tape_file(char p[PATH], const char *name) { return snprintf(p, PATH, "%s/%s.m3u8", s_dir, name) < PATH; }
/* "iphone-91bc": "iPhone" */
static void device_kind(char *out, size_t cap, const char *dev)
{
    const char *dash = strrchr(dev, '-');
    snprintf(out, cap, "%.*s", dash ? (int)(dash - dev) : (int)strlen(dev), dev);
    if (!strcmp(out, "iphone")) memcpy(out, "iPhone", 6);
    else if (!strcmp(out, "ipad")) memcpy(out, "iPad", 4);
    else if (out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 32);
}
static int fields(char *l, char **f, int most)
{
    int n = 0;
    l[strcspn(l, "\r\n")] = 0;
    while (l && n < most) { f[n++] = l; if (n < most && (l = strchr(l, '\t'))) *l++ = 0; else l = NULL; }
    return n;
}

/* ---- a tape's file, a song at a time ---- */
static bool next(reader_t *r, entry_t *e)
{
    memset(e, 0, sizeof *e);
    e->secs = -1;
    bool any = false;
    while (r->again || fgets(r->line, sizeof r->line, r->f)) {
        r->again = false;
        char *s = r->line;
        if (!strncmp(s, "\xEF\xBB\xBF", 3)) s += 3;
        s[strcspn(s, "\r\n")] = 0;
        if (!strncmp(s, STAMP, sizeof STAMP - 1)) {
            unsigned long long t, v, h;
            int at = 0;
            if (sscanf(s + sizeof STAMP - 1, "%llx %llx %llx %n", &t, &v, &h, &at) == 3 && at) {
                r->s = (stamp_t){ .tape = t, .ver = v, .songs = h };
                snprintf(r->s.given, sizeof r->s.given, "%s", s + sizeof STAMP - 1 + at);
            }
        } else if (!strncmp(s, "#EXTINF:", 8)) {
            if (any) { r->again = true; return true; }
            const char *c = strchr(s, ',');
            e->secs = atoi(s + 8);
            clean(e->text, sizeof e->text, c ? c + 1 : "");
            any = true;
        } else if (!strncmp(s, PLAYLIST_SONG, sizeof PLAYLIST_SONG - 1)) {
            if (e->track[0]) { r->again = true; return true; }
            song_id_t id;
            if (!song_id_read(&id, s + sizeof PLAYLIST_SONG - 1)) continue;
            song_id_text(&id, e->track);
            any = true;
        } else if (*s && *s != '#') {
            snprintf(e->path, sizeof e->path, "%s", s);
            if (!e->text[0]) {                                   /* from another program: the file's name will do */
                const char *b = strrchr(s, '/'), *dot = strrchr(b ? b : s, '.');
                b = b ? b + 1 : s;
                char t[LINE];
                snprintf(t, sizeof t, "%.*s", dot && dot > b ? (int)(dot - b) : (int)strlen(b), b);
                clean(e->text, sizeof e->text, t);
            }
            return true;
        }
    }
    return any;
}
static bool open_tape(reader_t *r, const char *name)
{
    char p[PATH];
    memset(r, 0, sizeof *r);
    return tape_file(p, name) && (r->f = fopen(p, "rb"));
}

/* ---- which song, and where its file is ---- */
static uint32_t find(const entry_t *e)
{
    uint32_t id = e->track[0] ? library_find_track(e->track) : LIB_NONE;
    /* another device's tags or length may have given it another ID */
    for (const char *d = strstr(e->text, " - "); id == LIB_NONE && d && d[3] && e->secs > 0; d = strstr(d + 1, " - ")) {
        char artist[TEXT];
        snprintf(artist, sizeof artist, "%.*s", (int)(d - e->text), e->text);
        id = library_find_song(artist, d + 3);
        lib_track_t *t = id != LIB_NONE ? malloc(sizeof *t) : NULL;
        const uint32_t ms = (uint32_t)e->secs * 1000;
        if (!t || !library_get(id, t) || t->duration_ms > ms + LATER_MS || ms > t->duration_ms + LATER_MS) id = LIB_NONE;
        free(t);
    }
    return id;
}
/* writes in what this device knows. true: there was something */
static bool fill(work_t *w, entry_t *e)
{
    bool did = false;
    char file[FILE_ID_TEXT];
    if (e->path[0] && !e->track[0] && playlist_resolve(w->q, sizeof w->q, s_dir, e->path)) {
        library_ids(w->q, e->track, file);
        did = e->track[0];
    }
    const uint32_t id = e->path[0] ? LIB_NONE : find(e);
    if (id == LIB_NONE || library_lent(id)) return did;            /* another deck's: it stays a song without a file here */
    const char *p = library_path(id, w->lib), *slash = strrchr(s_dir, '/');
    const size_t up = slash ? (size_t)(slash - s_dir) : 0;
    if (!*p) return did;
    if (library_served(id)) snprintf(e->path, sizeof e->path, "%s#%08lx", p, (unsigned long)library_served_by(id));
    else if (!strncmp(p, s_dir, up) && p[up] == '/') snprintf(e->path, sizeof e->path, "..%s", p + up);
    else snprintf(e->path, sizeof e->path, "%s", p);
    return true;
}

/* ---- what the devices have written down ---- */
static int cmp_rec(const void *pa, const void *pb)
{
    const rec_t *a = pa, *b = pb;
    if (a->tape != b->tape) return a->tape < b->tape ? -1 : 1;
    if (a->ver != b->ver) return a->ver < b->ver ? -1 : 1;
    if (a->k != b->k) return a->k < b->k ? 1 : -1;               /* T, K, G */
    return a->dev != b->dev ? (int)a->dev - (int)b->dev : a->at < b->at ? -1 : a->at > b->at;
}
/* the first with this version, or NULL */
static rec_t *rec(const work_t *w, uint64_t tape, uint64_t ver)
{
    uint32_t lo = 0, hi = w->n;
    while (lo < hi) {
        const uint32_t m = (lo + hi) / 2;
        if (w->r[m].tape < tape || (w->r[m].tape == tape && w->r[m].ver < ver)) lo = m + 1; else hi = m;
    }
    return lo < w->n && w->r[lo].tape == tape && (!ver || w->r[lo].ver == ver) ? &w->r[lo] : NULL;       /* ver 0: any of the tape */
}
static bool put_rec(work_t *w, rec_t r)
{
    if (w->n == w->cap) {
        rec_t *t = realloc(w->r, (w->cap ? w->cap * 2 : 64) * sizeof *t);
        if (!t) { w->sick = true; return false; }
        w->r = t;
        w->cap = w->cap ? w->cap * 2 : 64;
    }
    w->r[w->n++] = r;
    return true;
}
static void in_order(work_t *w)
{
    if (w->n) qsort(w->r, w->n, sizeof *w->r, cmp_rec);
    for (uint32_t i = 0; i < w->n; i++) {
        const rec_t *r = &w->r[i];
        const uint64_t v = r->k == 'K' ? r->ver : r->from;
        for (rec_t *o = v ? rec(w, r->tape, v) : NULL; o && o < w->r + w->n && o->tape == r->tape && o->ver == v; o++)
            if (r->k == 'K') o->settled = true; else o->old = true;
    }
}
static bool alive(const rec_t *r) { return r->k == 'T' && !r->old && !r->settled; }
static bool later(const rec_t *a, const rec_t *b) { return a->time != b->time ? a->time > b->time : a->ver > b->ver; }
/* the version that counts, NULL: the tape is gone, or nothing is known of it */
static const rec_t *now_of(const work_t *w, uint64_t tape)
{
    const rec_t *best = NULL;
    for (const rec_t *r = rec(w, tape, 0); r && r < w->r + w->n && r->tape == tape; r++) if (alive(r) && (!best || later(r, best))) best = r;
    return best;
}
static uint32_t time_for(const work_t *w, uint64_t tape)         /* later than all that is known */
{
    const time_t t = time(NULL);
    const bool clock = t >= EPOCH_2025;
    uint32_t last = clock ? (uint32_t)t : 0;
    for (uint32_t i = 0; i < w->n; i++) if ((!clock || w->r[i].tape == tape) && w->r[i].time >= last) last = w->r[i].time + 1;
    return last;
}

static void read_dev(work_t *w, int dev)
{
    if (!sync_file(w, dev, w->p)) return;
    FILE *f = fopen(w->p, "rb");
    if (!f) return;
    rec_t r = { 0 };
    uint32_t left = 0, at = 0;
    while (fgets(w->line, sizeof w->line, f)) {
        const size_t len = strlen(w->line);
        const uint32_t from = at;
        at += (uint32_t)len;
        if (!len || w->line[len - 1] != '\n') { left = 0; continue; }             /* torn off, or still to come */
        if (left && !strncmp(w->line, "song\t", 5)) { if (!--left) put_rec(w, r); continue; }
        left = 0;                                                               /* if songs were missing, this version never was */
        char *v[10];
        const int n = fields(w->line, v, 10);
        r = (rec_t){ .k = (char)(v[0][0] - 32), .dev = (uint8_t)dev, .at = from };
        const bool tape = !strcmp(v[0], "tape") && n == 10, gone = !strcmp(v[0], "gone") && n == 5, kept = !strcmp(v[0], "kept") && n == 3;
        if (!tape && !gone && !kept) continue;
        r.tape = strtoull(v[1], NULL, 16);
        r.ver = strtoull(v[2], NULL, 16);
        if (!r.tape || !r.ver) continue;
        if (!kept) { r.from = strtoull(v[3], NULL, 16); r.time = (uint32_t)strtoul(v[4], NULL, 10); }
        if (tape) { left = (uint32_t)strtoul(v[5], NULL, 10); r.songs = strtoull(v[8], NULL, 16); }
        if (!left) put_rec(w, r);
    }
    fclose(f);
}
/* the head of a T, with the file standing at its first song. NULL: it can't be read */
static FILE *open_rec(work_t *w, const rec_t *r, head_t *h)
{
    memset(h, 0, sizeof *h);
    FILE *f = sync_file(w, r->dev, w->p) ? fopen(w->p, "rb") : NULL;
    char *v[10];
    if (f && fseek(f, (long)r->at, SEEK_SET) == 0 && fgets(w->line, sizeof w->line, f) && fields(w->line, v, 10) == 10) {
        h->n = (uint32_t)strtoul(v[5], NULL, 10);
        if (strspn(v[6], "0123456789") == strlen(v[6])) snprintf(h->no, sizeof h->no, "%s", v[6]);
        snprintf(h->origin, sizeof h->origin, "%s", v[7]);
        clean(h->label, sizeof h->label, v[9]);
        return f;
    }
    if (f) fclose(f);
    return NULL;
}
static bool next_song(work_t *w, FILE *f, entry_t *e)
{
    char *v[4];
    memset(e, 0, sizeof *e);
    if (!fgets(w->line, sizeof w->line, f) || fields(w->line, v, 4) != 4 || strcmp(v[0], "song")) return false;
    song_id_t id;
    if (song_id_read(&id, v[1])) song_id_text(&id, e->track);
    e->secs = atoi(v[2]);
    clean(e->text, sizeof e->text, v[3]);
    return true;
}

/* ---- writing down ---- */
static FILE *open_own(work_t *w, uint32_t *at)
{
    if (!sync_file(w, w->me, w->p)) return NULL;
    FILE *f = fopen(w->p, "ab+");
    if (!f) return NULL;
    const int c = last_of(f);                                                  /* a line torn off by a power cut is closed first */
    if (c != EOF && c != '\n') fputc('\n', f);
    fseek(f, 0, SEEK_END);
    *at = (uint32_t)ftell(f);
    return f;
}
static bool wrote(work_t *w, FILE *f, rec_t r)
{
    if (!finish(f)) { w->sick = true; return false; }
    s_own++;
    r.dev = (uint8_t)w->me;
    return put_rec(w, r);
}
static void put_head(FILE *f, const rec_t *r, const head_t *h)
{
    fprintf(f, "tape\t%016llx\t%016llx\t%016llx\t%u\t%u\t%s\t%s\t%016llx\t%s\n", (unsigned long long)r->tape, (unsigned long long)r->ver, (unsigned long long)r->from,
            (unsigned)r->time, (unsigned)h->n, h->no, h->origin, (unsigned long long)r->songs, h->label);
}
static void put_song(FILE *f, const entry_t *e) { fprintf(f, "song\t%s\t%d\t%s\n", e->track[0] ? e->track : "-", e->secs, e->text); }
static bool put_line(work_t *w, char k, uint64_t tape, uint64_t ver, uint64_t from)
{
    rec_t r = { .k = k, .tape = tape, .ver = ver, .from = from };
    if (k == 'G') r.time = time_for(w, tape);
    FILE *f = open_own(w, &r.at);
    if (!f) { w->sick = true; return false; }
    if (k == 'G') fprintf(f, "gone\t%016llx\t%016llx\t%016llx\t%u\n", (unsigned long long)tape, (unsigned long long)ver, (unsigned long long)from, (unsigned)r.time);
    else fprintf(f, "kept\t%016llx\t%016llx\n", (unsigned long long)tape, (unsigned long long)ver);
    return wrote(w, f, r);
}
/* a version made of another's songs */
static bool put_copy(work_t *w, const rec_t *of, rec_t r, const head_t *as)
{
    head_t h, to = *as;
    FILE *in = open_rec(w, of, &h);
    if (!in) return false;
    r.k = 'T';
    r.songs = of->songs;
    to.n = h.n;
    FILE *f = open_own(w, &r.at);                                              /* w->p is another file's from here on */
    bool ok = f != NULL;
    if (f) put_head(f, &r, &to);
    for (uint32_t i = 0; i < h.n && ok; i++) if ((ok = next_song(w, in, &w->e))) put_song(f, &w->e);
    fclose(in);
    if (!f) { w->sick = true; return false; }
    return ok ? wrote(w, f, r) : (finish(f), false);                           /* without all its songs it never was */
}

/* ---- the files here ---- */
static bool sum_up(work_t *w, const char *name, stamp_t *s, uint64_t *songs, uint32_t *n, bool *fills)
{
    if (!open_tape(&w->in, name)) return false;
    *songs = RF_FNV64_INIT;
    *n = 0;
    while (next(&w->in, &w->e)) {
        *songs = sum(*songs, w->e.text);
        ++*n;
        if (fills && !*fills) *fills = fill(w, &w->e);
    }
    *songs = not0(*songs);
    *s = w->in.s;
    fclose(w->in.f);
    return true;
}
/* Writes the tape anew, from its own file, or from a version. Lock held. to: its new name; from: the one it has, "" if it isn't here */
static bool write_tape(work_t *w, const char *from, const char *to, const rec_t *r, uint64_t tape, uint64_t ver, uint64_t songs)
{
    head_t h = { .n = UINT32_MAX };
    char path[PATH], tmp[PATH + 8];
    if (!tape_file(path, to)) return false;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *in = NULL, *o;
    if (r ? !(in = open_rec(w, r, &h)) : !open_tape(&w->in, from)) return false;
    if (!(o = fopen(tmp, "wb"))) { fclose(r ? in : w->in.f); w->sick = true; return false; }
    fprintf(o, "#EXTM3U\n" STAMP "%016llx %016llx %016llx %s\n", (unsigned long long)tape, (unsigned long long)ver, (unsigned long long)songs, to);
    uint32_t n = 0;
    while (n < h.n && (r ? next_song(w, in, &w->e) : next(&w->in, &w->e))) {
        n++;
        fill(w, &w->e);
        fprintf(o, "#EXTINF:%d,%s\n", w->e.secs, w->e.text);
        if (w->e.track[0]) fprintf(o, PLAYLIST_SONG "%s\n", w->e.track);
        if (w->e.path[0]) fprintf(o, "%s\n", w->e.path);
    }
    fclose(r ? in : w->in.f);
    if (!finish(o) || (r && n < h.n)) { remove(tmp); w->sick = true; return false; }
    if (from[0] && tape_file(w->p, from)) remove(w->p);                         /* the card doesn't put one file in the place of another */
    if (rename(tmp, path) == 0) return true;
    w->sick = true;                                                            /* rf_playlists_repair puts it in place */
    return false;
}
static local_t *local(work_t *w, uint64_t tape)
{
    for (uint32_t i = 0; i < w->nl; i++) if (!w->l[i].off && w->l[i].s.tape == tape) return &w->l[i];
    return NULL;
}
static bool was_here(const work_t *w, uint64_t tape) { for (uint32_t i = 0; i < w->nhere; i++) if (w->here[i].tape == tape) return true; return false; }

/* what a file's name says, with what is known of the tape */
static void name_says(work_t *w, const char *name, const stamp_t *s, head_t *h)
{
    const rec_t *r = s->tape ? rec(w, s->tape, s->ver) : NULL;
    const char *me = w->dev[w->me];
    const size_t k = playlist_number(name);
    FILE *f = r && r->k == 'T' ? open_rec(w, r, h) : NULL;
    if (f) fclose(f);
    else { memset(h, 0, sizeof *h); snprintf(h->origin, sizeof h->origin, "%s", me); }
    if (f && !strcmp(name, s->given)) return;
    if (k && !strcmp(h->origin, me)) {
        if (!h->no[0] && k - 5 < sizeof h->no) snprintf(h->no, sizeof h->no, "%.*s", (int)(k - 5), name + 5);
        snprintf(h->label, sizeof h->label, "%s", name[k] ? name + k + 1 : "");
    } else snprintf(h->label, sizeof h->label, "%s", name);
}
/* a file that is new, or has been changed */
static void take_in(work_t *w, local_t *l)
{
    stamp_t s;
    uint64_t songs;
    head_t h;
    rec_t r = { .k = 'T' };
    uint32_t n;
    rf_playlists_lock(true);
    if (!sum_up(w, l->name, &s, &songs, &n, NULL)) { l->off = true; w->sick = true; goto out; }      /* it has just been renamed: next time */
    if (!l->s.tape) s = (stamp_t){ 0 };                                        /* a copy that somebody made of the file */
    const rec_t *known = s.tape ? rec(w, s.tape, s.ver) : NULL;
    const bool changed = !s.tape || s.songs != songs || strcmp(s.given, l->name);
    const bool back = known && !changed && !now_of(w, s.tape) && !was_here(w, s.tape);       /* deleted here, and put back */
    name_says(w, l->name, &s, &h);
    h.n = n;
    r.songs = songs;
    bool writes = true;
    if (!s.tape) {
        uint64_t id = sum(sum(RF_FNV64_INIT, h.no), h.label);
        if (h.no[0]) id = sum(id, h.origin);
        id = not0(rf_fnv1a64(id, &songs, sizeof songs));
        /* the same name and songs: another device has it already. Unless it is here twice, or the group has deleted it */
        const bool there = rec(w, id, 0), same = there && now_of(w, id) && rec(w, id, id) && !local(w, id) && !was_here(w, id);
        if (there && !same) id = file_id_random();
        writes = !same;
        r.tape = r.ver = id;
    } else {
        r.tape = s.tape;
        writes = !known || changed || back;
        r.ver = changed || back ? file_id_random() : s.ver;
        r.from = changed || back ? s.ver : 0;
    }
    if (writes) {
        r.time = time_for(w, r.tape);
        FILE *f = open_own(w, &r.at);
        if (!f || !open_tape(&w->in, l->name)) { if (f) finish(f); w->sick = true; goto out; }
        put_head(f, &r, &h);
        while (next(&w->in, &w->e)) { fill(w, &w->e); put_song(f, &w->e); }
        fclose(w->in.f);
        if (!wrote(w, f, r)) goto out;
        in_order(w);
    }
    if ((writes || !l->s.tape || l->fill) && !write_tape(w, l->name, l->name, NULL, r.tape, r.ver, songs)) goto out;
    l->s = (stamp_t){ .tape = r.tape, .ver = r.ver, .songs = songs };
    snprintf(l->s.given, sizeof l->s.given, "%s", l->name);
    l->songs = songs;
out:
    rf_playlists_lock(false);
}

/* ---- two versions that didn't know of each other ---- */
static void label_of(work_t *w, const rec_t *r, head_t *h) { FILE *f = open_rec(w, r, h); if (f) fclose(f); }
static bool settle(work_t *w, uint64_t tape)                                   /* true: one of them; there may be more */
{
    const rec_t *best = now_of(w, tape);
    rec_t a, b;
    bool found = false;
    for (const rec_t *r = best ? rec(w, tape, 0) : NULL; r && r < w->r + w->n && r->tape == tape && !found; r++)
        if (alive(r) && r->ver != best->ver) { b = *r; found = true; }
    if (!found) return false;
    a = *best;                                                                 /* copies: the table may move */
    head_t ha, hb, hv = { 0 };
    label_of(w, &a, &ha);
    label_of(w, &b, &hb);
    const rec_t *v = rec(w, tape, b.from), *va = rec(w, tape, a.from);
    const rec_t base = v && b.from && v->k == 'T' ? *v : (rec_t){ 0 };
    const uint64_t a_from = va && a.from && va->k == 'T' ? va->songs : 0;
    if (base.k) label_of(w, &base, &hv);
    if (a.songs != b.songs && a.from == b.from && base.k) {
        const bool na = strcmp(ha.label, hv.label) != 0, nb = strcmp(hb.label, hv.label) != 0;
        const bool sa = a.songs != a_from, sb = b.songs != base.songs;
        if ((na && !sa && sb && !nb) || (nb && !sb && sa && !na)) {             /* one has another name, the other has other songs */
            const rec_t *songs = sa ? &a : &b;
            uint64_t id = rf_fnv1a64(RF_FNV64_INIT, &a.ver, sizeof a.ver);
            id = not0(rf_fnv1a64(id, &b.ver, sizeof b.ver));                   /* every device gives it the same one */
            if (!put_copy(w, songs, (rec_t){ .tape = tape, .ver = id, .from = a.ver, .time = a.time + 1 }, na ? &ha : &hb)) return false;
            return put_line(w, 'K', tape, b.ver, 0);
        }
    }
    if (a.songs != b.songs && b.songs != base.songs) {                          /* else nothing is lost but a name */
        const uint64_t id = not0(rf_fnv1a64(b.ver, "copy", 4));
        char dev[NAME], own[NAME], label[64];
        device_kind(dev, sizeof dev, w->dev[b.dev]);
        device_kind(own, sizeof own, hb.origin);
        if (hb.label[0]) rf_sanitize(label, sizeof label - 16, hb.label, "Tape");
        else snprintf(label, sizeof label, "%.20s Tape %s", own, hb.no);
        const size_t n = strlen(label);
        snprintf(label + n, sizeof label - n, " (%.12s)", dev);
        snprintf(hb.label, sizeof hb.label, "%s", label);
        hb.no[0] = 0;
        snprintf(hb.origin, sizeof hb.origin, "%s", w->dev[b.dev]);
        if (!rec(w, b.ver, id) && !put_copy(w, &b, (rec_t){ .tape = b.ver, .ver = id, .time = b.time }, &hb)) return false;
    }
    return put_line(w, 'K', tape, b.ver, 0);
}

/* ---- what the others did ---- */
/* the file's name here, for i = 0, 1, 2 ... until one is free */
static void file_name(const work_t *w, const head_t *h, int i, char out[64])
{
    char label[64], dev[NAME];
    const bool own = h->no[0] && !strcmp(h->origin, w->dev[w->me]);
    device_kind(dev, sizeof dev, h->origin);
    rf_sanitize(label, 40, h->label, "");
    if (own) snprintf(out, 64, "Tape %s%s%s", h->no, label[0] ? " " : "", label);
    else if (!label[0]) snprintf(out, 64, "%.20s Tape %s", dev, h->no[0] ? h->no : "00");
    else if (playlist_number(label)) snprintf(out, 64, "%.14s %s", dev, label);      /* the recorder would take it for its own */
    else snprintf(out, 64, "%s", label);
    if (!i) return;
    const size_t n = strlen(out);
    if (i == 1 && !own && label[0]) snprintf(out + n, 64 - n, " (%.12s)", dev);
    else snprintf(out + n, 64 - n, " (%d)", i + 1);
}
static void bring(work_t *w, const rec_t *r)
{
    head_t h;
    char name[64] = "";
    local_t *l = local(w, r->tape);
    if (l && (l->busy || !rec(w, l->s.tape, l->s.ver))) return;
    if (l && l->s.ver == r->ver) return;
    if (!l && w->nl == w->capl) { w->sick = true; return; }
    FILE *f = open_rec(w, r, &h);
    if (!f) return;
    fclose(f);
    rf_playlists_lock(true);
    bool ok = true;
    if (l) {                                                                   /* only if nobody has touched it meanwhile */
        stamp_t s;
        uint64_t songs;
        uint32_t n;
        ok = sum_up(w, l->name, &s, &songs, &n, NULL) && s.ver == l->s.ver && songs == s.songs;
    }
    for (int i = 0; ok && i < 100; i++) {
        file_name(w, &h, i, name);
        if ((l && !strcasecmp(name, l->name)) || (tape_file(w->q, name) && access(w->q, F_OK) != 0)) break;
        if (i == 99) ok = false;
    }
    if (ok) ok = write_tape(w, l ? l->name : "", name, l && l->songs == r->songs ? NULL : r, r->tape, r->ver, r->songs);
    rf_playlists_lock(false);
    if (!ok) { w->sick = true; return; }
    if (!l) { l = &w->l[w->nl++]; memset(l, 0, sizeof *l); }
    snprintf(l->name, sizeof l->name, "%s", name);
    snprintf(l->s.given, sizeof l->s.given, "%s", name);
    l->s.tape = r->tape;
    l->s.ver = r->ver;
    l->s.songs = l->songs = r->songs;
    w->changed = true;
}
static void take_away(work_t *w, local_t *l)
{
    stamp_t s;
    uint64_t songs;
    uint32_t n;
    rf_playlists_lock(true);
    if (sum_up(w, l->name, &s, &songs, &n, NULL) && s.ver == l->s.ver && songs == s.songs && tape_file(w->p, l->name) && remove(w->p) == 0) l->off = w->changed = true;
    else w->sick = true;
    rf_playlists_lock(false);
}

/* ---- which tapes were here: Known/.tapes ---- */
static void here_file(char p[PATH]) { snprintf(p, PATH, "%s/Known/.tapes", s_root); }
static void read_here(work_t *w)
{
    unsigned long long t, v;
    here_file(w->p);
    FILE *f = fopen(w->p, "rb");
    uint32_t cap = 0;
    while (f && fscanf(f, "%llx %llx", &t, &v) == 2) {
        if (w->nhere == cap) {
            here_t *n = realloc(w->here, (cap = cap ? cap * 2 : 64) * sizeof *n);
            if (!n) { w->sick = true; break; }
            w->here = n;
        }
        w->here[w->nhere++] = (here_t){ t, v };
    }
    if (f) fclose(f);
}
static void write_here(work_t *w)
{
    uint32_t n = 0;
    bool same = true;
    for (uint32_t i = 0; i < w->nl; i++) {
        const local_t *l = &w->l[i];
        if (l->off || !l->s.tape) continue;
        same = same && n < w->nhere && w->here[n].tape == l->s.tape && w->here[n].ver == l->s.ver;
        n++;
    }
    if ((same && n == w->nhere) || (w->odd && !w->changed)) return;
    snprintf(w->p, sizeof w->p, "%s/Known", s_root);
    mkdir(w->p, 0775);
    here_file(w->p);
    snprintf(w->q, sizeof w->q, "%s.tmp", w->p);
    FILE *f = fopen(w->q, "wb");
    if (!f) { w->sick = true; return; }
    for (uint32_t i = 0; i < w->nl; i++) if (!w->l[i].off && w->l[i].s.tape) fprintf(f, "%016llx %016llx\n", (unsigned long long)w->l[i].s.tape, (unsigned long long)w->l[i].s.ver);
    if (w->odd) for (uint32_t i = 0; i < w->nhere; i++) if (!local(w, w->here[i].tape) && now_of(w, w->here[i].tape)) fprintf(f, "%016llx %016llx\n", (unsigned long long)w->here[i].tape, (unsigned long long)w->here[i].ver);
    if (!finish(f)) { w->sick = true; return; }
    remove(w->p);
    if (rename(w->q, w->p)) w->sick = true;
}

/* ---- */
static uint64_t look(work_t *w, bool recording, int *files)                    /* a number for how everything is; the devices, too */
{
    uint64_t h = RF_FNV64_INIT, all = 0;
    struct stat st;
    struct dirent *e;
    *files = 0;
    DIR *d = opendir(s_dir);
    if (!d) *files = -1;
    while (d && (e = readdir(d))) {
        const size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l <= 5 || strcasecmp(e->d_name + l - 5, ".m3u8")) continue;
        if (l - 5 < sizeof(playlist_t)) ++*files; else w->odd = true;
        snprintf(w->q, sizeof w->q, "%s/%.120s", s_dir, e->d_name);
        const uint64_t n[2] = { stat(w->q, &st) == 0 ? (uint64_t)st.st_size : 0, (uint64_t)st.st_mtime };
        all += rf_fnv1a64(sum(RF_FNV64_INIT, e->d_name), n, sizeof n);         /* in whichever order they come */
    }
    if (d) closedir(d);
    snprintf(w->p, sizeof w->p, "%s/Sync", s_root);
    d = opendir(w->p);
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= NAME) continue;
        snprintf(w->p, sizeof w->p, "%s/Sync/%s/tapes.tsv", s_root, e->d_name);
        const bool me = !strcmp(e->d_name, w->dev[w->me]);
        if (stat(w->p, &st) || me || w->ndev == DEVS) { if (!me) continue; }
        else strcpy(w->dev[w->ndev++], e->d_name);
        const uint64_t n = stat(w->p, &st) == 0 ? (uint64_t)st.st_size : 0;
        all += rf_fnv1a64(sum(RF_FNV64_INIT, e->d_name), &n, sizeof n);
    }
    if (d) closedir(d);
    const uint64_t n[3] = { all, library_count(), recording };
    return not0(rf_fnv1a64(h, n, sizeof n));
}

static void work(work_t *w, bool recording, int files)
{
    playlist_t *names = NULL;
    read_here(w);
    if (files < 0) { if (w->nhere) return; rf_mkdirs(s_dir); }                 /* the folder can't be read: that isn't "all deleted" */
    for (int i = 0; i < w->ndev; i++) read_dev(w, i);
    in_order(w);
    if (w->sick) return;

    const uint32_t n = playlist_list(s_dir, &names);
    w->capl = n + w->n + 1;
    w->l = calloc(w->capl, sizeof *w->l);
    if (!w->l) { free(names); w->sick = true; return; }
    bool whole = (int)n == (files < 0 ? 0 : files);
    for (uint32_t i = 0; i < n; i++) {
        local_t *l = &w->l[w->nl++];
        uint32_t k;
        strcpy(l->name, names[i].name);
        rf_playlists_lock(true);
        if (!sum_up(w, l->name, &l->s, &l->songs, &k, &l->fill)) { l->off = true; whole = false; w->sick = true; }
        rf_playlists_lock(false);
        l->busy = recording && playlist_number(l->name);
    }
    free(names);
    /* somebody copied a file: the one with another name is new */
    for (uint32_t i = 0; i < w->nl; i++) for (uint32_t k = i + 1; k < w->nl && w->l[i].s.tape; k++) {
        if (w->l[k].s.tape != w->l[i].s.tape) continue;
        local_t *copy = strcmp(w->l[i].name, w->l[i].s.given) && !strcmp(w->l[k].name, w->l[k].s.given) ? &w->l[i] : &w->l[k];
        copy->s.tape = 0;
    }
    for (uint32_t i = 0; i < w->nl && !w->sick; i++) {
        local_t *l = &w->l[i];
        if (l->off || l->busy) continue;
        const rec_t *known = l->s.tape ? rec(w, l->s.tape, l->s.ver) : NULL;
        if (known && !l->fill && l->songs == l->s.songs && !strcmp(l->name, l->s.given) && (was_here(w, l->s.tape) || now_of(w, l->s.tape))) continue;
        take_in(w, l);
    }
    if (whole && !w->odd && !w->sick) for (uint32_t i = 0; i < w->nhere; i++)
        if (!local(w, w->here[i].tape) && now_of(w, w->here[i].tape)) { put_line(w, 'G', w->here[i].tape, file_id_random(), w->here[i].ver); in_order(w); }

    for (uint32_t i = 0; i < w->n && !w->sick;) {
        const uint64_t tape = w->r[i].tape;
        if (settle(w, tape)) { in_order(w); i = 0; continue; }                 /* seldom */
        while (i < w->n && w->r[i].tape == tape) i++;
    }
    for (uint32_t i = 0; i < w->nl && !w->sick; i++) {
        local_t *l = &w->l[i];
        if (!l->off && !l->busy && l->s.tape && rec(w, l->s.tape, l->s.ver) && !now_of(w, l->s.tape)) take_away(w, l);
    }
    for (uint32_t i = 0; i < w->n && whole && !w->sick;) {
        const uint64_t tape = w->r[i].tape;
        const rec_t *r = now_of(w, tape);
        if (r && (local(w, tape) || !w->odd || !was_here(w, tape))) bring(w, r);
        while (i < w->n && w->r[i].tape == tape) i++;
    }
    if (whole) write_here(w);
}

bool tapes_look(bool recording)
{
    char dir[240];
    work_t *w = s_root[0] ? calloc(1, sizeof *w) : NULL;
    if (!w || !device_dir(s_root, dir, sizeof dir) || strlen(device_name(dir)) >= NAME) { free(w); return false; }
    strcpy(w->dev[w->ndev++], device_name(dir));
    int files;
    const uint32_t own = s_own;
    const uint64_t seen = look(w, recording, &files);
    if (seen != s_seen) {
        work(w, recording, files);
        s_seen = w->sick || w->changed || own != s_own ? 0 : seen;             /* once more after something was done */
    }
    const bool changed = w->changed;
    free(w->r);
    free(w->l);
    free(w->here);
    free(w);
    return changed;
}
