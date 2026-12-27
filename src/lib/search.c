#include "lib/search.h"
#include "songid/song_id.h"
#include <string.h>

#define WORDS 8
#define TEXT  160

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
    text_plain(o->text, sizeof o->text, words);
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
    text_plain(t, sizeof t, name);
    for (int i = 0; i < w->n; i++) if (has(t, w->w[i], w->len[i])) bits |= 1u << i;
    return bits;
}

bool search_same(const char *name, const char *words)
{
    words_t w;
    split(&w, words);
    return w.n && which(&w, name) == (1u << w.n) - 1;
}

const char *search_path_own(const char *path, const char *root)
{
    const char *z = strrchr(root, '/');
    const size_t all = strlen(root), top = z ? (size_t)(z - root) : 0;
    if (!strncmp(path, root, all) && !strncmp(path + all, "/Library/", 9)) path += all + 9;
    else if (!strncmp(path, root, top) && path[top] == '/') path += top;
    while (*path == '/') path++;
    return path;
}
size_t search_path(const char *path, const char *plain, bool slash)
{
    char is[LIB_PATH_MAX + 8], part[LIB_PATH_MAX];
    text_plain(is, sizeof is, path);
    const char *at = *plain ? strstr(is, plain) : NULL;
    const size_t want = strlen(plain), all = strlen(path);
    if (!at || all >= sizeof part) return 0;
    const size_t to = (size_t)(at - is) + want;
    for (size_t n = *path == '/' ? 1 : 0; n < all; n++) {    /* the folders one after the other, and the file */
        n += strcspn(path + n, "/");
        memcpy(part, path, n);
        part[n] = 0;
        text_plain(is, sizeof is, part);
        const size_t has = strlen(is);
        if (!slash) { if (has >= to) return n; }
        else if (n < all && has >= want && !strcmp(is + has - want, plain)) return n + 1 + strcspn(path + n + 1, "/");
    }
    return slash ? 0 : all;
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
    for (uint32_t i = 0; i < sh->ng && n < cap / 8; i++) if (which(&w, library_shelf_name(sh, i, LIB_ROOM)) == all) out[n++] = (search_hit_t){ SEARCH_ARTIST, i };
    sh = &s->shelf[SEARCH_ALBUM];
    for (uint32_t i = 0; i < sh->ng && n < cap / 3; i++) {
        uint32_t k;
        const uint32_t own = which(&w, library_shelf_name(sh, i, LIB_ROOM));
        if (own && (own | (own == all ? 0 : which(&w, library_text(*library_shelf_songs(sh, i, &k), LIB_ARTIST)))) == all) out[n++] = (search_hit_t){ SEARCH_ALBUM, i };
    }
    /* the others are kept at the end of out until all with the word in the title are in */
    sh = &s->shelf[SEARCH_SONG];
    uint32_t end = cap;
    const char *artist = NULL, *album = NULL;                /* the same text is the same pointer, and often comes again */
    uint32_t of_artist = 0, of_album = 0;
    library_reading(true);
    for (uint32_t i = 0; i < sh->ng && n < cap; i++) {
        const uint32_t id = sh->ids[i];
        const uint32_t own = which(&w, library_title(id, LIB_ROOM));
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
    library_reading(false);
    for (uint32_t a = end, z = cap; a + 1 < z; ) { const search_hit_t t = out[a]; out[a++] = out[--z]; out[z] = t; }      /* they were put there backwards */
    memmove(out + n, out + end, (cap - end) * sizeof *out);
    return n + cap - end;
}
