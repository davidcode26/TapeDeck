/* Host test for src/rec/rec_files.c:  test_files TMPDIR */
#include "rec/rec_files.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
#define SAN(in, exp) do { char b[128]; rf_sanitize(b, sizeof b, in, "Fallback"); \
    if (strcmp(b, exp)) { fprintf(stderr, "FAIL sanitize(%s) = [%s], want [%s]\n", in, b, exp); return 1; } } while (0)

/* FatFs has another answer than a Mac for the card's own folder ("/sdcard", here the first in the path): EINVAL, not EEXIST */
#undef mkdir
int mkdir(const char *path, mode_t mode);
int card_mkdir(const char *path, mode_t mode)
{
    if (strrchr(path, '/') == path) { errno = EINVAL; return -1; }
    return mkdir(path, mode);
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    SAN("AC/DC: Live?", "AC_DC_ Live_");
    SAN("  ..hidden. ", "hidden");
    SAN("Beyoncé – Déjà Vu", "Beyoncé – Déjà Vu");
    SAN("", "Fallback");
    SAN("...", "Fallback");
    SAN("tab\there", "tab here");
    SAN("bad \xff byte", "bad _ byte");
    /* what only looks like UTF-8: the card refuses such names. Real emoji and the last character are fine */
    SAN("a\xc0\xaf" "b", "a__b");
    SAN("\xed\xa0\xbd\xed\xb8\x80 hi", "______ hi");
    SAN("\xe0\x80\xaf", "___");
    SAN("\xf0\x80\x80\xaf", "____");
    SAN("\xf4\x90\x80\x80", "____");
    SAN("\xf0\x9f\x98\x80 \xf4\x8f\xbf\xbf \xed\x9f\xbf", "\xf0\x9f\x98\x80 \xf4\x8f\xbf\xbf \xed\x9f\xbf");
    /* truncation never splits a multi-byte character */
    char longs[200] = { 0 };
    for (int i = 0; i < 60; i++) strcat(longs, "é");   /* 120 bytes */
    char b[128];
    rf_sanitize(b, sizeof b, longs, "x");
    CHECK(strlen(b) == RF_NAME_MAX);

    char dir[256], p[300];
    snprintf(dir, sizeof dir, "%s/Library/The Dial Tones/FM Summer", argv[1]);
    CHECK(rf_mkdirs(dir) == 0);
    CHECK(rf_mkdirs(dir) == 0);   /* idempotent */
    CHECK(rf_mkdirs("/not_a_card/x/y") != 0);
    CHECK(rf_unique_path(p, sizeof p, dir, "03 Midnight Static", "m4a") == 0);
    CHECK(strstr(p, "/03 Midnight Static.m4a"));
    CHECK(rf_write_file(p, "x", 1) == 0);
    CHECK(rf_unique_path(p, sizeof p, dir, "03 Midnight Static", "m4a") == 0);
    CHECK(strstr(p, "/03 Midnight Static (2).m4a"));

    /* the first free number of an album: a gap is filled before it goes on behind the last one */
    snprintf(dir, sizeof dir, "%s/Library/Numbers", argv[1]);
    CHECK(rf_free_number(dir) == 1 && rf_mkdirs(dir) == 0 && rf_free_number(dir) == 1);
    static const struct { const char *name; unsigned next; } NO[] = { { "01 One.m4a", 2 }, { "02 Two.opus", 3 }, { "04 Four.m4a", 3 }, { "cover.jpg", 3 }, { "7 Seconds.m4a", 3 }, { "1999.m4a", 3 }, { "1984 x.m4a", 3 }, { "00 x.m4a", 3 }, { "03 Three.m4a", 5 }, { "100 Hundred.m4a", 5 } };
    for (size_t i = 0; i < sizeof NO / sizeof *NO; i++) { snprintf(p, sizeof p, "%s/%s", dir, NO[i].name); CHECK(rf_write_file(p, "x", 1) == 0); CHECK(rf_free_number(dir) == NO[i].next); }
    snprintf(p, sizeof p, "%s/01 One.m4a", dir); CHECK(remove(p) == 0 && rf_free_number(dir) == 1);
    for (unsigned i = 1; i < 1000; i++) { snprintf(p, sizeof p, "%s/%02u y.m4a", dir, i); CHECK(rf_write_file(p, "x", 1) == 0); }
    CHECK(rf_free_number(dir) == 0);

    snprintf(p, sizeof p, "%s/Tape 07.m3u8", argv[1]);
    CHECK(rf_m3u_append(p, "../Library/a.m4a", 221, "A", "T1") == 0);
    CHECK(rf_m3u_append(p, "../Library/b.m4a", 199, "B", "T2") == 0);
    FILE *f = fopen(p, "r"); char all[256] = { 0 }; fread(all, 1, sizeof all - 1, f); fclose(f);
    CHECK(!strcmp(all, "#EXTM3U\n#EXTINF:221,A - T1\n../Library/a.m4a\n#EXTINF:199,B - T2\n../Library/b.m4a\n"));

    /* a title can't add a song of its own; a thousand of the same name still find a place */
    snprintf(p, sizeof p, "%s/Tape 08.m3u8", argv[1]); remove(p);
    CHECK(rf_m3u_append(p, "../Library/a.m4a", 1, "A\n#x", "T\r\n../Library/evil.m4a\n") == 0);
    f = fopen(p, "r"); memset(all, 0, sizeof all); fread(all, 1, sizeof all - 1, f); fclose(f);
    CHECK(!strcmp(all, "#EXTM3U\n#EXTINF:1,A #x - T  ../Library/evil.m4a \n../Library/a.m4a\n"));
    snprintf(dir, sizeof dir, "%s/many", argv[1]); CHECK(rf_mkdirs(dir) == 0);
    for (int i = 0; i < 1005; i++) { CHECK(rf_unique_path(p, sizeof p, dir, "Jingle", "mp3") == 0 && !rf_exists(p)); CHECK(rf_write_file(p, "x", 1) == 0); }

    /* the power went while a playlist was being replaced: before the old one was removed, and after */
    char d[300], q[400];
    snprintf(d, sizeof d, "%s/lists", argv[1]);
    CHECK(rf_mkdirs(d) == 0 && rf_playlists_repair(d) == 0);
    snprintf(q, sizeof q, "%s/A.m3u8", d);          CHECK(rf_write_file(q, "old", 3) == 0);
    snprintf(q, sizeof q, "%s/A.m3u8.tmp", d);      CHECK(rf_write_file(q, "hal", 3) == 0);
    snprintf(q, sizeof q, "%s/B. Two.m3u8.tmp", d); CHECK(rf_write_file(q, "new", 3) == 0);
    snprintf(q, sizeof q, "%s/notes.tmp", d);       CHECK(rf_write_file(q, "x", 1) == 0);
    CHECK(rf_playlists_repair(d) == 1);
    snprintf(q, sizeof q, "%s/A.m3u8.tmp", d);      CHECK(!rf_exists(q));
    snprintf(q, sizeof q, "%s/B. Two.m3u8.tmp", d); CHECK(!rf_exists(q));
    snprintf(q, sizeof q, "%s/notes.tmp", d);       CHECK(rf_exists(q));
    char c[4] = { 0 };
    snprintf(q, sizeof q, "%s/A.m3u8", d);      f = fopen(q, "r"); CHECK(f && fread(c, 1, 3, f) == 3 && !strcmp(c, "old")); fclose(f);
    snprintf(q, sizeof q, "%s/B. Two.m3u8", d); f = fopen(q, "r"); CHECK(f && fread(c, 1, 3, f) == 3 && !strcmp(c, "new")); fclose(f);
    CHECK(rf_playlists_repair(d) == 0);
    snprintf(q, sizeof q, "%s/nothing here", argv[1]); CHECK(rf_playlists_repair(q) == 0);

    CHECK(rf_fnv1a64(RF_FNV64_INIT, "a", 1) == 0xaf63dc4c8601ec8cULL);
    puts("OK");
    return 0;
}
