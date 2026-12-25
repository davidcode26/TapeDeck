/* Where a song is from: in its tag, worked out for older recordings, noted for a server's copies, and as shelves. */
#include "lib/library.h"
#include "songs_files.h"
#include "audiofiles/media_read.h"
#include "audiofiles/flac_file.h"
#include "rec/rec_files.h"
#include "audiofiles/wav_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static char s_lib[400], s_p[600];
static const char *at(const char *n) { snprintf(s_p, sizeof s_p, "%s/%s", s_lib, n); return s_p; }
static void make(const char *name, bool flac, const rec_tags_t *g)
{
    char d[600];
    snprintf(d, sizeof d, "%s", at(name));
    *strrchr(d, '/') = 0;
    CHECK(!rf_mkdirs(d));
    static const int16_t z[960];
    const wav_fmt_t f = { 48000, 1, 16, false };
    if (flac) { flac_writer_t *w = flac_open(at(name), &f, g); CHECK(w && !flac_write(w, z, sizeof z) && !flac_close(w, g)); }
    else { wav_writer_t *w = wav_open(at(name), &f); CHECK(w && !wav_write(w, z, sizeof z) && !wav_close(w, g)); }
}
static int from(const char *name) { lib_track_t t; const uint32_t id = library_find(at(name)); return library_get(id, &t) ? t.from : -1; }
static void all_right(void)
{
    CHECK(from("a/r/radio.flac") == FROM_RADIO && from("a/l/live.wav") == FROM_LIVE && from("a/b/bt.flac") == FROM_BLUETOOTH);
    CHECK(from("a/l/oldlive.wav") == FROM_LIVE && from("a/b/oldbt.flac") == FROM_BLUETOOTH && from("x/y/theirs.flac") == FROM_IMPORTED && from("x/y/edited.wav") == FROM_IMPORTED);
    CHECK(from("s/s/copy.flac") == FROM_SERVER);
}
int main(int argc, char **argv)
{
    CHECK(argc == 2);
    char idx[500], c[1300];
    snprintf(s_lib, sizeof s_lib, "%s/Library", argv[1]);
    snprintf(idx, sizeof idx, "%s/index.bin", argv[1]);
#define G(t, ...) &(rec_tags_t){ .title = t, .artist = "A", .album = "B", .encoder = "Tape Deck 0.2", __VA_ARGS__ }
    make("a/r/radio.flac", true, G("radio", .source = "KFJC", .from = "radio"));
    make("a/l/live.wav", false, G("live", .source = "Zoom", .from = "live"));
    make("a/b/bt.flac", true, G("bt", .source = "a phone", .from = "bluetooth"));
    make("a/l/oldlive.wav", false, G("oldlive", .genre = "Field Recording"));
    make("a/b/oldbt.flac", true, G("oldbt", .source = "a phone"));
    make("x/y/edited.wav", false, G("edited", .from = "imported"));
    make("x/y/theirs.flac", true, &(rec_tags_t){ .title = "theirs", .artist = "X", .encoder = "Another", .genre = "Field Recording" });
    CHECK(!library_init_at(s_lib, idx) && library_count() == 7);
    make("s/s/copy.flac", true, &(rec_tags_t){ .title = "copy", .artist = "S", .encoder = "Another" });
    CHECK(library_add_copied(at("s/s/copy.flac")) != LIB_NONE);
    all_right();

    /* the shelves, in their order, and all songs on them */
    lib_shelf_t sh;
    static const char *const names[] = { "Radio", "Music server", "Bluetooth", "Imported", "Live" };
    static const uint32_t many[] = { 1, 1, 2, 2, 2 };
    CHECK(library_shelf_shown(LIB_BY_ORIGIN, &sh) && sh.ng == 5 && sh.n == 8);
    for (uint32_t i = 0; i < 5; i++) { uint32_t n; CHECK(library_shelf_songs(&sh, i, &n) && n == many[i] && !strcmp(library_shelf_name(&sh, i, LIB_ROOM), names[i])); }
    library_shelf_free(&sh);

    CHECK(!library_init_at(s_lib, idx) && library_probe_count() == 0); all_right();                     /* from the index */
    songs_forget(idx);
    CHECK(!library_init_at(s_lib, idx) && library_probe_count() == 8); all_right();      /* and without it */

    /* an index from before: the songs keep their ids, each file is looked into once */
    uint32_t ids[8]; static const char *const all[] = { "a/r/radio.flac", "a/l/live.wav", "a/b/bt.flac", "a/l/oldlive.wav", "a/b/oldbt.flac", "x/y/theirs.flac", "x/y/edited.wav", "s/s/copy.flac" };
    for (int i = 0; i < 8; i++) ids[i] = library_find(at(all[i]));
    old_index_t o;                                 /* without where from, and the IDs */
    lib_track_t t;
    uint32_t last = 0;
    for (int i = 0; i < 8; i++) if (ids[i] > last) last = ids[i];
    songs_forget(idx);
    CHECK(old_index_begin(&o, idx, 3));
    for (uint32_t id = 0; id <= last; id++) old_index_song(&o, library_get(id, &t) ? &t : NULL, NULL, 0, 0);
    CHECK(old_index_end(&o));
    CHECK(!library_init_at(s_lib, idx) && library_count() == 8 && library_probe_count() == 8); all_right();
    for (int i = 0; i < 8; i++) CHECK(library_find(at(all[i])) == ids[i]);
    CHECK(access(idx, F_OK));                      /* it is in the table now */
    CHECK(!library_init_at(s_lib, idx) && library_probe_count() == 0); all_right();

    /* a station's songs are one album, though each lies in its artist's folder; others need the same folder too */
#define R(t, who, f) &(rec_tags_t){ .title = t, .artist = who, .album = "KIIS", .encoder = "Tape Deck 0.2", .from = f }
    make("One/KIIS/c.flac", true, R("c", "One", "radio")); make("Two/KIIS/a.flac", true, R("a", "Two", "radio")); make("Three/KIIS/b.wav", false, R("b", "Three", "radio"));
    make("Four/KIIS/d.flac", true, R("d", "Four", "bluetooth")); make("Five/KIIS/e.flac", true, R("e", "Five", "bluetooth"));
    CHECK(library_scan(NULL) == 0 && library_count() == 13 && library_shelf(LIB_BY_ALBUM, NULL, 0, &sh));
    uint32_t kiis = 0, alone = 0;
    for (uint32_t i = 0; i < sh.ng; i++) {
        uint32_t k; const uint32_t *in = library_shelf_songs(&sh, i, &k);
        if (strcmp(library_shelf_name(&sh, i, LIB_ROOM), "KIIS")) continue;
        if (k == 1) { alone++; continue; }
        kiis++; CHECK(k == 3 && in[0] == library_find(at("Two/KIIS/a.flac")) && in[1] == library_find(at("Three/KIIS/b.wav")) && in[2] == library_find(at("One/KIIS/c.flac")));
    }
    CHECK(kiis == 1 && alone == 2); library_shelf_free(&sh);
    snprintf(c, sizeof c, "sources: ok"); puts(c);

    /* soundscapes have a shelf of their own, also when the index had them as imported */
    FILE *f = fopen(at("x/y/sea.scape"), "wb"); CHECK(f && fputs("scene = surf\ntitle = Sea\nlength = 7 days\n", f) >= 0 && !fclose(f));
    CHECK(library_add(at("x/y/sea.scape")) != LIB_NONE && from("x/y/sea.scape") == FROM_SCAPE);
    CHECK(library_shelf_shown(LIB_BY_ORIGIN, &sh) && sh.ng == 6 && !strcmp(library_shelf_name(&sh, 5, LIB_ROOM), "Soundscapes")); library_shelf_free(&sh);
    const uint32_t sea = library_find(at("x/y/sea.scape"));
    CHECK(old_index_begin(&o, idx, 4));
    for (uint32_t id = 0; id <= sea; id++) {
        const bool is = library_get(id, &t);
        if (id == sea) t.from = FROM_IMPORTED;
        old_index_song(&o, is ? &t : NULL, NULL, 0, 0);
    }
    CHECK(old_index_end(&o));
    char tb[700];
    remove(songs_file(idx, "songs.tbl", tb, sizeof tb)); remove(songs_file(idx, "songs.notes", tb, sizeof tb));
    CHECK(!library_init_at(s_lib, idx) && from("x/y/sea.scape") == FROM_SCAPE); all_right();
    return 0;
}
