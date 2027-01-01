/* The tapes of a group (lib/tapes): devices as folders, each with its own few songs, that copy each other's files as net/share does. */
#include "shape.h"
#include "lib/library.h"
#include "lib/playlist.h"
#include "songid/song_id.h"
#include "lib/tapes.h"
#include "rec/rec_files.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int s_bad;
static time_t s_now = 1800000000;            /* run.sh gives lib/tapes this clock */
time_t test_time(time_t *t) { if (t) *t = s_now; return s_now; }
static bool s_any;                           /* names may be taken */
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_bad++; } } while (0)
#define DEVS 3
static const char *const DEV[DEVS] = { "iphone-91bc", "mac-07de", "deck-3f2a" };
static char s_base[200], s_root[260], s_tapes[280];
static int s_me;

/* ---- a library: song k is on device d if has[d][k]. Song 9 has another ID on the Mac ---- */
#define SONGS 40
static bool s_has[DEVS][SONGS];
static void track_of(int k, char *t) { snprintf(t, SONG_ID_TEXT, "%08x-0000-5000-8000-%012x", k + (k == 9 && s_me == 1 ? 0x500 : 0), k); }
static void path_of(int d, int k, char *p, size_t n) { snprintf(p, n, "%s/%s/Library/%s %d.mp3", s_base, DEV[d], DEV[d], k); }
uint32_t library_find(const char *path)
{
    char p[600];
    for (int k = 0; k < SONGS; k++) if (s_has[s_me][k]) { path_of(s_me, k, p, sizeof p); if (!strcmp(p, path)) return (uint32_t)k; }
    return LIB_NONE;
}
void library_ids(const char *path, char *track, char *file) { track[0] = file[0] = 0; const uint32_t k = library_find(path); if (k != LIB_NONE) track_of((int)k, track); }
uint32_t library_find_track(const char *track)
{
    char t[SONG_ID_TEXT];
    for (int k = 0; k < SONGS; k++) if (s_has[s_me][k]) { track_of(k, t); if (!strcmp(t, track)) return (uint32_t)k; }
    return LIB_NONE;
}
uint32_t library_find_song(const char *artist, const char *title)
{
    int k;
    return !strcmp(artist, "Some - One") && sscanf(title, "Song %d", &k) == 1 && k < SONGS && s_has[s_me][k] ? (uint32_t)k : LIB_NONE;
}
bool library_get(uint32_t id, lib_track_t *t) { memset(t, 0, sizeof *t); t->duration_ms = 200000 + id * 1000; path_of(s_me, (int)id, t->path, sizeof t->path); strcpy(t->artist, "Some - One"); snprintf(t->title, sizeof t->title, "Song %u", (unsigned)id); return true; }
const char *library_path(uint32_t id, char *out) { path_of(s_me, (int)id, out, LIB_PATH_MAX); return out; }
bool library_served(uint32_t id) { (void)id; return false; }
bool library_lent(uint32_t id) { (void)id; return false; }
bool library_track(uint32_t id, char *track) { track_of((int)id, track); return true; }
uint32_t library_served_by(uint32_t id) { (void)id; return 0; }
const char *library_title(uint32_t id, char *out) { (void)id; return strcpy(out, ""); }
const char *library_text(uint32_t id, lib_text_t w) { (void)id; (void)w; return ""; }
uint32_t library_count(void) { uint32_t n = 0; for (int k = 0; k < SONGS; k++) n += s_has[s_me][k]; return n; }

/* ---- devices ---- */
static void be(int d)
{
    s_me = d;
    snprintf(s_root, sizeof s_root, "%s/%s", s_base, DEV[d]);
    snprintf(s_tapes, sizeof s_tapes, "%s/Tapes", s_root);
    tapes_init(s_root, s_tapes);
}
static void settle_down(void) { for (int i = 0; i < 6; i++) tapes_look(false); }
static void look(int d) { be(d); settle_down(); }
static long size(const char *p) { struct stat st; return stat(p, &st) == 0 ? (long)st.st_size : 0; }
static void copy(const char *from, const char *to, long most)
{
    FILE *i = fopen(from, "rb"), *o = i ? fopen(to, "wb") : NULL;
    for (int c; o && most-- > 0 && (c = fgetc(i)) != EOF;) fputc(c, o);
    if (o) fclose(o);
    if (i) fclose(i);
}
/* `to` takes what `from` has of everybody; most: it breaks off after so many bytes of each */
static void take(int to, int from, long most)
{
    for (int d = 0; d < DEVS; d++) {
        char a[400], b[400];
        if (d == to) continue;
        snprintf(a, sizeof a, "%s/%s/Sync/%s/tapes.tsv", s_base, DEV[from], DEV[d]);
        snprintf(b, sizeof b, "%s/%s/Sync/%s", s_base, DEV[to], DEV[d]); mkdir(b, 0775);
        strcat(b, "/tapes.tsv");
        if (size(a) > size(b)) copy(a, b, most);
    }
}
static void meet(int a, int b) { look(a); look(b); for (int i = 0; i < 3; i++) { take(a, b, 1 << 30); take(b, a, 1 << 30); look(a); look(b); } }
static void fresh(void)
{
    char c[500];
    be(0);
    snprintf(c, sizeof c, "rm -rf '%s'/*-*", s_base);
    if (system(c)) exit(1);
    for (int d = 0; d < DEVS; d++) {
        be(d);
        rf_mkdirs(s_tapes);
        snprintf(c, sizeof c, "%s/device.txt", s_root); FILE *f = fopen(c, "w"); fprintf(f, "%s\n", DEV[d]); fclose(f);
        for (int k = 0; k < SONGS; k++) s_has[d][k] = k < 10 || k % DEVS == d;
        look(d);
    }
}
static void mix(int d, const char *name, int n, const int *k)
{
    be(d);
    uint32_t id[SONGS];
    playlist_t made;
    for (int i = 0; i < n; i++) id[i] = (uint32_t)k[i];
    OK(playlist_save_mix(s_tapes, id, (uint32_t)n, &made) == 0);
    playlist_t named;
    if (strcmp(made.name, name)) OK(playlist_rename(s_tapes, made.name, name, &named) == 0 && (s_any || !strcmp(named.name, name)));
}
#define MIX(d, name, ...) mix(d, name, (int)(sizeof((int[]){ __VA_ARGS__ }) / sizeof(int)), (int[]){ __VA_ARGS__ })
static void tape(int d, int no, int k)       /* the recorder adds a song */
{
    be(d);
    char p[400], t[40];
    s_has[d][k] = true;
    path_of(d, k, p, sizeof p);
    snprintf(t, sizeof t, "Song %d", k);
    OK(rf_tape_append(s_tapes, (unsigned)no, p, (uint32_t)(200 + k), "Some - One", t) == 0);
}
static void rename_tape(int d, const char *from, const char *to) { be(d); playlist_t m; OK(playlist_rename(s_tapes, from, to, &m) == 0); }
/* the names of all tapes, with | between */
static const char *names(int d)
{
    static char out[4000];
    playlist_t *l;
    be(d);
    const uint32_t n = playlist_list(s_tapes, &l);
    out[0] = 0;
    for (uint32_t i = 0; i < n; i++) { if (i) strcat(out, "|"); strcat(out, l[i].name); }
    free(l);
    return out;
}
#define NAMES(d, what) do { const char *n_ = names(d); if (strcmp(n_, what)) { printf("FAIL %s:%d: %s has %s, not %s\n", __FILE__, __LINE__, DEV[d], n_, what); s_bad++; } } while (0)
static const char *songs(int d, const char *name)           /* those here, then how many are elsewhere */
{
    static char out[600];
    uint32_t *ids;
    be(d);
    const uint32_t n = playlist_load(s_tapes, name, &ids);
    out[0] = 0;
    for (uint32_t i = 0; i < n; i++) snprintf(out + strlen(out), sizeof out - strlen(out), "%u ", (unsigned)ids[i]);
    free(ids);
    snprintf(out + strlen(out), sizeof out - strlen(out), "+%u", (unsigned)playlist_elsewhere(s_tapes, name));
    return out;
}
#define HAS(d, name, what) do { const char *n_ = songs(d, name); if (strcmp(n_, what)) { printf("FAIL %s:%d: %s has %s, not %s\n", __FILE__, __LINE__, name, n_, what); s_bad++; } } while (0)
static void add_song(int d, const char *name, int k)
{
    be(d);
    char p[400], e[400], t[40];
    snprintf(p, sizeof p, "%s/%s.m3u8", s_tapes, name);
    path_of(d, k, e, sizeof e);
    snprintf(t, sizeof t, "Song %d", k);
    OK(rf_m3u_append(p, e, (uint32_t)(200 + k), "Some - One", t) == 0);
}
static long logs(int d) { char p[400]; snprintf(p, sizeof p, "%s/%s/Sync/%s/tapes.tsv", s_base, DEV[d], DEV[d]); return size(p); }
static void there_and_back(void)
{
    fresh();
    s_has[0][13] = true;                                     /* 12 is on the phone only */
    MIX(0, "Road Trip", 1, 9, 12, 13, 2);
    s_has[1][13] = true;
    HAS(0, "Road Trip", "1 9 12 13 2 +0");
    meet(0, 1);
    NAMES(1, "Road Trip");
    HAS(1, "Road Trip", "1 9 13 2 +1");                      /* 9 by its name, since its ID differs */
    /* songs that come later are on it at once, and in the file soon */
    s_has[1][12] = true;
    HAS(1, "Road Trip", "1 9 12 13 2 +0");
    look(1);
    char p[400], line[600]; int files = 0;
    snprintf(p, sizeof p, "%s/Road Trip.m3u8", s_tapes);
    FILE *f = fopen(p, "r"); while (fgets(line, sizeof line, f)) files += !strncmp(line, "../Library/mac-07de ", 20); fclose(f);
    OK(files == 5);
    /* nothing goes on being written */
    const long a = logs(0), b = logs(1);
    for (int i = 0; i < 4; i++) meet(0, 1);
    OK(logs(0) == a && logs(1) == b && b == 0);
    be(0); settle_down(); OK(!tapes_look(false));
    /* the third hears it from the second, and changes come back */
    meet(1, 2); NAMES(2, "Road Trip");
    rename_tape(2, "Road Trip", "Coast"); add_song(2, "Coast", 5);
    meet(2, 1); meet(1, 0);
    NAMES(0, "Coast"); HAS(0, "Coast", "1 9 12 13 2 5 +0"); NAMES(1, "Coast");
    /* a song deleted here stays on the others' tapes, and on this one for when it returns */
    be(0); s_has[0][1] = false;
    char gone[600], *g = gone; path_of(0, 1, gone, sizeof gone);
    OK(playlist_drop(s_tapes, &g, 1) == 1);
    HAS(0, "Coast", "9 12 13 2 5 +1");
    meet(0, 1); HAS(1, "Coast", "1 9 12 13 2 5 +0"); HAS(0, "Coast", "9 12 13 2 5 +1");
    s_has[0][1] = true; HAS(0, "Coast", "1 9 12 13 2 5 +0");
    /* taken off on purpose, it goes everywhere */
    be(0); snprintf(line, sizeof line, "../Library/%s 5.mp3", DEV[0]);
    OK(playlist_edit(s_tapes, &(playlist_edit_t){ line, NULL }, 1) == 1);
    meet(0, 1); HAS(1, "Coast", "1 9 12 13 2 +0");
    /* deleted, also where it was away */
    be(1); OK(playlist_delete(s_tapes, "Coast") == 0);
    meet(1, 0); NAMES(0, ""); meet(0, 2); NAMES(2, ""); meet(2, 1); NAMES(1, "");
    /* and the same songs under the same name again are a tape again */
    MIX(0, "Coast", 1, 2); meet(0, 1); NAMES(1, "Coast");
    be(0); playlist_delete(s_tapes, "Coast"); meet(0, 1); NAMES(1, "");
    MIX(0, "Coast", 1, 2); meet(0, 1); meet(1, 2); NAMES(1, "Coast"); NAMES(2, "Coast"); NAMES(0, "Coast");
}
static void both(void)
{
    /* the same tape made on two before they met is one; another one of that name isn't */
    fresh();
    MIX(0, "Same", 1, 2); MIX(1, "Same", 1, 2); MIX(0, "Mix 01", 3); MIX(1, "Mix 01", 4);
    meet(0, 1);
    NAMES(0, "Mix 01|Mix 01 (Mac)|Same"); NAMES(1, "Mix 01|Mix 01 (iPhone)|Same");
    HAS(0, "Mix 01 (Mac)", "4 +0"); HAS(1, "Mix 01 (iPhone)", "3 +0");
    /* songs added on both: the later one stays, the other is kept */
    meet(0, 2); meet(0, 1);
    add_song(0, "Same", 6); look(0); s_now += 60;
    add_song(1, "Same", 7); look(1);
    meet(0, 1); meet(1, 2); meet(2, 0); meet(0, 1);
    for (int d = 0; d < DEVS; d++) { HAS(d, "Same", "1 2 7 +0"); HAS(d, "Same (iPhone)", "1 2 6 +0"); }
    NAMES(0, "Mix 01|Mix 01 (Mac)|Same|Same (iPhone)");
    /* deleting it doesn't bring back the older version, nor the other way round */
    be(0); playlist_delete(s_tapes, "Same"); meet(0, 1); meet(1, 2); meet(2, 0);
    for (int d = 0; d < 2; d++) { OK(!strstr(names(d), "Same|")); HAS(d, "Same (iPhone)", "1 2 6 +0"); }
    /* another name here, another song there: both */
    rename_tape(0, "Same (iPhone)", "Beach"); look(0); s_now += 60;
    add_song(1, "Same (iPhone)", 8); look(1);
    meet(0, 1); meet(1, 2); meet(2, 0);
    for (int d = 0; d < DEVS; d++) { HAS(d, "Beach", "1 2 6 8 +0"); OK(!strstr(names(d), "Same")); }
    /* two names: the later one, and no second tape */
    rename_tape(0, "Beach", "Sand"); look(0); s_now += 60; rename_tape(1, "Beach", "Sea"); look(1);
    meet(0, 1); meet(1, 2);
    for (int d = 0; d < DEVS; d++) { HAS(d, "Sea", "1 2 6 8 +0"); OK(!strstr(names(d), "Sand") && !strstr(names(d), "Beach")); }
    /* deleted here, changed there: the change stays */
    be(0); playlist_delete(s_tapes, "Sea"); look(0); add_song(1, "Sea", 9); look(1);
    meet(0, 1); meet(1, 2); HAS(0, "Sea", "1 2 6 8 9 +0"); HAS(2, "Sea", "1 2 6 8 9 +0");
    /* all three at once, and whoever meets whom, everyone has the same */
    add_song(0, "Sea", 1); add_song(1, "Sea", 2); add_song(2, "Sea", 3);
    meet(0, 1); meet(1, 2); meet(2, 0); meet(0, 1);
    char first[600]; snprintf(first, sizeof first, "%s", songs(0, "Sea"));
    for (int d = 1; d < DEVS; d++) HAS(d, "Sea", first);
    int copies = 0; const char *l = names(0); for (const char *p = l; (p = strstr(p, "Sea (")); p++) copies++;
    OK(copies == 2);
}
static void recorded(void)
{
    fresh();
    tape(0, 7, 1); tape(1, 7, 2);
    meet(0, 1);
    NAMES(0, "Mac Tape 07|Tape 07"); NAMES(1, "iPhone Tape 07|Tape 07");
    /* named elsewhere, it keeps its number here, and the recorder still finds it */
    rename_tape(1, "iPhone Tape 07", "Rehearsal"); meet(1, 0);
    NAMES(0, "Mac Tape 07|Tape 07 Rehearsal"); NAMES(1, "Rehearsal|Tape 07");
    tape(0, 7, 3); meet(0, 1);
    HAS(1, "Rehearsal", "1 3 +0"); HAS(1, "Tape 07", "2 +0"); NAMES(0, "Mac Tape 07|Tape 07 Rehearsal");
    rename_tape(0, "Tape 07 Rehearsal", ""); meet(0, 1); NAMES(1, "iPhone Tape 07|Tape 07"); NAMES(0, "Mac Tape 07|Tape 07");
    /* nothing is written, and nothing put in its place, while it is being recorded on */
    const long was = logs(0);
    tape(0, 7, 4); be(0); for (int i = 0; i < 3; i++) tapes_look(true);
    OK(logs(0) == was);
    rename_tape(1, "iPhone Tape 07", "Live"); look(1); take(0, 1, 1 << 30); be(0); tapes_look(true); NAMES(0, "Mac Tape 07|Tape 07");
    meet(0, 1); NAMES(0, "Mac Tape 07|Tape 07 Live"); HAS(1, "Live", "1 3 4 +0");
    /* a name that would be the recorder's */
    char p[700], q[700]; be(1); snprintf(p, sizeof p, "%s/Live.m3u8", s_tapes); snprintf(q, sizeof q, "%s/Tape 99.m3u8", s_tapes); rename(p, q);
    meet(1, 0); NAMES(0, "Mac Tape 07|Tape 07 Tape 99");
}
static void trouble(void)
{
    fresh();
    for (int i = 0; i < 6; i++) { char n[20]; snprintf(n, sizeof n, "T%d", i); MIX(0, n, 1 + i, 2, 3, 12, 15); }
    look(0);
    /* broken off after every so many bytes: only whole tapes come, and in the end all */
    const long all = logs(0);
    { char p[400]; snprintf(p, sizeof p, "%s/%s/Sync/%s/tapes.tsv", s_base, DEV[0], DEV[0]);
      OK(SHAPE(p, "tape\t" SHAPE_ID "\t" SHAPE_ID "\t" SHAPE_ID "\t[0-9]+\t[0-9]+\t(07)?\t" SHAPE_TEXT "\t" SHAPE_ID "\tT[0-5]", "song\t(-|" SHAPE_UUID ")\t[0-9]+\t.* - .*")); }
    for (long m = 1; m < all; m += 37) {
        char b[400]; snprintf(b, sizeof b, "%s/%s/Sync/%s/tapes.tsv", s_base, DEV[1], DEV[0]);
        remove(b); take(1, 0, m); look(1);
        playlist_t *l; const uint32_t n = playlist_list(s_tapes, &l);
        for (uint32_t i = 0; i < n; i++) { uint32_t *ids; char nm[64]; strcpy(nm, l[i].name); const uint32_t k = playlist_load(s_tapes, nm, &ids); OK(k + playlist_elsewhere(s_tapes, nm) == 5); free(ids); }
        free(l);
    }
    OK(logs(1) == 0);
    meet(0, 1); NAMES(1, "T0|T1|T2|T3|T4|T5"); OK(logs(1) == 0);
    /* the other's files were thrown away (its history was erased) and aren't back yet: nothing goes */
    char b[400]; snprintf(b, sizeof b, "%s/%s/Sync/%s/tapes.tsv", s_base, DEV[1], DEV[0]);
    remove(b); look(1); NAMES(1, "T0|T1|T2|T3|T4|T5"); meet(0, 1); NAMES(0, "T0|T1|T2|T3|T4|T5"); NAMES(1, "T0|T1|T2|T3|T4|T5");
    /* the folder can't be found: that isn't "all deleted" */
    char t[400], u[400]; be(1); snprintf(t, sizeof t, "%s/Tapes", s_root); snprintf(u, sizeof u, "%s/Away", s_root);
    rename(t, u); tapes_look(false); tapes_look(false); OK(logs(1) == 0 || !strstr(names(1), "T"));
    remove(t); rename(u, t); meet(1, 0); NAMES(0, "T0|T1|T2|T3|T4|T5");
    /* a line torn off here, and rubbish */
    be(0); snprintf(b, sizeof b, "%s/Sync/%s/tapes.tsv", s_root, DEV[0]);
    FILE *f = fopen(b, "a"); fputs("tape\t12\t34\t0\t99\t3\t\tx\t0\tHalf\nsong\t-\t1\tA - B\nson", f); fclose(f);
    rename_tape(0, "T0", "Zero"); meet(0, 1); NAMES(1, "T1|T2|T3|T4|T5|Zero");
    f = fopen(b, "a"); fputs("tape\nkept\t\t\ngone\tx\ty\tz\t1\n\t\t\t\ntape\t77\t77\t0\t5\t0\t\t../../x\t0\t../../../etc/x\n", f); fclose(f);
    meet(0, 1); OK(strstr(names(1), "Zero") && strstr(names(1), "etc")); OK(!strchr(names(1), '/'));
    /* the list of what was here is lost: nothing is deleted anywhere */
    be(1); snprintf(b, sizeof b, "%s/Known/.tapes", s_root); remove(b);
    const char *now = strdup(names(1)); meet(1, 0); NAMES(1, now);
    /* copied in the Finder; a name too long to be shown */
    be(1); snprintf(t, sizeof t, "%s/T1.m3u8", s_tapes); snprintf(u, sizeof u, "%s/T1 copy.m3u8", s_tapes); copy(t, u, 1 << 30);
    meet(1, 0); OK(strstr(names(0), "T1|T1 copy|T2"));
    be(1); snprintf(u, sizeof u, "%s/%070d.m3u8", s_tapes, 1); rename(t, u);
    meet(1, 0); OK(strstr(names(0), "T1|T1 copy|T2")); OK(!strstr(names(1), "T1|"));
    rename(u, t); meet(1, 0); OK(strstr(names(1), "T1|T1 copy|T2")); OK(!strstr(names(0), "T1 (")); 
    /* deleted, and put back before anyone knew, and after */
    be(1); snprintf(u, sizeof u, "%s/kept", s_root); rename(t, u); meet(1, 0); OK(!strstr(names(0), "T1|"));
    rename(u, t); meet(1, 0); OK(strstr(names(0), "T1|"));
}
/* anything, in any order: in the end all have the same tapes, and then nothing more is written */
static void anything(unsigned seed)
{
    srand(seed);
    s_any = true;
    fresh();
    for (int i = 0; i < 40; i++) {
        const int d = rand() % DEVS, k = rand() % 10;
        playlist_t *l;
        be(d);
        const uint32_t n = playlist_list(s_tapes, &l);
        const char *t = n ? l[rand() % n].name : "";
        char to[20]; snprintf(to, sizeof to, "N%d", rand() % 8);
        switch (rand() % 7) {
        case 0: MIX(d, to, k, (k + 1) % 10); break;
        case 1: if (n) add_song(d, t, k); break;
        case 2: if (n) { playlist_t m; playlist_rename(s_tapes, t, to, &m); } break;
        case 3: if (n && rand() % 3 == 0) playlist_delete(s_tapes, t); break;
        case 4: tape(d, 1 + rand() % 2, k); break;
        case 5: look(d); break;
        default: take(d, (d + 1 + rand() % 2) % DEVS, rand() % 3 ? 1 << 30 : rand() % 3000); tapes_look(false); break;
        }
        free(l);
    }
    for (int i = 0; i < 4; i++) { meet(0, 1); meet(1, 2); meet(2, 0); }
    char sum[DEVS][4000];                                    /* names differ a little from device to device: the songs of all tapes, sorted */
    for (int d = 0; d < DEVS; d++) {
        be(d);
        playlist_t *l;
        const uint32_t n = playlist_list(s_tapes, &l);
        char (*s)[200] = calloc(n + 1, sizeof *s);
        for (uint32_t i = 0; i < n; i++) snprintf(s[i], sizeof *s, "%s", songs(d, l[i].name));
        qsort(s, n, sizeof *s, (int (*)(const void *, const void *))strcmp);
        sum[d][0] = 0;
        for (uint32_t i = 0; i < n; i++) { strcat(sum[d], s[i]); strcat(sum[d], "\n"); }
        free(s); free(l);
    }
    if (strcmp(sum[0], sum[1]) || strcmp(sum[1], sum[2])) { printf("FAIL: seed %u: not the same\n%s--\n%s--\n%s", seed, sum[0], sum[1], sum[2]); s_bad++; }
    const long a = logs(0) + logs(1) + logs(2);
    for (int i = 0; i < 2; i++) { meet(0, 1); meet(1, 2); meet(2, 0); }
    if (logs(0) + logs(1) + logs(2) != a) { printf("FAIL: seed %u: it never ends\n", seed); s_bad++; }
}

/* a file of whatever was on the card, as a board made it: it goes, its edition goes up, and the tapes are written down again */
static void mended(void)
{
    char p[300], b[64] = "";
    fresh();
    tape(0, 3, 1);
    look(0);
    const long had = logs(0);
    snprintf(p, sizeof p, "%s/Sync/%s/tapes.tsv", s_root, DEV[0]);
    FILE *f = fopen(p, "wb"); fputs("\xff\xfbmusic\nand so on\n", f); fclose(f);
    be(0);
    if (access(p, F_OK) == 0) { puts("FAIL: the damaged list is still there"); s_bad++; }
    look(0);
    if (!(f = fopen(p, "rb")) || !fgets(b, sizeof b, f) || strncmp(b, "tape\t", 5) || logs(0) != had) { puts("FAIL: not written again"); s_bad++; }
    if (f) fclose(f);
    snprintf(p, sizeof p, "%s/Sync/%s/edition.txt", s_root, DEV[0]);
    b[0] = 0; if ((f = fopen(p, "rb"))) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    if (atoi(b) != 1) { puts("FAIL: the others aren't told"); s_bad++; }
    be(0); look(0);
    b[0] = 0; if ((f = fopen(p, "rb"))) { if (!fgets(b, sizeof b, f)) b[0] = 0; fclose(f); }
    if (atoi(b) != 1) { puts("FAIL: a good one was thrown away"); s_bad++; }
}

int main(int argc, char **argv)
{
    char *real = realpath(argv[1], NULL);                    /* without a "//" in it */
    snprintf(s_base, sizeof s_base, "%s", real);
    free(real);
    if (argc > 2) { anything((unsigned)atoi(argv[2])); return s_bad != 0; }
    there_and_back();
    both();
    recorded();
    trouble();
    mended();
    for (unsigned i = 1; i <= 60; i++) anything(i);
    if (s_bad) return 1;
    puts("ok");
    return 0;
}
