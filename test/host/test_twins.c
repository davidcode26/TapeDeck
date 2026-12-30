/* One song, several files: IDs, what plays, play counts, origins, and history of several devices:  test_twins DIR  (TZ must be UTC) */
#include "shape.h"
#include "lib/history.h"
#include "lib/plays.h"
#include "lib/library.h"
#include "songs_files.h"
#include "songid/song_id.h"
#include "audiofiles/media_read.h"
#include "audiofiles/flac_file.h"
#include "audiofiles/wav_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
extern time_t hist_test_now;
extern uint32_t hist_test_up;
static char root[300], lib[340], idx[340];
static const char *at(const char *rel) { static char p[4][600]; static int k; char *o = p[k++ & 3]; snprintf(o, 600, "%s/%s", lib, rel); return o; }

static void make(const char *rel, bool flac, uint32_t ms, const rec_tags_t *g)
{
    char cmd[1300];
    snprintf(cmd, sizeof cmd, "mkdir -p \"$(dirname '%s')\"", at(rel));
    CHECK(system(cmd) == 0);
    static const uint8_t z[8000 * 2];
    const wav_fmt_t f = { .rate = 8000, .channels = 1, .bits = 16 };
    size_t left = (size_t)ms * 16;                 /* 8,000 samples a second */
    if (flac) {
        flac_writer_t *w = flac_open(at(rel), &f, g); CHECK(w);
        for (; left; left -= left < sizeof z ? left : sizeof z) CHECK(flac_write(w, z, left < sizeof z ? left : sizeof z) == 0);
        CHECK(flac_close(w, g) == 0);
    } else {
        wav_writer_t *w = wav_open(at(rel), &f); CHECK(w);
        for (; left; left -= left < sizeof z ? left : sizeof z) CHECK(wav_write(w, z, left < sizeof z ? left : sizeof z) == 0);
        CHECK(wav_close(w, g) == 0);
    }
}
#define T(t, a, b, ...) &(rec_tags_t){ .title = t, .artist = a, .album = b, .encoder = "Another", __VA_ARGS__ }
#define OURS(t, a, b, ...) &(rec_tags_t){ .title = t, .artist = a, .album = b, .encoder = "Tape Deck 0.2", __VA_ARGS__ }

static char tr[SONG_ID_TEXT], fi[FILE_ID_TEXT];
static const char *track(const char *rel) { static char o[4][SONG_ID_TEXT]; static int k; library_ids(at(rel), tr, fi); CHECK(strlen(tr) == 36 && strlen(fi) == 16); return strcpy(o[k++ & 3], tr); }
static const char *file(const char *rel) { static char o[4][FILE_ID_TEXT]; static int k; track(rel); return strcpy(o[k++ & 3], fi); }
static uint32_t songs(lib_by_t by, uint32_t *first) { lib_shelf_t s; CHECK(library_shelf_shown(by, &s)); if (first) *first = s.n ? s.ids[0] : LIB_NONE; const uint32_t n = s.n; library_shelf_free(&s); return n; }
static uint32_t plays(const char *rel) { static lib_track_t t; CHECK(library_get(library_find(at(rel)), &t)); return t.plays; }
static int lines(void)
{
    char c[400]; snprintf(c, sizeof c, "%s/Sync/kitchen-3f2a/songs.tsv", root);
    FILE *f = fopen(c, "rb"); CHECK(f);
    int n = 0, ch; while ((ch = fgetc(f)) != EOF) n += ch == '\n';
    fclose(f);
    CHECK(SHAPE(c, "#file\ttrack\tms\tsize\thow\tfrom\twhen\ttitle\tartist\talbum\tpath", SHAPE_ID "\t" SHAPE_UUID "\t[0-9]+\t[0-9]+\t[a-z ]*(\t" SHAPE_TEXT "){5}\t[^\t/][^\t]*"));
    return n;
}
/* the whole history, and then the table of it: both must give every song the same count and the same last time */
static void all_plays(void)
{
    static uint32_t n[1000];
    lib_track_t t;
    library_unheard();
    history_played_all(library_heard, NULL);
    library_heard_done();
    for (uint32_t i = 0; i < 1000; i++) n[i] = library_get(i, &t) ? t.plays : 0;
    for (int k = 0; k < 2; k++) {
        CHECK(plays_all(library_unheard, library_played));
        library_heard_done();
        for (uint32_t i = 0; i < 1000; i++) CHECK((library_get(i, &t) ? t.plays : 0) == n[i]);
    }
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    char p[700], c[1500];
    snprintf(root, sizeof root, "%s", argv[1]); snprintf(lib, sizeof lib, "%s/Library", root); snprintf(idx, sizeof idx, "%s/index.bin", root);
    snprintf(p, sizeof p, "%s/device.txt", root); FILE *f = fopen(p, "wb"); CHECK(f && fputs("kitchen-3f2a\n", f) >= 0 && !fclose(f));

    /* a song as FLAC, as a WAV with other names for its files, a little shorter, and cut short; and others that only look like it */
    make("a/Blue.flac", true, 24000, T("Blue", "Miles", "Kind"));
    make("b/03 x.wav", false, 26000, T("blue", "MILES", "Kind"));               /* rounds to 30 s where the other makes 20 */
    make("c/Blue live.wav", false, 60000, T("Blue", "Miles", "Kind"));
    make("d/Blue.wav", false, 24000, T("Blue", "Miles", "Best Of"));
    make("e/Track 01.wav", false, 24000, T("Track 01", "Unknown Artist", "")); make("f/Track 01.wav", false, 24000, T("Track 01", "Unknown Artist", ""));
    /* two takes with one name, and one without */
    make("m/one.wav", false, 24000, OURS("Rehearsal", "Me", "Tape 01", .from = "live", .source = "Zoom", .recorded = "2026-12-22T10:30:05"));
    make("m/two.wav", false, 24000, OURS("Rehearsal", "Me", "Tape 01", .from = "live", .source = "Zoom", .recorded = "2026-12-22T11:30:05"));
    CHECK(library_init_at(lib, idx) == 0 && library_count() == 8);
    CHECK(!strcmp(track("a/Blue.flac"), track("b/03 x.wav")) && strcmp(file("a/Blue.flac"), file("b/03 x.wav")));
    CHECK(strcmp(track("a/Blue.flac"), track("c/Blue live.wav")) && strcmp(track("a/Blue.flac"), track("d/Blue.wav")) && strcmp(track("e/Track 01.wav"), track("f/Track 01.wav")) && strcmp(track("m/one.wav"), track("m/two.wav")));
    CHECK(lines() == 1 + 8);

    /* shown once, the lossless one of the two that is smaller for its size on the card second; every file for the workbench */
    const uint32_t flac = library_find(at("a/Blue.flac")), wav = library_find(at("b/03 x.wav"));
    uint32_t *g, q[16];
    CHECK(songs(LIB_BY_SONG, NULL) == 7 && library_files(flac, &g) == 2 && g[0] == wav && g[1] == flac); free(g);
    CHECK(library_files(library_find(at("c/Blue live.wav")), &g) == 1); free(g);
    lib_shelf_t s; CHECK(library_shelf(LIB_BY_SONG, NULL, 0, &s) && s.n == 8); library_shelf_free(&s);
    uint32_t n = library_queue(q, 16, false, 0, LIB_NONE); CHECK(n == 7);
    n = library_queue(q, 16, false, 0, flac); CHECK(n == 7);                      /* this very file was asked for: it, and not the other */
    int nf = 0, nw = 0; for (uint32_t i = 0; i < n; i++) { nf += q[i] == flac; nw += q[i] == wav; }
    CHECK(nf == 1 && nw == 0 && library_find_track(track("a/Blue.flac")) == wav && library_find_track("") == LIB_NONE);

    /* from the index; without it, from the list; and a file that was moved and renamed meanwhile is still itself */
    char t0[SONG_ID_TEXT], f0[FILE_ID_TEXT], f1[FILE_ID_TEXT], f2[FILE_ID_TEXT], t2[SONG_ID_TEXT];
    strcpy(t0, track("a/Blue.flac")); strcpy(f0, file("a/Blue.flac")); strcpy(f1, file("e/Track 01.wav")); strcpy(f2, file("m/one.wav")); strcpy(t2, track("e/Track 01.wav"));
    CHECK(library_init_at(lib, idx) == 0 && !library_probe_count() && !strcmp(f0, file("a/Blue.flac")) && !strcmp(t0, track("a/Blue.flac")) && lines() == 9);
    songs_forget(idx);
    CHECK(library_init_at(lib, idx) == 0 && library_probe_count() == 8 && !strcmp(f0, file("a/Blue.flac")) && !strcmp(f1, file("e/Track 01.wav")) && !strcmp(t2, track("e/Track 01.wav")) && lines() == 9);
    mkdir(at("z"), 0755); CHECK(!rename(at("e/Track 01.wav"), at("z/other.wav")) && !rename(at("a/Blue.flac"), at("z/b.flac")) && library_scan(NULL) == 0 && library_count() == 8);
    CHECK(!strcmp(f1, file("z/other.wav")) && !strcmp(t2, track("z/other.wav")) && !strcmp(f0, file("z/b.flac")) && lines() == 11);
    /* a copy is another file of the same song */
    snprintf(c, sizeof c, "cp '%s' '%s'", at("z/b.flac"), at("z/copy.flac")); CHECK(!system(c) && library_scan(NULL) == 0);
    CHECK(strcmp(f0, file("z/copy.flac")) && !strcmp(t0, track("z/copy.flac")) && songs(LIB_BY_SONG, NULL) == 7);
    /* moved and copied before anyone looked: one of the two is still itself */
    snprintf(c, sizeof c, "cp '%s' '%s' && mv '%s' '%s'", at("z/b.flac"), at("z/k1.flac"), at("z/b.flac"), at("z/k2.flac")); CHECK(!system(c) && library_scan(NULL) == 0);
    CHECK(strcmp(file("z/k1.flac"), file("z/k2.flac")) && (!strcmp(f0, file("z/k1.flac")) || !strcmp(f0, file("z/k2.flac"))) && strcmp(f0, file("z/copy.flac")));
    snprintf(c, sizeof c, "rm '%s' && mv '%s' '%s'", at("z/k1.flac"), at("z/k2.flac"), at("z/b.flac")); CHECK(!system(c) && library_scan(NULL) == 0);
    /* the workbench: taken out and put back it is itself; converted the same song, with effects another */
    CHECK(library_remove(at("m/one.wav")) && library_add(at("m/one.wav")) != LIB_NONE && !strcmp(f2, file("m/one.wav")));
    make("m/one.flac", true, 24000, T("Something else", "Me", "Tape 01")); CHECK(library_add(at("m/one.flac")) != LIB_NONE && strcmp(track("m/one.flac"), track("m/one.wav")));
    library_made_from(at("m/one.flac"), at("m/one.wav"), true); CHECK(!strcmp(track("m/one.flac"), track("m/one.wav")));
    make("m/one (edited).wav", false, 24000, OURS("Rehearsal", "Me", "Tape 01", .from = "live", .source = "Zoom", .recorded = "2026-12-22T10:30:05"));
    CHECK(library_add(at("m/one (edited).wav")) != LIB_NONE); library_made_from(at("m/one (edited).wav"), at("m/one.wav"), false);
    CHECK(strcmp(track("m/one (edited).wav"), track("m/one.wav")));
    char t3[SONG_ID_TEXT]; strcpy(t3, track("m/one (edited).wav"));
    CHECK(library_init_at(lib, idx) == 0 && !library_probe_count() && !strcmp(t3, track("m/one (edited).wav")) && !strcmp(track("m/one.flac"), track("m/one.wav")));
    songs_forget(idx);
    CHECK(library_init_at(lib, idx) == 0 && !strcmp(t3, track("m/one (edited).wav")) && !strcmp(track("m/one.flac"), track("m/one.wav")));

    /* how it came: of the song, written once, whatever is made of it, also when the first file is gone */
    lib_origin_t o;
    CHECK(library_origin(library_find(at("m/one.flac")), &o) && o.what == FROM_LIVE && !strcmp(o.from, "Zoom") && !strcmp(o.when, "2026-12-22T10:30:05") && !strcmp(o.device, "kitchen-3f2a"));
    CHECK(!remove(at("m/one.wav")) && library_scan(NULL) == 0 && library_origin(library_find(at("m/one.flac")), &o) && !strcmp(o.from, "Zoom"));
    CHECK(library_origin(library_find(at("c/Blue live.wav")), &o) && o.what == FROM_IMPORTED && !o.when[0]);                    /* was there at the first look */
    make("n/new.wav", false, 24000, T("New", "N", "")); CHECK(library_scan(NULL) == 0 && library_origin(library_find(at("n/new.wav")), &o) && strlen(o.when) == 19);

    /* another title in the tags of somebody else's file: another song in the same file */
    char fn[FILE_ID_TEXT], tn[SONG_ID_TEXT]; strcpy(fn, file("n/new.wav")); strcpy(tn, track("n/new.wav"));
    make("n/new.wav", false, 24000, T("Newer", "N", "")); CHECK(library_scan(NULL) == 0 && !strcmp(fn, file("n/new.wav")) && strcmp(tn, track("n/new.wav")));

    /* history from before there were IDs, this device's, and another's: one month, by time; every file of a song has all its plays */
    snprintf(p, sizeof p, "%s/History", root); mkdir(p, 0755); snprintf(p, sizeof p, "%s/History/2026-12.tsv", root);
    f = fopen(p, "wb"); CHECK(f);
    fprintf(f, "2026-12-01\t10:00:00\tplayed\t24\tNewer\tN\t\tLibrary/a/was here.wav\n");              /* moved since: by its names */
    fprintf(f, "2026-12-01\t11:00:00\tadded\t24\tBlue\tMiles\tKind\tLibrary/a/Blue.flac\tRoad trip\n");
    fprintf(f, "2026-12-01\t12:00:00\tplayed\t24\tGone\tNobody\t\tLibrary/gone.flac\n");
    CHECK(!fclose(f));
    snprintf(p, sizeof p, "%s/Sync/phone-91bc", root); mkdir(p, 0755); snprintf(p, sizeof p, "%s/Sync/phone-91bc/2026-12.tsv", root);
    f = fopen(p, "wb"); CHECK(f);
    fprintf(f, "2026-12-03\t10:00:00\tplayed\t24\tBleu\tM.\t\tLibrary/elsewhere.m4a\t\t%s\t0123456789abcdef\t24000\n", t0);
    fprintf(f, "2026-12-09\t10:00:00\tplayed\t2"); CHECK(!fclose(f));                                        /* torn off */
    history_init(root); plays_init(root); history_ids(library_ids); history_on_played(library_heard);
    hist_test_now = 1796464800;                                                                             /* 2026-12-05 10:00 */
    all_plays(); CHECK(plays("z/b.flac") == 1 && plays("b/03 x.wav") == 1 && plays("z/copy.flac") == 1 && plays("n/new.wav") == 1);
    history_play_start("Blue", "Miles", "Kind", at("b/03 x.wav"), 26000); for (uint32_t i = 1; i <= 20; i++) history_play_pos(i * 1000);
    history_play_end(); CHECK(plays("z/b.flac") == 2);
    history_play_start("KEXP", "", "KEXP", "", 0); for (uint32_t i = 1; i <= 40; i++) history_play_pos(i * 1000);
    history_play_end(); CHECK(plays("z/b.flac") == 2);
    history_added("Blue", "Miles", "Kind", at("z/b.flac"), 24000, "Kind");
    all_plays(); CHECK(plays("z/b.flac") == 2 && plays("c/Blue live.wav") == 0);
    hist_month_t m;
    CHECK(history_month(2026, 12, &m) && m.n == 7);
    static const char *const want[] = { "Newer", "Blue", "Gone", "Bleu" };
    for (int i = 0; i < 4; i++) CHECK(!strcmp(history_text(&m, (uint32_t)i, HIST_TITLE), want[i]));
    CHECK(!*history_text(&m, 0, HIST_TRACK) && !*history_text(&m, 1, HIST_FILE) && !strcmp(history_added_of(&m, 1), "Road trip") && !strcmp(history_text(&m, 3, HIST_TRACK), t0) && !strcmp(history_text(&m, 3, HIST_FILE), "0123456789abcdef"));
    CHECK(!strcmp(history_text(&m, 4, HIST_TRACK), t0) && !strcmp(history_text(&m, 4, HIST_FILE), file("b/03 x.wav")) && !*history_text(&m, 5, HIST_TRACK) && !strcmp(history_added_of(&m, 6), "Kind"));
    history_month_free(&m);

    /* most played: often first, then the last heard; what never was isn't there */
    uint32_t top;
    CHECK(songs(LIB_BY_PLAYS, &top) == 2 && top == library_find(at("b/03 x.wav")));
    for (int k = 0; k < 4; k++) { hist_test_now += 100; history_play_start("Blue", "Miles", "Kind", at("c/Blue live.wav"), 60000); for (uint32_t i = 1; i <= 40; i++) history_play_pos(i * 1000); history_play_end(); }
    CHECK(songs(LIB_BY_PLAYS, &top) == 3 && top == library_find(at("c/Blue live.wav")) && plays("c/Blue live.wav") == 4);
    const uint32_t before = plays("z/b.flac");
    CHECK(library_init_at(lib, idx) == 0); all_plays(); CHECK(plays("z/b.flac") == before && plays("c/Blue live.wav") == 4 && songs(LIB_BY_PLAYS, &top) == 3);

    /* a server has it too, and more often heard of there */
    lib_track_t sv = { .duration_ms = 23000, .format = MF_MP3, .size = 5 };
    snprintf(sv.path, sizeof sv.path, LIB_SERVED "k/1"); snprintf(sv.title, sizeof sv.title, "Blue"); snprintf(sv.artist, sizeof sv.artist, "Miles"); snprintf(sv.album, sizeof sv.album, "Kind");
    n = songs(LIB_BY_SONG, NULL);
    library_serve_begin(); CHECK(library_serve(&sv, 1) == 1); library_serve_end();
    CHECK(songs(LIB_BY_SONG, NULL) == n && library_files(library_find(at("z/b.flac")), &g) == 4 && library_served(g[3])); free(g);
    { lib_track_t *u = malloc(sizeof *u); CHECK(library_get(library_find(sv.path), u) && u->plays == before); free(u); }
    /* a karaoke copy: the same song, known by its names; beside it nowhere but on its own shelf, and it plays when it is asked for or alone */
    n = songs(LIB_BY_SONG, NULL);
    const uint32_t albums = songs(LIB_BY_ALBUM, NULL), from = songs(LIB_BY_ORIGIN, NULL);
    make("c/Blue live.karaoke.flac", true, 60010, OURS("Blue", "Miles", "Kind" MEDIA_KARAOKE, .from = "karaoke")); make("k/Solo.karaoke.flac", true, 24000, OURS("Solo", "Miles", "Kind" MEDIA_KARAOKE, .from = "karaoke"));
    CHECK(library_scan(NULL) == 0 && !strcmp(track("c/Blue live.wav"), track("c/Blue live.karaoke.flac")) && strcmp(track("z/b.flac"), track("c/Blue live.karaoke.flac")));
    for (int k = 0; k < 2; k++) {                                              /* as it came, and from the tables */
        const uint32_t live = library_find(at("c/Blue live.wav")), sung = library_find(at("c/Blue live.karaoke.flac")), solo = library_find(at("k/Solo.karaoke.flac"));
        CHECK(library_files(live, &g) == 2 && g[0] == live && g[1] == sung); free(g);
        CHECK(library_karaoke(live) == sung && library_karaoke(sung) == sung && library_karaoke(library_find(at("z/b.flac"))) == LIB_NONE && library_aside(sung) && !library_aside(solo) && !library_aside(live));
        CHECK(!strcmp(library_from_name(sung), "Karaoke") && !strcmp(library_from_name(live), "Imported"));
        CHECK(songs(LIB_BY_SONG, NULL) == n + 1 && songs(LIB_BY_ALBUM, NULL) == albums + 1 && songs(LIB_BY_ORIGIN, NULL) == from + 2);
        lib_all_t *a = library_by(LIB_BY_ORIGIN); uint32_t id, nk = 0; while (library_all_next(a, &id)) nk += !strcmp(library_from_name(id), "Karaoke"); library_all_free(a); CHECK(nk == 2);
        a = library_by(LIB_BY_ALBUM); nk = 0; while (library_all_next(a, &id)) nk += !strcmp(library_from_name(id), "Karaoke"); library_all_free(a); CHECK(nk == 1);
        n = library_queue(q, 16, false, 0, sung); nk = 0; for (uint32_t i = 0; i < n; i++) nk += q[i] == live || q[i] == sung; CHECK(nk == 1); n = songs(LIB_BY_SONG, NULL) - 1;
        library_unserve(); CHECK(library_init_at(lib, idx) == 0);
        library_serve_begin(); CHECK(library_serve(&sv, 1) == 1); library_serve_end();
    }
    CHECK(!remove(at("c/Blue live.wav")) && library_scan(NULL) == 0 && !library_aside(library_find(at("c/Blue live.karaoke.flac"))) && songs(LIB_BY_SONG, NULL) == n + 1);
    /* a server's, known by the name of its album: beside the server's own song */
    lib_track_t so[2] = { sv, sv }; so[0].mtime = so[1].mtime = 100; so[1].format = MF_OPUS; so[1].size = 9; snprintf(so[1].path, sizeof so[1].path, LIB_SERVED "k/2");
    for (int i = 0; i < 2; i++) { snprintf(so[i].title, sizeof so[i].title, "Far"); snprintf(so[i].album, sizeof so[i].album, "Off%s", i ? MEDIA_KARAOKE : ""); so[i].path[strlen(so[i].path) - 1] += 5; }
    library_serve_begin(); CHECK(library_serve(so, 2) == 2); library_serve_end();
    CHECK(library_find(so[0].path) != LIB_NONE && library_find(so[1].path) != LIB_NONE); CHECK(!strcmp(library_from_name(library_find(so[1].path)), "Karaoke"));
    CHECK(library_files(library_find(so[0].path), &g) == 2); free(g);
    CHECK(library_karaoke(library_find(so[0].path)) == library_find(so[1].path)); CHECK(library_aside(library_find(so[1].path)));
    CHECK(history_clear() && history_month(2026, 12, &m) && !m.n); history_month_free(&m);
    /* "Cure" and "The Cure" are one artist, named the way most of the songs have it: as they come, from the tables, and when that changes */
    make("t/1.wav", false, 24000, T("One", "Cure", "Wish")); make("t/2.wav", false, 24000, T("Two", "The Cure", "Wish")); make("u/3.wav", false, 24000, T("Three", "The Cure", "Faith"));
    make("u/4.wav", false, 24000, T("Four", "Curettes", "Faith")); make("u/5.wav", false, 24000, T("Five", "The The", "Dusk"));
    CHECK(library_scan(NULL) == 0);
    for (int k = 0; k < 3; k++) {
        const uint32_t one = library_find(at("t/1.wav")), two = library_find(at("t/2.wav"));
        const char *is = k < 2 ? "The Cure" : "Cure";
        lib_shelf_t s; int cures = 0; uint32_t in = 0; lib_track_t *u = malloc(sizeof *u);
        if (k < 2) CHECK(library_shelf_shown(LIB_BY_ARTIST, &s)); else CHECK(library_shelf(LIB_BY_ARTIST, NULL, 0, &s));
        for (uint32_t i = 0; i < s.ng; i++) if (library_same_name(library_shelf_name(&s, i, LIB_ROOM), "cure")) { cures++; library_shelf_songs(&s, i, &in); CHECK(!strcmp(library_shelf_name(&s, i, LIB_ROOM), is)); }
        library_shelf_free(&s);
        CHECK(cures == 1 && in == (k < 2 ? 3u : 5u) && library_text(one, LIB_ARTIST) == library_text(two, LIB_ARTIST) && !strcmp(library_text(one, LIB_ARTIST), is));
        CHECK(library_get(one, u) && !strcmp(u->artist, is) && library_together(LIB_BY_ARTIST, one, two)); free(u);
        CHECK(library_find_song("Cure", "Two") == two && library_find_song("The Cure", "One") == one && library_find_song("The Cure", "Four") == LIB_NONE);
        CHECK(!strcmp(library_text(library_find(at("u/4.wav")), LIB_ARTIST), "Curettes") && !strcmp(library_text(library_find(at("u/5.wav")), LIB_ARTIST), "The The"));
        if (!k) { CHECK(library_init_at(lib, idx) == 0 && !library_probe_count()); CHECK(!strcmp(library_text(library_find(at("t/1.wav")), LIB_ARTIST), is)); }
        else if (k == 1) { make("t/6.wav", false, 24000, T("Six", "Cure", "Wish")); make("t/7.wav", false, 24000, T("Seven", "Cure", "Wish")); CHECK(library_scan(NULL) == 0); }
    }
    puts("test_twins OK");
    return 0;
}
