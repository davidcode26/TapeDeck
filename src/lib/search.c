#include "lib/search.h"
#include <ctype.h>
#include <string.h>

#define WORDS 8
#define TEXT  160

/* small letters without accents, a space for whatever else is between them */
static void plain(char *out, size_t cap, const char *in)
{
    static const char latin[] = "aaaaaaaceeeeiiiidnooooo ouuuuyts" "aaaaaaaceeeeiiiidnooooo ouuuuyty";              /* U+00C0 to U+00FF */
    static const char more[] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";      /* U+0100 to U+017F */
    size_t n = 0;
    for (const uint8_t *p = (const uint8_t *)in; *p && n + 5 < cap; p++) {
        char c = ' ';
        if (isalnum(*p)) c = (char)tolower(*p);
        else if (*p == '\'' || *p == '.' || *p == '`') continue;
        else if (*p >= 0xC2 && p[1] >= 0x80 && p[1] < 0xC0) {
            const uint32_t u = (uint32_t)(*p & 0x1F) << 6 | (p[1] & 0x3F);
            if (*p < 0xE0) {
                p++;
                if (u == 0xDF || u == 0xC6 || u == 0xE6 || u == 0x152 || u == 0x153) {                       /* two letters in one */
                    memcpy(out + n, u == 0xDF ? "ss" : u < 0x100 ? "ae" : "oe", 2);
                    n += 2;
                    continue;
                }
                if (u >= 0x300 && u < 0x370) continue;                                                       /* an accent of its own */
                if (u >= 0xC0 && u < 0x100) c = latin[u - 0xC0];
                else if (u >= 0x100 && u < 0x180) c = more[u - 0x100];
                else if (u >= 0x180) { out[n++] = (char)p[-1]; out[n++] = (char)*p; continue; }
            } else if (*p == 0xE2 && p[1] == 0x80 && p[2]) {                                                 /* dashes, quotes; ’ is an apostrophe */
                const bool drop = p[2] == 0x98 || p[2] == 0x99;
                p += 2;
                if (drop) continue;
            } else {                                                                                         /* another script: as it is */
                out[n++] = (char)*p;
                while ((p[1] & 0xC0) == 0x80 && n + 2 < cap) out[n++] = (char)*++p;
                continue;
            }
        }
        if (c != ' ' || (n && out[n - 1] != ' ')) out[n++] = c;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}

static bool begins(const char *t, const char *w, size_t l)
{
    for (; l; t++) {
        if (*t == ' ') continue;
        if (*t != *w) return false;
        w++; l--;
    }
    return true;
}
static bool has(const char *t, const char *w, size_t l)
{
    for (const char *p = t; *p; p++)
        if (*p != ' ' && (p == t || p[-1] == ' ' || (uint8_t)*p >= 0xE3) && begins(p, w, l)) return true;    /* from there on scripts without spaces */
    return false;
}

typedef struct { char text[TEXT]; const char *w[WORDS]; size_t len[WORDS]; int n; } words_t;
static void split(words_t *o, const char *words)
{
    plain(o->text, sizeof o->text, words);
    o->n = 0;
    for (const char *p = o->text; *p && o->n < WORDS; ) {
        const size_t l = strcspn(p, " ");
        o->w[o->n] = p;
        o->len[o->n++] = l;
        p += l;
        p += *p == ' ';
    }
}
/* bit i: word i is in it */
static uint32_t which(const words_t *w, const char *name)
{
    char t[TEXT];
    uint32_t bits = 0;
    if (!*name) return 0;
    plain(t, sizeof t, name);
    for (int i = 0; i < w->n; i++) if (has(t, w->w[i], w->len[i])) bits |= 1u << i;
    return bits;
}

bool search_same(const char *name, const char *words)
{
    words_t w;
    split(&w, words);
    return w.n && which(&w, name) == (1u << w.n) - 1;
}

bool search_open(search_t *s)
{
    static const lib_by_t by[] = { LIB_BY_ARTIST, LIB_BY_ALBUM, LIB_BY_SONG };
    memset(s, 0, sizeof *s);
    for (int i = 0; i < 3; i++) if (!library_shelf_shown(by[i], &s->shelf[i])) { search_close(s); return false; }
    return true;
}
void search_close(search_t *s) { for (int i = 0; i < 3; i++) library_shelf_free(&s->shelf[i]); }

uint32_t search_for(const search_t *s, const char *words, search_hit_t *out, uint32_t cap)
{
    words_t w;
    split(&w, words);
    if (!w.n) return 0;
    const uint32_t all = (1u << w.n) - 1;
    uint32_t n = 0;
    const lib_shelf_t *sh = &s->shelf[SEARCH_ARTIST];
    for (uint32_t i = 0; i < sh->ng && n < cap / 8; i++) if (which(&w, library_shelf_name(sh, i)) == all) out[n++] = (search_hit_t){ SEARCH_ARTIST, i };
    sh = &s->shelf[SEARCH_ALBUM];
    for (uint32_t i = 0; i < sh->ng && n < cap / 3; i++) {
        uint32_t k;
        const uint32_t own = which(&w, library_shelf_name(sh, i));
        if (own && (own | (own == all ? 0 : which(&w, library_text(*library_shelf_songs(sh, i, &k), LIB_ARTIST)))) == all) out[n++] = (search_hit_t){ SEARCH_ALBUM, i };
    }
    /* the others are kept at the end of out until all with the word in the title are in */
    sh = &s->shelf[SEARCH_SONG];
    uint32_t end = cap;
    const char *artist = NULL, *album = NULL;                /* the same text is the same pointer, and often comes again */
    uint32_t of_artist = 0, of_album = 0;
    for (uint32_t i = 0; i < sh->ng && n < cap; i++) {
        const uint32_t id = sh->ids[i];
        const uint32_t own = which(&w, library_text(id, LIB_TITLE));
        uint32_t bits = own;
        if (bits != all) {
            const char *a = library_text(id, LIB_ARTIST), *b = library_text(id, LIB_ALBUM);
            if (a != artist) { artist = a; of_artist = which(&w, a); }
            if (b != album) { album = b; of_album = which(&w, b); }
            bits |= of_artist | of_album;
        }
        if (bits != all) continue;
        if (own) { if (n == end) end++; out[n++] = (search_hit_t){ SEARCH_SONG, i }; }                       /* it takes the place of one of the others */
        else if (end > n) out[--end] = (search_hit_t){ SEARCH_SONG, i };
    }
    for (uint32_t a = end, z = cap; a + 1 < z; ) { const search_hit_t t = out[a]; out[a++] = out[--z]; out[z] = t; }      /* they were put there backwards */
    memmove(out + n, out + end, (cap - end) * sizeof *out);
    return n + cap - end;
}
