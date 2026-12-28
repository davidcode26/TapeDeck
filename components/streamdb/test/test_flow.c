/* test_flow DIR [SONGS]: tables of made-up songs, and everything a library asks of them, each against the same worked out in memory */
#include "streamdb/flow.h"

#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#define malloc_size malloc_usable_size
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static uint32_t s_seed = 7;
static uint32_t chance(uint32_t n) { s_seed = s_seed * 1664525u + 1013904223u; return (uint32_t)((uint64_t)s_seed * n >> 32); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

/* flow.c is built with these: how much memory it has at most, and how many files */
static size_t s_mem, s_most;
static int s_files, s_files_most;
static void *count(void *p) { if (p && (s_mem += malloc_size(p)) > s_most) s_most = s_mem; return p; }
void *t_malloc(size_t n) { return count(malloc(n)); }
void *t_calloc(size_t n, size_t k) { return count(calloc(n, k)); }
void t_free(void *p) { if (p) s_mem -= malloc_size(p); free(p); }
FILE *t_fopen(const char *p, const char *m) { FILE *f = fopen(p, m); if (f && ++s_files > s_files_most) s_files_most = s_files; return f; }
int t_fclose(FILE *f) { s_files--; return fclose(f); }
static double s_t0;
static void start(void) { CHECK(!s_mem && !s_files); s_most = 0; s_files_most = 0; s_t0 = now(); }
static void report(const char *what) { printf("  %-52s %6.1f ms, %3zu KB, %d files\n", what, now() - s_t0, s_most / 1024, s_files_most); CHECK(!s_mem && !s_files && s_files_most <= FLOW_FILES && s_most < 200 * 1024); }

/* ---- songs: file ID -> title, artist, year, track ID ---- */
typedef struct { uint64_t file, track; char title[60], artist[40]; int year; uint32_t at; bool gone; } song_t;
static song_t *s_song;
static int s_n;
static char s_dir[300], s_tab[340], s_notes[340], s_list[340], s_same[340], s_tmp[340], s_plays[340];

static void name(song_t *s)
{
    static const char *const w[] = { "a", "the", "love", "night", "blue", "river", "stone", "\xC3\xA9t\xC3\xA9", "again", "home", "light", "slow", "train", "winter" };
    s->title[0] = 0;
    for (int i = 0, n = 1 + (int)chance(5); i < n; i++) snprintf(s->title + strlen(s->title), sizeof s->title - strlen(s->title), "%s%s", i ? " " : "", w[chance(14)]);
    snprintf(s->artist, sizeof s->artist, "artist %u", chance((uint32_t)s_n / 12 + 1));
    s->year = 1950 + (int)chance(77);
}
static void columns(const song_t *s, flow_new_t *to)
{
    flow_add_text(to, s->title);
    flow_add_text(to, s->artist);
    flow_add_num(to, (uint64_t)s->year);
    flow_add_num(to, s->track);
}
static bool songs(void *arg, flow_row_t *r)
{
    static flow_new_t row;
    int *i = arg;
    if (*i == s_n) return false;
    const song_t *s = &s_song[(*i)++];
    flow_new(&row, s->file, 1, s->at);
    columns(s, &row);
    CHECK(!row.full);
    *r = row.r;
    return true;
}
static void check_row(const flow_row_t *r, const song_t *s)
{
    flow_cols_t c = flow_cols(r);
    CHECK(!strcmp(flow_text(&c), s->title) && !strcmp(flow_text(&c), s->artist) && flow_num(&c) == (uint64_t)s->year && flow_num(&c) == s->track && !c.bad && c.p == c.end);
}
static int by_file(const void *a, const void *b) { const song_t *x = a, *y = b; return x->file < y->file ? -1 : x->file > y->file; }
static void write_all(flow_t *f, const char *path)
{
    flow_out_t *o = flow_out_list(path, "head", 4);
    f = flow_tee(f, flow_put, o);
    flow_row_t r;
    CHECK(f && o);
    while (flow_next(f, &r)) ;
    const bool ok = flow_ok(f);
    flow_free(f);
    CHECK(flow_done(o, ok) && ok);
}
static flow_t *table(const char *path) { char h[4]; flow_t *f = flow_table(path, h, 4); CHECK(f && !memcmp(h, "head", 4)); return f; }

/* ---- the list by title ---- */
static int by_title(const void *a, const void *b)
{
    const song_t *x = *(const song_t *const *)a, *y = *(const song_t *const *)b;
    const int c = strcmp(x->title, y->title), d = c ? c : strcmp(x->artist, y->artist);
    return d ? d : by_file(x, y);
}
static bool titled(void *arg, const flow_row_t *r, flow_new_t *to)
{
    (void)arg;
    flow_cols_t c = flow_cols(r);
    flow_add_text(to, flow_text(&c));
    flow_add_text(to, flow_text(&c));
    flow_add_num(to, r->key);
    flow_by_text(to);
    return !c.bad;
}
static bool has_word(void *arg, const flow_row_t *r) { flow_cols_t c = flow_cols(r); return strstr(flow_text(&c), arg) != NULL; }
/* files with the song they really are; then its plays, added up */
static bool really(void *arg, const flow_row_t *a, const flow_row_t *b, flow_new_t *to)
{
    (void)arg;
    if (b) { flow_cols_t c = flow_cols(b); to->r.key = flow_num(&c); CHECK(!c.bad); }
    flow_add_num(to, to->r.key);
    to->r.n = a->n;
    to->r.at = a->at;
    return true;
}
static bool with_plays(void *arg, const flow_row_t *a, const flow_row_t *b, flow_new_t *to) { (void)arg; to->r.n = b ? b->n : 0; flow_add_num(to, a->key); return b != NULL; }
typedef struct { uint64_t id; uint32_t n; } pair_t;
static int by_id(const void *a, const void *b) { const pair_t *x = a, *y = b; return x->id < y->id ? -1 : x->id > y->id; }
typedef struct { int i, n; const pair_t *p; bool to; } pairs_t;
static bool pairs(void *arg, flow_row_t *r)
{
    static flow_new_t row;
    pairs_t *p = arg;
    if (p->i == p->n) return false;
    const pair_t *x = &p->p[p->i];
    flow_new(&row, x->id, p->to ? 1 : x->n, 2 + (uint32_t)p->i++);
    flow_add_num(&row, p->to ? s_song[x->n].track : x->id);
    *r = row.r;
    return true;
}
static bool too_long(void *arg, const flow_row_t *r, flow_new_t *to) { (void)r; for (int i = 0; i < 200; i++) flow_add_text(to, arg); return true; }

static void rows(void)
{
    static flow_new_t a, b;
    for (int i = 0; i < 200000; i++) {
        const uint64_t x = (uint64_t)chance(~0u) << 32 >> chance(64), y = chance(3) ? (uint64_t)chance(~0u) << 32 >> chance(64) : x;
        char p[8] = "", q[8] = "";
        for (uint32_t k = chance(7); k; k--) p[k - 1] = (char)(chance(3) + 'a');
        for (uint32_t k = chance(7); k; k--) q[k - 1] = (char)(chance(3) + 'a');
        flow_new(&a, 0, 1, 2); flow_add_text(&a, p); flow_add_num(&a, x); flow_by_text(&a);
        flow_new(&b, 0, 1, 2); flow_add_text(&b, q); flow_add_num(&b, y); flow_by_text(&b);
        const int c = strcmp(p, q), want = c ? c : x < y ? -1 : x > y, is = flow_order(&a.r, &b.r);
        CHECK((is < 0) == (want < 0) && (is > 0) == (want > 0));
        flow_cols_t k = flow_cols(&a.r);
        CHECK(!strcmp(flow_text(&k), p) && flow_num(&k) == x && !k.bad && !*flow_text(&k) && k.bad);
        if (chance(2)) a.text[chance(a.r.len)] = (char)chance(256); else a.r.len = (uint16_t)chance(a.r.len + 1u);        /* whatever is in there */
        k = flow_cols(&a.r); flow_num(&k); flow_text(&k); flow_num(&k);
    }
}

static void changes(void)
{
    static flow_new_t w[8];
    remove(s_notes);
    uint32_t at = 10 + (uint32_t)s_n;
    int gone = 0, cut = 0;
    for (int i = 0; i < 400; i++) {
        flow_row_t r[8];
        const int n = 1 + (int)chance(8);
        for (int k = 0; k < n; k++) {
            song_t *s = &s_song[chance((uint32_t)s_n)];
            if (chance(3)) { s->gone = false; name(s); } else s->gone = true;
            s->at = ++at;
            flow_new(&w[k], s->file, !s->gone, s->at);
            if (!s->gone) columns(s, &w[k]);
            r[k] = w[k].r;
        }
        CHECK(flow_note(s_notes, r, n));
        if (chance(4)) continue;
        /* the power fails while another is written: it was never said to be there */
        FILE *f = fopen(s_notes, "rb"); CHECK(f); fseek(f, 0, SEEK_END); const long end = ftell(f); fclose(f);
        flow_new(&w[0], s_song[0].file, 1, at + 100000); flow_add_text(&w[0], "never");
        CHECK(flow_note(s_notes, &w[0].r, 1));
        CHECK(!truncate(s_notes, end + (long)chance(30)));             /* a whole one is 35 bytes */
        cut++;
    }
    for (int i = 0; i < s_n; i++) gone += s_song[i].gone;
    printf("  %d songs deleted, %d changes cut off by a power cut\n", gone, cut);
}

/* the table and its changes are the songs as they are now */
static flow_t *as_it_is(void) { return flow_now(table(s_tab), s_notes, 65536, s_tmp); }
/* the same in three passes, without sorting: which notes count, the table without those songs, the notes that count */
static void unsorted(void)
{
    flow_noted_t *late;
    uint32_t nl, got = 0, want = 0;
    flow_row_t r;
    CHECK(flow_noted(s_notes, &late, &nl));
    for (uint32_t i = 1; i < nl; i++) CHECK(late[i - 1].key < late[i].key);
    bool *seen = calloc((size_t)s_n + 1, 1);
    CHECK(seen);
    for (int pass = 0; pass < 2; pass++) {
        flow_t *f = pass ? flow_notes(s_notes) : table(s_tab);
        while (flow_next(f, &r)) {
            flow_noted_t *x = flow_noted_of(late, nl, r.key);
            if (pass ? !x || x->at != r.at : x != NULL) continue;
            if (pass) x->at = 0;                             /* once */
            if (!r.n) continue;                              /* deleted */
            const song_t want_s = { .file = r.key }, *s = bsearch(&want_s, s_song, (size_t)s_n, sizeof *s_song, by_file);
            CHECK(s && !s->gone && r.at == s->at && !seen[s - s_song]);
            check_row(&r, s);
            seen[s - s_song] = true;
            got++;
        }
        CHECK(flow_ok(f));
        flow_free(f);
    }
    for (int i = 0; i < s_n; i++) want += !s_song[i].gone;
    CHECK(got == want && !flow_noted_of(late, nl, 1) && !flow_noted_of(NULL, 0, 1));
    free(seen);
    t_free(late);                                            /* flow.c made it, where memory is counted */
}
static void is_right(flow_t *f)
{
    flow_row_t r;
    for (int i = 0; i < s_n; i++) if (!s_song[i].gone) { CHECK(flow_next(f, &r) && r.key == s_song[i].file && r.at == s_song[i].at); check_row(&r, &s_song[i]); }
    CHECK(!flow_next(f, &r) && flow_ok(f));
    flow_free(f);
}

static void lists(void)
{
    const song_t **sorted = malloc((size_t)s_n * sizeof *sorted);
    int n = 0;
    CHECK(sorted);
    for (int i = 0; i < s_n; i++) if (!s_song[i].gone) sorted[n++] = &s_song[i];
    qsort(sorted, (size_t)n, sizeof *sorted, by_title);
    start(); write_all(flow_sort(flow_map(table(s_tab), titled, NULL), 65536, s_tmp), s_list); report("a list by title, sorted with 64 KB");

    flow_row_t r;
    start();
    flow_list_t *l = flow_list(s_list);
    CHECK(l && flow_list_rows(l) == (uint32_t)n);
#define IS(i) do { flow_cols_t c = flow_cols(&r); CHECK(!strcmp(flow_text(&c), sorted[i]->title) && !strcmp(flow_text(&c), sorted[i]->artist) && flow_num(&c) == sorted[i]->file && !c.bad); } while (0)
    for (int i = 0; i < n; i++) { CHECK(flow_list_at(l, (uint32_t)i, &r)); IS(i); }
    for (int i = n; i--;) { CHECK(flow_list_at(l, (uint32_t)i, &r)); IS(i); }
    CHECK(!flow_list_at(l, (uint32_t)n, &r));
    const double t = now();
    for (int i = 0; i < 2000; i++) { const uint32_t k = chance((uint32_t)n); if (i % 100 == 0) flow_list_rest(l); CHECK(flow_list_at(l, k, &r)); IS(k); }
    printf("  any row of %d: %.3f ms\n", n, (now() - t) / 2000);
    const double t2 = now();
    for (int i = 0; i < 2000; i++) {                         /* one that is there, or something like it */
        char want[80];
        const int k = (int)chance((uint32_t)n);
        snprintf(want, sizeof want, "%s", sorted[k]->title);
        if (chance(2)) want[chance((uint32_t)strlen(want))] = i % 3 ? 0 : (char)('a' + chance(26));
        const size_t len = strlen(want) + 1;                 /* with its zero: a title that begins with it is later */
        uint32_t at;
        CHECK(flow_list_find(l, flow_text_key(want, len), want, len, &at) && at <= (uint32_t)n);
        CHECK(!at || strcmp(sorted[at - 1]->title, want) < 0);
        CHECK(at == (uint32_t)n || strcmp(sorted[at]->title, want) >= 0);
    }
    uint32_t at;
    CHECK(flow_list_find(l, 0, "", 0, &at) && at == 0 && flow_list_find(l, ~0ull, "\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 9, &at) && at == (uint32_t)n);
    printf("  where a title begins: %.3f ms\n", (now() - t2) / 2000);
    flow_list_free(l);
    report("reading that list in every way");

    static char word[] = "stone";
    int found = 0, want = 0;
    for (int i = 0; i < n; i++) want += strstr(sorted[i]->title, word) != NULL;
    start();
    flow_t *f = flow_pick(table(s_list), has_word, word);
    while (flow_next(f, &r)) found++;
    CHECK(flow_ok(f) && found == want && (found || n < 100));
    flow_free(f);
    report("a search through all titles");
    free(sorted);
}

/* two tracks turn out to be one: a row in a table says so, and the plays of both are counted for one */
static void same(void)
{
    const int plays = s_n * 2, pairs_n = s_n / 20;
    pair_t *play = calloc((size_t)plays, sizeof *play), *is = calloc((size_t)pairs_n + 1, sizeof *is), *want = calloc((size_t)plays, sizeof *want);
    CHECK(play && is && want);
    for (int i = 0; i < plays; i++) play[i] = (pair_t){ s_song[chance((uint32_t)s_n)].track, 1 };
    for (int i = 0; i < pairs_n; i++) is[i] = (pair_t){ s_song[2 * i].track, (uint32_t)(2 * i + 1) };
    for (int i = 0; i < plays; i++) { want[i] = play[i]; for (int k = 0; k < pairs_n && s_n <= 2000; k++) if (is[k].id == play[i].id) want[i].id = s_song[is[k].n].track; }
    start();
    write_all(flow_sort(flow_calls(pairs, &(pairs_t){ .n = pairs_n, .p = is, .to = true }), 65536, s_tmp), s_same);
    write_all(flow_sort(flow_calls(pairs, &(pairs_t){ .n = plays, .p = play }), 65536, s_tmp), s_plays);
    flow_t *f = flow_sort(flow_join(table(s_plays), table(s_same), really, NULL), 65536, s_tmp);
    flow_row_t r;
    uint64_t sum = 0;
    qsort(want, (size_t)plays, sizeof *want, by_id);
    int w = 0;
    while (flow_next(f, &r)) {
        sum += r.n;
        if (s_n > 2000) continue;
        uint32_t k = 0;
        CHECK(w < plays && want[w].id == r.key);
        while (w < plays && want[w].id == r.key) { k++; w++; }
        CHECK(k == r.n);
    }
    CHECK(flow_ok(f) && sum == (uint64_t)plays && (s_n > 2000 || w == plays));
    flow_free(f);
    report("tracks that are one, joined, and their plays added up");

    /* a table that is damaged behind the last row that is wanted says so all the same */
    FILE *d = fopen(s_same, "r+b");
    CHECK(d && !fseek(d, 60, SEEK_SET));
    const int c = fgetc(d);
    CHECK(c != EOF && !fseek(d, 60, SEEK_SET) && fputc(c ^ 1, d) != EOF && !fclose(d));
    f = flow_join(table(s_plays), table(s_same), with_plays, NULL);
    while (flow_next(f, &r)) ;
    CHECK(!flow_ok(f));
    flow_free(f);
    free(play); free(is); free(want);
}

/* whatever happens to the file, a row is right or isn't given out */
static void damage(void)
{
    char *b, bad[360];
    FILE *f = fopen(s_list, "rb");
    CHECK(f); fseek(f, 0, SEEK_END); const long n = ftell(f); rewind(f);
    CHECK((b = malloc((size_t)n)) && fread(b, 1, (size_t)n, f) == (size_t)n); fclose(f);
    snprintf(bad, sizeof bad, "%s.bad", s_list);
    int none = 0, some = 0, all = 0;
    flow_list_t *good = flow_list(s_list);
    CHECK(good);
    for (int i = 0; i < 400; i++) {
        long len = n;
        const long k = chance(2) ? (long)chance((uint32_t)n) : n - 1 - (long)chance(n < 3000 ? (uint32_t)n : 3000);
        const char was = b[k];
        if (chance(4)) b[k] ^= (char)(1 << chance(8)); else len = k;
        CHECK((f = fopen(bad, "wb")) && fwrite(b, 1, (size_t)len, f) == (size_t)len && !fclose(f));
        b[k] = was;
        flow_list_t *l = flow_list(bad);
        if (!l) { none++; continue; }
        int no = 0;
        for (uint32_t r = 0; r < flow_list_rows(good); r++) {
            flow_row_t x, y;
            if (!flow_list_at(l, r, &x)) { no++; continue; }
            CHECK(flow_list_at(good, r, &y) && x.key == y.key && x.n == y.n && x.at == y.at && x.len == y.len && !memcmp(x.text, y.text, x.len));
        }
        uint32_t at;
        flow_list_find(l, flow_text_key("river", 6), "river", 6, &at);
        if (no) some++; else all++;
        flow_list_free(l);
    }
    flow_list_free(good);
    remove(bad);
    free(b);
    printf("  400 damaged lists: %d weren't opened, %d had a piece missing, %d were whole where it matters\n", none, some, all);
}

/* a grid: every number is known from its place; what the questions say is counted by hand */
static uint8_t cell(uint32_t r, uint32_t c) { uint32_t h = (r * 2654435761u) ^ (c * 40503u + 77); h ^= h >> 15; h *= 2246822519u; return (uint8_t)(h >> 24); }

static void grid_of(const char *path, uint32_t rows, uint32_t cols, size_t room)
{
    uint8_t row[200];
    flow_grid_out_t *o = flow_grid_out(path, "songs", 5, cols, room);
    CHECK(o);
    for (uint32_t r = 0; r < rows; r++) { for (uint32_t c = 0; c < cols; c++) row[c] = cell(r, c); CHECK(flow_grid_put(o, row)); }
    CHECK(flow_grid_done(o, true));
}

static void grids(void)
{
    char path[400], tmp[410], head[5];
    snprintf(path, sizeof path, "%s/grid", s_dir); snprintf(tmp, sizeof tmp, "%s.tmp", path);
    const uint32_t N = (uint32_t)s_n, COLS = 160;
    uint8_t *set = malloc(N / 8 + 1), *col = malloc(N);
    CHECK(set && col);
    start(); grid_of(path, N, COLS, 150 * 1024); report("a grid of 160 columns, written with 150 KB");
    grid_of(path, N, COLS, 700 * 1024);
    uint32_t n, want = 0;
    start();
    flow_grid_t *g = flow_grid(path, head, 5);
    CHECK(g && !memcmp(head, "songs", 5) && flow_grid_rows(g) == N && flow_grid_cols(g) == COLS);
    memset(set, 0xFF, N / 8 + 1);
    CHECK(flow_grid_pick(g, 7, 200, set, true, &n) && flow_grid_pick(g, 159, 128, set, true, &n) && flow_grid_pick(g, 0, 100, set, true, &n));
    flow_grid_free(g);
    report("three questions put to it");
    for (uint32_t r = 0; r < N; r++) {
        const bool in = cell(r, 7) >= 200 && cell(r, 159) >= 128 && cell(r, 0) >= 100;
        want += in;
        CHECK((set[r / 8] >> r % 8 & 1) == in);
    }
    CHECK(n == want && n);
    start();
    CHECK((g = flow_grid(path, head, 5)));
    for (uint32_t c = 0; c < COLS; c++) {                    /* without keep: only counted */
        uint32_t k = 0;
        for (uint32_t r = 0; r < N; r++) k += (set[r / 8] >> r % 8 & 1) && cell(r, c) >= 128;
        CHECK(flow_grid_pick(g, c, 128, set, false, &n) && n == k);
        if (c == 40) flow_grid_rest(g);
    }
    CHECK(!flow_grid_pick(g, COLS, 1, set, true, &n) && !flow_grid_read(g, COLS, 0, 1, col) && !flow_grid_read(g, 0, 1, N, col) && flow_grid_read(g, 0, N, 0, col));
    for (int i = 0; i < 300; i++) {
        const uint32_t c = chance(COLS), from = chance(N), k = chance(N - from + 1);
        CHECK(flow_grid_read(g, c, from, k, col));
        for (uint32_t r = 0; r < k; r++) CHECK(col[r] == cell(from + r, c));
    }
    flow_grid_free(g);
    CHECK(!flow_grid(path, head, 4) && !flow_grid(s_tab, head, 5) && !flow_table(path, head, 5) && !flow_grid_out(path, "", 0, COLS, 9999) && !flow_grid_out(path, "", 0, 0, 9999));

    /* the power fails: between taking the old one away and naming the new one; and while it is written */
    CHECK(!rename(path, tmp) && (g = flow_grid(path, head, 5)));
    flow_grid_free(g);
    flow_grid_out_t *o = flow_grid_out(path, "songs", 5, 3, 4096 * 3);
    CHECK(o && flow_grid_put(o, (const uint8_t *)"abc") && !flow_grid_done(o, false) && (g = flow_grid(path, head, 5)) && flow_grid_cols(g) == COLS);
    flow_grid_free(g);

    /* all sizes around those of a piece, then damage: wherever a byte is wrong, nothing wrong is given out */
    static const uint32_t some[] = { 0, 1, 7, 8, 9, 59, 60, 61, 119, 120, 121, 500 };
    for (size_t i = 0; i < sizeof some / sizeof *some; i++) {
        grid_of(path, some[i], 3, 64 * 3);
        CHECK((g = flow_grid(path, head, 5)) && flow_grid_rows(g) == some[i]);
        for (uint32_t c = 0; c < 3; c++) { CHECK(flow_grid_read(g, c, 0, some[i], col)); for (uint32_t r = 0; r < some[i]; r++) CHECK(col[r] == cell(r, c)); }
        memset(set, 0xFF, some[i] / 8 + 1);
        CHECK(flow_grid_pick(g, 1, 0, set, true, &n) && n == some[i]);
        flow_grid_free(g);
    }
    long size;
    FILE *f = fopen(path, "rb");
    CHECK(f && !fseek(f, 0, SEEK_END) && (size = ftell(f)) > 0 && !fclose(f));
    int no = 0, part = 0;
    for (long at = 0; at < size; at++) {
        int c;
        CHECK((f = fopen(path, "r+b")) && !fseek(f, at, SEEK_SET) && (c = fgetc(f)) >= 0 && !fseek(f, at, SEEK_SET) && fputc(c ^ 0x10, f) >= 0 && !fclose(f));
        g = flow_grid(path, head, 5);
        bool bad = !g || memcmp(head, "songs", 5);
        if (bad) no++;
        else {
            for (uint32_t k = 0; k < 3; k++) if (!flow_grid_read(g, k, 0, 500, col)) bad = true; else for (uint32_t r = 0; r < 500; r++) CHECK(col[r] == cell(r, k));
            part += bad;
        }
        CHECK(bad);
        flow_grid_free(g);
        CHECK((f = fopen(path, "r+b")) && !fseek(f, at, SEEK_SET) && fputc(c, f) >= 0 && !fclose(f));
    }
    printf("  a grid damaged in %ld places: %d weren't opened, %d had a piece missing\n", size, no, part);
    free(set); free(col);
    remove(path);
}

/* ---- a table of files that grow: words counted in logs, against the same counted in memory ---- */
enum { WORDS = 40, LOGS = 3 };
static uint32_t s_count[WORDS];
static char s_log[LOGS][340], s_words[340];
typedef struct { flow_log_t *f; uint32_t n, i, read; FILE *in; char line[40]; } reader_t;

static uint32_t size_of(const char *p) { FILE *f = fopen(p, "rb"); if (!f) return 0; fseek(f, 0, SEEK_END); const long n = ftell(f); fclose(f); return (uint32_t)n; }
static void append(int k, int lines)
{
    FILE *f = fopen(s_log[k], "ab");
    CHECK(f);
    for (int i = 0; i < lines; i++) { const uint32_t w = chance(WORDS); s_count[w]++; fprintf(f, "word %u\n", w); }
    fclose(f);
}
static bool added(void *arg, flow_row_t *r)
{
    reader_t *x = arg;
    for (;; x->i++) {
        if (x->i == x->n) return false;
        flow_log_t *l = &x->f[x->i];
        if (!x->in) { if (l->size == l->from) continue; CHECK((x->in = fopen(l->path, "rb")) && !fseek(x->in, (long)l->from, SEEK_SET)); }
        if (l->to < l->size && fgets(x->line, sizeof x->line, x->in)) {
            const size_t n = strlen(x->line);
            l->to += (uint32_t)n;
            x->read += (uint32_t)n;
            *r = (flow_row_t){ flow_key(x->line, n - 1), 1, 0, (uint16_t)(n - 1), x->line };
            return true;
        }
        fclose(x->in);
        x->in = NULL;
    }
}
/* One time round. -1: the table wasn't taken. Else how many bytes were read; *written: there is a new table; bad: the table is damaged */
static long count_logs(uint32_t n, uint32_t version, bool anew, bool *written, bool bad)
{
    flow_log_t f[LOGS];
    for (uint32_t i = 0; i < n; i++) f[i] = (flow_log_t){ .path = s_log[i], .name = strrchr(s_log[i], '/'), .size = size_of(s_log[i]) };
    flow_logs_t *l = flow_logs(s_words, version, f, n, anew);
    if (!l) return -1;
    reader_t x = { .f = f, .n = n };
    uint32_t more = 0, rows = 0, words = 0;
    for (uint32_t i = 0; i < n; i++) more += f[i].size - f[i].from;
    CHECK(flow_logs_more(l) == more);
    flow_t *t = flow_logs_rows(l, added, &x, 16384, s_tmp, 1000);
    flow_row_t r;
    while (t && flow_next(t, &r)) {
        unsigned w = WORDS;
        char text[40];
        snprintf(text, sizeof text, "%.*s", (int)r.len, r.text);
        CHECK(bad || (sscanf(text, "word %u", &w) == 1 && w < WORDS && r.n == s_count[w]));
        rows++;
    }
    for (int w = 0; w < WORDS; w++) words += s_count[w] > 0;
    const bool ok = t && flow_ok(t);
    CHECK(ok ? rows == words && x.read == more : bad);
    flow_free(t);
    *written = flow_logs_done(l, ok);
    CHECK(ok || !*written);
    return (long)x.read;
}
static void logs(void)
{
    bool w;
    snprintf(s_words, sizeof s_words, "%s/words", s_dir);
    for (int k = 0; k < LOGS; k++) { snprintf(s_log[k], sizeof s_log[k], "%s/log%d.txt", s_dir, k); remove(s_log[k]); }
    remove(s_words);
    memset(s_count, 0, sizeof s_count);
    append(0, s_n); append(1, 300);
    CHECK(count_logs(2, 3, false, &w, false) == -1);                        /* no table yet */
    start(); CHECK(count_logs(2, 3, true, &w, false) > 0 && w); report("words of two logs counted into a table");
    start(); CHECK(count_logs(2, 3, false, &w, false) == 0 && !w); report("the same again: nothing was added");
    append(1, 20);                                                           /* too little to write the table for: read each time */
    const long few = count_logs(2, 3, false, &w, false);
    CHECK(few > 100 && few < 1000 && !w && count_logs(2, 3, false, &w, false) == few && !w);
    append(0, 500); append(2, 50);                                           /* and a file that is new */
    start(); const long much = count_logs(3, 3, false, &w, false); report("lines added to them, and a third log");
    CHECK(much > few + 1000 && w && count_logs(3, 3, false, &w, false) == 0 && !w);

    CHECK(count_logs(3, 4, false, &w, false) == -1);                        /* rows that mean something else */
    CHECK(count_logs(2, 3, false, &w, false) == -1);                        /* a log is gone */
    FILE *f = fopen(s_log[2], "r+b");                                        /* a log was changed where it had been read */
    CHECK(f && !fseek(f, -3, SEEK_END) && fputc('7', f) != EOF && !fclose(f));
    CHECK(count_logs(3, 3, false, &w, false) == -1);
    CHECK((f = fopen(s_log[2], "r+b")) && !fseek(f, -3, SEEK_END) && fputc('\n', f) != EOF && !fclose(f));
    CHECK(count_logs(3, 3, false, &w, false) == -1);
    CHECK(!truncate(s_log[2], 20) && count_logs(3, 3, false, &w, false) == -1);       /* or is shorter */
    memset(s_count, 0, sizeof s_count);
    for (int k = 0; k < LOGS; k++) remove(s_log[k]);
    append(0, 200); append(1, 200); append(2, 200);
    CHECK(count_logs(3, 3, true, &w, false) > 0 && w);

    char keep[360];                                                          /* a damaged table shows when it is read, and stays */
    snprintf(keep, sizeof keep, "%s.was", s_words);
    const uint32_t n = size_of(s_words);
    CHECK((f = fopen(s_words, "r+b")) && !fseek(f, (long)n / 2, SEEK_SET) && fputc(0x5a, f) != EOF && !fclose(f));
    append(0, 400);
    CHECK(count_logs(3, 3, false, &w, true) >= 0 && !w && size_of(s_words) == n);
    CHECK(count_logs(3, 3, true, &w, false) > 0 && w && count_logs(3, 3, false, &w, false) == 0);
    CHECK(!s_mem && !s_files);
}

/* bringing a pair up to date takes 16 bytes for each thing, however little memory there is */
static void report_things(const char *what) { printf("  %-52s %6.1f ms, %3zu KB, %d files\n", what, now() - s_t0, s_most / 1024, s_files_most); CHECK(!s_mem && !s_files && s_most < 200 * 1024 + 20 * (size_t)s_n); }
/* ---- a big grid and a small one beside it: things that come, change and go, against the same in memory ---- */
enum { PCOLS = 20, PLEAST = 50 };
typedef struct { uint64_t key; uint32_t of; bool gone; } thing_t;
static thing_t *s_thing;
static uint32_t s_things, s_at, s_stop;
static char s_big[340], s_small[340];
static uint8_t pcell(const flow_thing_t *t, uint32_t c) { return (uint8_t)(t->key * 31 + t->of * 7 + c * 13); }
static int next_thing(void *arg, bool first, flow_thing_t *t)
{
    (void)arg;
    if (first) s_at = 0;
    if (s_stop && s_at == s_stop) return -1;
    while (s_at < s_things && s_thing[s_at].gone) s_at++;
    if (s_at == s_things) return 0;
    *t = (flow_thing_t){ s_thing[s_at].key, s_thing[s_at].of };
    s_at++;
    return 1;
}
static bool row_of(void *arg, const flow_thing_t *t, uint8_t *row) { (void)arg; for (uint32_t c = 0; c < PCOLS; c++) row[c] = pcell(t, c); return true; }
static int s_held;
static void hold(void *arg, bool on) { (void)arg; s_held += on ? 1 : -1; CHECK(s_held == (on ? 1 : 0)); }
static const flow_pair_of_t s_of = { NULL, next_thing, row_of, hold };
static int by_tkey(const void *a, const void *b) { const thing_t *x = a, *y = b; return x->key < y->key ? -1 : x->key > y->key; }

/* brings them up to date and asks them everything. Returns how many files were written, -1 if it couldn't */
static int pair(uint32_t version)
{
    uint32_t rows = ~0u, alive = 0;
    int written;
    if (!flow_pair_update(s_big, s_small, 0x50414952, version, PCOLS, PLEAST, &s_of, &rows, &written)) return -1;
    for (uint32_t i = 0; i < s_things; i++) alive += !s_thing[i].gone;
    CHECK(rows == alive);
    flow_pair_t *p = flow_pair(s_big, s_small, 0x50414952, version, PCOLS);
    if (!alive && !p) return written;
    CHECK(p);
    const uint32_t n = flow_pair_rows(p);
    flow_thing_t *t = malloc((n + 1) * sizeof *t);
    uint8_t *old = malloc(n / 8 + 1), *set = malloc(n / 8 + 1), *col = malloc(n + 1);
    bool *seen = calloc(s_things + 1, 1);
    CHECK(t && old && set && col && seen && flow_pair_things(p, t, old));
    uint32_t found = 0, fit = 0, said = 0;
    const uint32_t c = chance(PCOLS);
    CHECK(flow_pair_read(p, c, col) && !flow_pair_read(p, PCOLS, col));
    memset(set, 0xff, n / 8 + 1);
    CHECK(flow_pair_pick(p, c, 100, set, true, &said));
    for (uint32_t i = 0; i < n; i++) {
        CHECK(col[i] == pcell(&t[i], c) && (set[i / 8] >> i % 8 & 1) == (col[i] >= 100));
        fit += col[i] >= 100;
        if (old[i / 8] >> i % 8 & 1) continue;
        const thing_t want = { .key = t[i].key }, *x = bsearch(&want, s_thing, s_things, sizeof *s_thing, by_tkey);
        CHECK(x && !seen[x - s_thing]);                      /* each thing once */
        seen[x - s_thing] = true;
        if (!x->gone) { CHECK(x->of == t[i].of); found++; }  /* and as it is now */
    }
    CHECK(found == alive && said == fit);
    CHECK(flow_pair_pick(p, (c + 1) % PCOLS, 200, set, false, &said) && said <= fit);
    flow_pair_free(p);
    free(t); free(old); free(set); free(col); free(seen);
    return written;
}
static bool there(const char *p) { return !access(p, F_OK); }
static void change(uint32_t add, uint32_t other, uint32_t go)
{
    for (uint32_t i = 0; i < other; i++) s_thing[chance(s_things)].of++;
    for (uint32_t i = 0; i < go; i++) s_thing[chance(s_things)].gone = true;
    for (uint32_t i = 0; i < add; i++, s_things++) s_thing[s_things] = (thing_t){ ((uint64_t)(s_things + 1) << 20) | chance(1 << 20), chance(~0u), false };
}
static void pairs_of_grids(void)
{
    const uint32_t n = (uint32_t)s_n;
    snprintf(s_big, sizeof s_big, "%s/pair.grid", s_dir); snprintf(s_small, sizeof s_small, "%s/pair-new.grid", s_dir);
    remove(s_big); remove(s_small);
    CHECK((s_thing = calloc(n + n / 8 + 200, sizeof *s_thing)));
    s_things = 0;
    CHECK(pair(1) == 0 && !there(s_big));                    /* nothing: no file */
    change(n, 0, 0);
    start(); CHECK(pair(1) == 1 && there(s_big) && !there(s_small)); report("a grid of things, and all of it asked");
    CHECK(pair(1) == 0);
    change(10, 5, 0);
    start(); CHECK(pair(1) == 1 && there(s_small)); report_things("a few new and changed ones, in a small grid beside it");
    CHECK(pair(1) == 0);
    change(10, 5, 3);
    CHECK(pair(1) == 1 && there(s_small) && pair(1) == 0);
    change(0, 0, 5);                                         /* only gone ones: nothing to write */
    CHECK(pair(1) == 0);
    s_stop = 20; change(3, 0, 0);                            /* left in the middle: everything stays */
    CHECK(pair(1) == -1 && s_held == 0);
    s_stop = 0;
    CHECK(pair(1) == 1);
    change(n / 8 + PLEAST + 1, 0, 0);                        /* many: the big one anew, and the small one is gone */
    CHECK(pair(1) == 1 && !there(s_small) && pair(1) == 0);
    change(5, 0, 0);
    CHECK(pair(1) == 1 && there(s_small));
    CHECK(!flow_pair(s_big, s_small, 0x50414952, 2, PCOLS) && !flow_pair(s_big, s_small, 0x50414952, 1, PCOLS + 1));
    CHECK(pair(2) == 1 && !there(s_small));                  /* rows that mean something else */
    FILE *f = fopen(s_big, "r+b");                           /* damaged: made anew */
    CHECK(f && !fseek(f, 40, SEEK_SET) && fputc(0x5a, f) != EOF && fputc(0xa5, f) != EOF && !fclose(f));
    CHECK(pair(2) == 1 && pair(2) == 0);
    for (uint32_t i = 0; i < s_things; i++) s_thing[i].gone = true;     /* all gone */
    CHECK(pair(2) == 1 && pair(2) == 0);
    free(s_thing);
    CHECK(!s_mem && !s_files);
}

int main(int argc, char **argv)
{
    CHECK(argc > 1);
    s_n = argc > 2 ? atoi(argv[2]) : 1000;
    snprintf(s_dir, sizeof s_dir, "%s", argv[1]);
    snprintf(s_tab, sizeof s_tab, "%s/songs", s_dir); snprintf(s_notes, sizeof s_notes, "%s/songs.new", s_dir); snprintf(s_list, sizeof s_list, "%s/titles", s_dir);
    snprintf(s_same, sizeof s_same, "%s/same", s_dir); snprintf(s_tmp, sizeof s_tmp, "%s/run-", s_dir); snprintf(s_plays, sizeof s_plays, "%s/plays", s_dir);
    CHECK((s_song = calloc((size_t)s_n, sizeof *s_song)));
    printf("%d songs\n", s_n);
    for (int i = 0; i < s_n; i++) {
        song_t *s = &s_song[i];
        name(s);
        s->file = (uint64_t)chance(~0u) << 32 | (uint32_t)i;
        s->track = (uint64_t)chance(~0u) << 32 | (uint32_t)i;
        s->at = 2 + (uint32_t)i;
    }
    rows();
    int i = 0;
    start(); write_all(flow_sort(flow_calls(songs, &i), 65536, s_tmp), s_tab); report("the table of songs, sorted with 64 KB");
    qsort(s_song, (size_t)s_n, sizeof *s_song, by_file);
    remove(s_notes);
    is_right(as_it_is());                                    /* no changes yet, and no file for them */
    changes();
    start(); is_right(as_it_is()); report("the table with its changes, read through");
    start(); unsorted(); report("the same in three passes, without sorting");
    char next[360];
    snprintf(next, sizeof next, "%s.next", s_tab);
    write_all(as_it_is(), next);
    CHECK(!rename(next, s_tab));
    is_right(as_it_is());                                    /* the power failed before the changes were deleted */
    remove(s_notes);
    is_right(as_it_is());
    unsorted();                                              /* no notes */
    lists();
    same();
    grids();
    logs();
    pairs_of_grids();
    if (s_n <= 5000) damage();

    /* small ones, and what isn't there */
    const int many = s_n;
    for (s_n = 0; s_n < 70; s_n++) {
        flow_row_t r;
        i = 0;
        write_all(flow_sort(flow_calls(songs, &i), 65536, s_tmp), s_list);
        flow_list_t *l = flow_list(s_list);
        CHECK(l && flow_list_rows(l) == (uint32_t)s_n && !flow_list_at(l, (uint32_t)s_n, &r));
        for (int k = 0; k < s_n; k++) CHECK(flow_list_at(l, (uint32_t)k, &r) && r.key == s_song[k].file);
        for (int k = 0; k < s_n; k++) { uint32_t at; CHECK(flow_list_find(l, s_song[k].file, "", 0, &at) && at == (uint32_t)k); }
        flow_list_free(l);
    }
    s_n = many;
    flow_out_t *o = flow_out(s_list, "head", 4);
    CHECK(flow_done(o, true) && !flow_list(s_list) && !flow_list("/nowhere/at/all"));     /* one without an index */
    static char filler[] = "ten letters";
    flow_row_t r;
    flow_t *f = flow_map(table(s_tab), too_long, filler);
    CHECK(!flow_next(f, &r) && !flow_ok(f));
    flow_free(f);
    CHECK(!flow_pick(NULL, has_word, NULL) && !flow_map(NULL, titled, NULL) && !flow_latest(NULL) && !flow_join(table(s_tab), NULL, really, NULL));
    CHECK(!s_mem && !s_files);
    puts("flow: OK");
    return 0;
}
