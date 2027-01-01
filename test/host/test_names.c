/* What the devices of a group are called (lib/names.h), on two of them that pass their files on */
#include "lib/names.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define OK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static char s_at[200];
static void put(const char *file, const char *how, const char *text)
{
    char p[400];
    snprintf(p, sizeof p, "%s/%s", s_at, file);
    FILE *f = fopen(p, how); OK(f); fputs(text, f); fclose(f);
}
static long size(const char *file) { char p[400]; struct stat st; snprintf(p, sizeof p, "%s/%s", s_at, file); return stat(p, &st) ? -1 : (long)st.st_size; }
static bool is(const char *device, const char *want)
{
    char got[60];
    names_of(device, got, sizeof got);
    if (strcmp(got, want)) printf("got \"%s\", not \"%s\"\n", got, want);
    return !strcmp(got, want);
}
static void other(const char *device) { char p[400]; snprintf(p, sizeof p, "%s/Sync/%s", s_at, device); mkdir(p, 0775); }
#define MINE "Sync/mac-1111/name.tsv"
int main(int argc, char **argv)
{
    OK(argc == 2); snprintf(s_at, sizeof s_at, "%s", argv[1]);
    OK(is("mac-1111", "Mac (1111)"));                          /* before anything is known, and without a card */
    put("device.txt", "wb", "mac-1111\n");
    names_init(s_at, "");                                    /* the system doesn't say */
    OK(is("mac-1111", "Mac (1111)") && size(MINE) < 0);
    names_init(s_at, "  Den \n\tMac ");
    OK(is("mac-1111", "Den Mac") && size(MINE) == 8);
    names_init(s_at, "Den Mac"); OK(size(MINE) == 8);        /* nothing is written for it */
    names_init(s_at, "Kitchen"); OK(is("mac-1111", "Kitchen") && size(MINE) == 16);
    /* another one's comes, with an older one that has none */
    other("iphone-2222"); other("android-3333"); other("deck-4444");
    put("Sync/iphone-2222/name.tsv", "wb", "iPhone\n");
    OK(is("iphone-2222", "iPhone (2222)")); names_came(); OK(is("iphone-2222", "iPhone") && is("deck-4444", "Tape Deck (4444)") && is("kitchen", "kitchen") && is("deck-44", "deck-44"));
    put("Sync/android-3333/name.tsv", "wb", "iPhone\n"); names_came();
    OK(is("iphone-2222", "iPhone (2222)") && is("android-3333", "iPhone (3333)") && is("mac-1111", "Kitchen"));
    put("Sync/android-3333/name.tsv", "ab", "Pixel 11\n"); names_came(); OK(is("iphone-2222", "iPhone") && is("android-3333", "Pixel 11"));
    /* half a line has come; one without end; an empty one */
    put("Sync/android-3333/name.tsv", "ab", "Pix"); names_came(); OK(is("android-3333", "Pixel 11"));
    char big[300]; memset(big, 'x', sizeof big); big[298] = '\n'; big[299] = 0;
    put("Sync/iphone-2222/name.tsv", "ab", big); put("Sync/iphone-2222/name.tsv", "ab", "\n"); names_came(); OK(is("iphone-2222", "iPhone"));
    /* this one's own line torn off */
    put(MINE, "ab", "Liv"); names_init(s_at, "Living room"); OK(is("mac-1111", "Living room"));
    /* what the network calls them: where nothing better is known, kept for the next start, and never for one that says it itself */
    OK(names_host("iphone-2222", "Annas-iPhone.local.") && !names_host("iphone-2222", "Annas-iPhone.local.") && is("iphone-2222", "Anna's iPhone") && is("android-3333", "Pixel 11"));
    OK(names_host("mac-5555", "Den-Mac-2.local") && is("mac-5555", "Den Mac 2")); OK(names_host("mac-6666", "Davids-MacBook-Pro") && is("mac-6666", "David's MacBook Pro"));
    OK(!names_host("deck-4444", "deck-4444.local") && !names_host("deck-4444", "") && !names_host("deck-4444", ".local") && !names_host("deck-4444", "a\\032b.local") && is("deck-4444", "Tape Deck (4444)"));
    OK(names_host("android-3333", "other.local") && is("android-3333", "Pixel 11"));
    names_init(s_at, "Living room"); OK(is("iphone-2222", "Anna's iPhone") && is("mac-5555", "Den Mac 2") && is("mac-1111", "Living room"));
    OK(names_host("iphone-7777", "Annas-iPhone.local") && is("iphone-2222", "Anna's iPhone (2222)") && is("iphone-7777", "Anna's iPhone (7777)"));
    put("Sync/iphone-2222/name.tsv", "ab", "Work phone\n"); names_came(); OK(is("iphone-2222", "Work phone") && is("iphone-7777", "Anna's iPhone"));
    { char many[40]; for (int i = 0; i < 40; i++) { snprintf(many, sizeof many, "mac-%04x", i); names_host(many, "Some-Mac.local"); } OK(is("mac-5555", "Den Mac 2") && is("mac-0027", "Mac (0027)")); }
    /* a long one is cut between two characters: 38 bytes, then one of two */
    names_init(s_at, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\xC3\xA9z"); OK(is("mac-1111", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    puts("names: ok");
    return 0;
}
