/* Host test for src/rec/rec_files.c:  test_files TMPDIR */
#include "rec/rec_files.h"
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
#define SAN(in, exp) do { char b[128]; rf_sanitize(b, sizeof b, in, "Fallback"); \
    if (strcmp(b, exp)) { fprintf(stderr, "FAIL sanitize(%s) = [%s], want [%s]\n", in, b, exp); return 1; } } while (0)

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
    CHECK(rf_unique_path(p, sizeof p, dir, "03 Midnight Static", "m4a") == 0);
    CHECK(strstr(p, "/03 Midnight Static.m4a"));
    CHECK(rf_write_file(p, "x", 1) == 0);
    CHECK(rf_unique_path(p, sizeof p, dir, "03 Midnight Static", "m4a") == 0);
    CHECK(strstr(p, "/03 Midnight Static (2).m4a"));

    snprintf(p, sizeof p, "%s/Tape 07.m3u8", argv[1]);
    CHECK(rf_m3u_append(p, "../Library/a.m4a", 221, "A", "T1") == 0);
    CHECK(rf_m3u_append(p, "../Library/b.m4a", 199, "B", "T2") == 0);
    FILE *f = fopen(p, "r"); char all[256] = { 0 }; fread(all, 1, sizeof all - 1, f); fclose(f);
    CHECK(!strcmp(all, "#EXTM3U\n#EXTINF:221,A - T1\n../Library/a.m4a\n#EXTINF:199,B - T2\n../Library/b.m4a\n"));

    CHECK(rf_fnv1a64(RF_FNV64_INIT, "a", 1) == 0xaf63dc4c8601ec8cULL);
    puts("OK");
    return 0;
}
