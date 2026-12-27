/* Songs whose tags say nothing: named by their files and folders. First the rules, then a folder that fills up while the library looks */
#include "lib/path_names.h"
#include "lib/library.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static path_folder_t F;
static path_names_t  N;
static void folder(const char *dir, const char *const *files) { path_folder(&F, dir); for (; *files; files++) path_folder_see(&F, *files); }
#define FOLDER(dir, ...) folder(dir, (const char *const[]){ __VA_ARGS__, NULL })
static void is(int line, const char *file, const char *tag, int track, const char *artist, const char *title, const char *album)
{
    path_names(&F, file, tag, &N);
    if (N.track != track || strcmp(N.artist, artist) || strcmp(N.title, title) || strcmp(N.album, album)) {
        fprintf(stderr, "FAIL line %d: %s: %d | %s | %s | %s\n", line, file, N.track, N.artist, N.title, N.album);
        exit(1);
    }
}
#define IS(...) is(__LINE__, __VA_ARGS__)

static void rules(void)
{
    FOLDER("Music/some band/some band - first album", "some band - first album - 01 - one song.mp3", "some band - first album - 02 - other song.mp3");
    IS("some band - first album - 02 - other song.mp3", "", 2, "some band", "other song", "first album");
    FOLDER("Music/Lamp7", "Lamp 7 - One Song (Some Remix).opus", "Lamp 7 - Two feat. Her.opus", "Other Man - Three.opus", "Third One - Four.opus");
    IS("Lamp 7 - One Song (Some Remix).opus", "", 0, "Lamp 7", "One Song (Some Remix)", "Lamp7");
    IS("Other Man - Three.opus", "", 0, "Other Man", "Three", "Lamp7");
    FOLDER("Music/A Band/An Album", "01 One.mp3", "02 Two (Live).mp3", "03 99 Balloons.mp3");
    IS("02 Two (Live).mp3", "", 2, "A Band", "Two (Live)", "An Album");
    IS("03 99 Balloons.mp3", "", 3, "A Band", "99 Balloons", "An Album");
    /* a mix: the DJ's name stays with the album, one of its songs may be the DJ's own or have no artist */
    FOLDER("Music/a dj/travels", "a dj - 01 - first act - one (club mix).mp3", "a dj - 02 - second act - two.mp3", "a dj - 03 - three.mp3", "a dj - 04 - a dj - four.mp3");
    IS("a dj - 01 - first act - one (club mix).mp3", "", 1, "first act", "one (club mix)", "a dj - travels");
    IS("a dj - 03 - three.mp3", "", 3, "a dj", "three", "a dj - travels");
    IS("a dj - 04 - a dj - four.mp3", "", 4, "a dj", "four", "a dj - travels");
    FOLDER("Music/a dj - night drive", "101 - first act - one.mp3", "102 - second act - two.mp3", "201 - third act - three.mp3");
    IS("201 - third act - three.mp3", "", 201, "third act", "three", "a dj - night drive");
    FOLDER("Music/a dj/a dj (misc)", "first act - one.mp3", "second act - two.mp3");
    IS("first act - one.mp3", "", 0, "first act", "one", "a dj (misc)");
    /* no spaces, and the group's name behind it */
    FOLDER("a_dj-some_album-2001-grp", "01-first_act-one_song-grp.mp3", "02-second_act-two_songs_(a_mix)-grp.mp3");
    IS("02-second_act-two_songs_(a_mix)-grp.mp3", "", 2, "second act", "two songs (a mix)", "a dj - some album");
    FOLDER("x", "big_mix_-_01_-_first_act___one.mp3", "big_mix_-_02_-_second_act___two.mp3");
    IS("big_mix_-_02_-_second_act___two.mp3", "", 2, "second act", "two", "x");
    /* folders that only keep things say nothing; a disc is part of the album above it */
    FOLDER("2020-01-20 Kim's Music/Music", "A Band - A Song.mp3", "99 Balloons.mp3");
    IS("A Band - A Song.mp3", "", 0, "A Band", "A Song", "");
    IS("99 Balloons.mp3", "99 Balloons", 0, "", "99 Balloons", "");
    FOLDER("A Band/The Box/CD2", "1-01 One.mp3", "Track 07.mp3");
    IS("1-01 One.mp3", "", 101, "A Band", "One", "The Box (Disc 2)");
    IS("Track 07.mp3", "", 7, "A Band", "Track 07", "The Box (Disc 2)");
    /* a name that is a number, a title that goes on, and what isn't one */
    FOLDER("misc", "311 - One.mp3", "311 - Two.mp3", "311 - Three.mp3");
    IS("311 - Two.mp3", "", 0, "311", "Two", "");
    FOLDER("A Band/An Album", "One - Live.mp3", "Two.mp3", "Three.mp3");
    IS("One - Live.mp3", "", 0, "A Band", "One - Live", "An Album");
    FOLDER("", "Alone.mp3");
    IS("Alone.mp3", "", 0, "", "Alone", "");
    IS(".mp3", "", 0, "", ".mp3", "");
    CHECK(path_no_name("") && path_no_name("Unknown Album") && path_no_name("Track 12") && path_no_name("AudioTrack 03") && !path_no_name("Track of Time") && !path_no_name("Track"));
    /* whatever a name is made of, and however long */
    static const char bits[] = "- _.()[]0123456789aZ\xc3\xa9/";
    srand(1);
    for (int i = 0; i < 200000; i++) {
        char s[3][300];
        for (int k = 0; k < 3; k++) { const int n = rand() % (i % 50 ? 40 : 299); for (int j = 0; j < n; j++) s[k][j] = bits[rand() % (sizeof bits - 1)]; s[k][n] = 0; }
        path_folder(&F, s[0]); path_folder_see(&F, s[1]); path_folder_see(&F, s[2]);
        path_names(&F, s[1], i & 1 ? s[2] : "", &N);
        CHECK(strlen(N.title) < sizeof N.title && strlen(N.album) < sizeof N.album && strlen(N.artist) < sizeof N.artist);
    }
}

static char s_lib[300], s_idx[300];
static void song(const char *name, int seed)      /* half a second, without tags */
{
    char p[600];
    snprintf(p, sizeof p, "%s/%s", s_lib, name);
    for (char *c = p + strlen(s_lib) + 1; (c = strchr(c, '/')); c++) { *c = 0; mkdir(p, 0755); *c = '/'; }
    uint8_t h[44] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0\x40\x1f\0\0\x80\x3e\0\0\x02\0\x10\0data";
    const uint32_t n = 8000 + (uint32_t)seed * 2, all = n + 36;
    memcpy(h + 4, &all, 4); memcpy(h + 40, &n, 4);
    FILE *f = fopen(p, "wb");
    CHECK(f && fwrite(h, 1, 44, f) == 44);
    for (uint32_t i = 0; i < n / 2; i++) { const int16_t v = (int16_t)(i * (uint32_t)(seed + 3) * 37); fwrite(&v, 2, 1, f); }
    fclose(f);
}
static lib_track_t at(const char *name)
{
    char p[600];
    lib_track_t t;
    snprintf(p, sizeof p, "%s/%s", s_lib, name);
    CHECK(library_get(library_find(p), &t));
    return t;
}

int main(int argc, char **argv)
{
    rules();
    CHECK(argc == 2);
    snprintf(s_lib, sizeof s_lib, "%s/lib", argv[1]);
    snprintf(s_idx, sizeof s_idx, "%s/index.bin", argv[1]);
    mkdir(s_lib, 0755);
    song("a dj/travels/a dj - 01 - first act - one.wav", 1);
    song("a dj/travels/a dj - 03 - a dj - three.wav", 2);
    CHECK(library_init_at(s_lib, s_idx) == 0 && library_count() == 2 && library_probe_count() == 2);
    lib_track_t t = at("a dj/travels/a dj - 01 - first act - one.wav");
    CHECK(t.track_no == 1 && !strcmp(t.title, "one") && !strcmp(t.artist, "first act") && !strcmp(t.album, "travels"));
    const uint64_t song_was = library_song_key(library_find(t.path)), file_was = library_file_key(library_find(t.path));
    CHECK(song_was && file_was);

    /* the next one is by somebody else: a mix after all, and the first ones are told so, as the same songs */
    song("a dj/travels/a dj - 02 - second act - two.wav", 3);
    CHECK(library_scan(NULL) == 0 && library_count() == 3);
    static const char *const f[] = { "a dj/travels/a dj - 01 - first act - one.wav", "a dj/travels/a dj - 02 - second act - two.wav", "a dj/travels/a dj - 03 - a dj - three.wav" };
    for (int i = 0; i < 3; i++) { t = at(f[i]); CHECK(t.track_no == i + 1 && !strcmp(t.album, "a dj - travels")); }
    CHECK(library_song_key(library_find(at(f[0]).path)) == song_was && library_file_key(library_find(at(f[0]).path)) == file_was);

    /* nothing is read twice */
    const uint32_t n = library_probe_count();
    CHECK(library_scan(NULL) == 0 && library_probe_count() == n);
    CHECK(library_init_at(s_lib, s_idx) == 0 && library_count() == 3 && library_probe_count() == 0);
    CHECK(library_song_key(library_find(at(f[0]).path)) == song_was && library_file_key(library_find(at(f[0]).path)) == file_was);

    /* a library from before this: looked through once */
    char mark[400];
    snprintf(mark, sizeof mark, "%s/Tables/names.2", argv[1]);
    CHECK(!remove(mark) && library_init_at(s_lib, s_idx) == 0 && !access(mark, F_OK) && library_count() == 3);
    puts("PATH NAMES OK");
    return 0;
}
