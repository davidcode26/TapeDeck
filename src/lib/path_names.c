#include "path_names.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PIECES 8
typedef struct { char text[PN_TEXT + 40]; char *p[PIECES]; int n; bool scene; } pieces_t;
typedef struct { int at, value; bool sure; char *rest; } number_t;      /* at: the piece it is or begins, -1 = none */

static bool is_sep(unsigned char c) { return c < 128 && !isalnum(c); }
/* the same but for case, spaces and punctuation */
static bool alike(const char *a, const char *b)
{
    for (;;) {
        while (*a && is_sep(*a)) a++;
        while (*b && is_sep(*b)) b++;
        if (!*a || !*b) return !*a && !*b;
        if (tolower((unsigned char)*a++) != tolower((unsigned char)*b++)) return false;
    }
}
static bool one_of(const char *s, const char *const *l) { for (; *l; l++) if (alike(s, *l)) return true; return false; }

static char *trim(char *s)
{
    while (*s == ' ') s++;
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ') s[--n] = 0;
    return s;
}

/* "a - b - c", "a_-_b___c" and "01-some_artist-some_title-group" */
static void cut(pieces_t *o, const char *name)
{
    char *d = o->text, *const end = o->text + sizeof o->text - 4;
    bool wide = strstr(name, "_-_") || strstr(name, "___");
    int dashes = 0;
    for (const char *c = name; *c; c++) dashes += *c == '-';
    o->scene = !strchr(name, ' ');
    const bool narrow = o->scene && !wide && dashes && (strchr(name, '_') || dashes > 1 || isdigit((unsigned char)name[0]));
    for (const char *c = name; *c && d < end; ) {
        if (o->scene && (!strncmp(c, "_-_", 3) || !strncmp(c, "___", 3))) { memcpy(d, " - ", 3); d += 3; c += 3; }
        else if (narrow && *c == '-') { memcpy(d, " - ", 3); d += 3; c++; }
        else if (o->scene && *c == '_') { if (d > o->text && d[-1] != ' ') *d++ = ' '; c++; }
        else *d++ = *c++;
    }
    *d = 0;
    o->n = 0;
    for (char *s = o->text; s && o->n < PIECES; ) {
        char *z = o->n < PIECES - 1 ? strstr(s, " - ") : NULL;
        if (z) *z = 0;
        s = trim(s);
        if (*s) o->p[o->n++] = s;
        s = z ? z + 3 : NULL;
    }
}
static void join(char *out, size_t cap, char *const *p, int n)
{
    size_t k = 0;
    out[0] = 0;
    for (int i = 0; i < n && k < cap; i++) k += (size_t)snprintf(out + k, cap - k, "%s%s", i ? " - " : "", p[i]);
}

/* 07 | (07) x | 07. x | 07 x | 1-07 x. rest: what follows it in its piece */
static bool number(char *s, int *value, bool *sure, char **rest)
{
    char *c = s;
    const bool in = *c == '(' || *c == '[';
    c += in;
    int n = 0, v = 0;
    const bool zero = *c == '0';
    while (isdigit((unsigned char)c[n]) && n < 4) v = v * 10 + c[n++] - '0';
    if (!n || n > 3) return false;
    c += n;
    if (n == 1 && *c == '-' && isdigit((unsigned char)c[1]) && isdigit((unsigned char)c[2]) && c[3] == ' ') { v = v * 100 + (c[1] - '0') * 10 + c[2] - '0'; *value = v; *sure = true; *rest = trim(c + 3); return v % 100; }
    if (in) { if (*c != ')' && *c != ']') return false; c++; }
    const bool dot = !in && (*c == '.' || *c == ')');
    c += dot;
    if (*c && *c != ' ' && !dot && !in) return false;
    if (dot && isdigit((unsigned char)*c)) return false;      /* 2.5 */
    *rest = trim(c);
    *value = v;
    *sure = n < 3 ? in || dot || zero || !**rest : zero;
    return v > 0;
}
static number_t find_number(pieces_t *o)
{
    number_t r = { .at = -1 };
    for (int i = 0; i < o->n; i++) {
        int v;
        bool sure;
        char *rest;
        if (number(o->p[i], &v, &sure, &rest) && (!i || !*rest) && (*rest || o->n > 1)) return (number_t){ i, v, sure || (!*rest && o->n - i > 2), rest };
    }
    return r;
}

bool path_no_name(const char *s)
{
    static const char *const no[] = { "unknown", "unknown album", "unknown artist", "unknown title", "no artist", "no album", "no title", "untitled album", NULL };
    if (!s[0] || one_of(s, no)) return true;
    const char *d = !strncasecmp(s, "audiotrack", 10) ? s + 10 : !strncasecmp(s, "audio track", 11) ? s + 11 : !strncasecmp(s, "track", 5) ? s + 5 : NULL;
    if (!d) return false;
    d += strspn(d, " _-#");
    const size_t n = strspn(d, "0123456789");
    return n && !d[n];
}

/* A folder that only keeps things: no album, and nobody's name */
static bool keeps(const char *s)
{
    static const char *const no[] = { "music", "my music", "phone music", "mp3", "mp3s", "songs", "misc", "miscellaneous", "various", "various artists", "va", "v a", "compilations", "compilation", "soundtracks",
        "soundtrack", "ost", "albums", "singles", "downloads", "download", "library", "itunes", "itunes media", "itunes music", "media", "audio", "unsorted", "unknown", "unknown artist", "unknown album", "new folder", "new",
        "other", "others", "stuff", "tracks", "flac", "wma", "backup", "temp", "from other apps", "recordings", "recorded", "tapedeck", "imported", "shared", "my shared folder", "playlists", "xbox music", "amazon music", "amazon mp3", NULL };
    if (one_of(s, no)) return true;
    const size_t n = strlen(s);
    if (n > 8 && !strcasecmp(s + n - 8, "'s music")) return true;
    int y = 0;
    return sscanf(s, "%4d-%*2d-%*2d", &y) == 1 && y > 1900 && isdigit((unsigned char)s[3]) && s[4] == '-' && n >= 10 && isdigit((unsigned char)s[5]) && s[7] == '-';
}
static int disc_of(const char *s)                 /* the folder is only one disc of what is above it */
{
    static const char *const w[] = { "disc", "disk", "cd", "side", NULL };
    for (int i = 0; w[i]; i++) if (!strncasecmp(s, w[i], strlen(w[i]))) {
        const char *d = s + strlen(w[i]);
        d += strspn(d, " _-#");
        const size_t n = strspn(d, "0123456789");
        if (n && n < 3 && !d[n]) return atoi(d);
    }
    return 0;
}
static bool year(const char *s) { return strlen(s) == 4 && (!strncmp(s, "19", 2) || !strncmp(s, "20", 2)) && isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3]); }

/* The part of dir before end that is a folder's name; end moves in front of it */
static bool up(const char *dir, size_t *end, char *out, size_t cap)
{
    if (!*end) return false;
    size_t a = *end;
    while (a && dir[a - 1] != '/') a--;
    snprintf(out, cap, "%.*s", (int)(*end - a), dir + a);
    *end = a ? a - 1 : 0;
    return true;
}

void path_folder(path_folder_t *f, const char *dir)
{
    char name[PN_TEXT], disc[24] = "", above[PN_TEXT];
    size_t end = strlen(dir);
    memset(f, 0, sizeof *f);
    if (!up(dir, &end, name, sizeof name)) return;
    const int d = disc_of(name);
    if (d && end) { snprintf(disc, sizeof disc, " (Disc %d)", d); up(dir, &end, name, sizeof name); }
    if (keeps(name)) return;
    pieces_t *o = malloc(sizeof *o);
    if (!o) return;
    cut(o, name);
    if (o->scene && o->n > 2 && strlen(o->p[o->n - 1]) <= 8 && year(o->p[o->n - 2])) { snprintf(f->tail, sizeof f->tail, "%s", o->p[o->n - 1]); f->group = true; o->n--; }
    int a = 0;
    while (a < o->n - 1 && year(o->p[a])) a++;
    while (o->n - a > 1 && year(o->p[o->n - 1])) o->n--;
    char *s = o->n ? o->p[a] : name;              /* (1990) Violator */
    if (o->n && (*s == '(' || *s == '[') && strlen(s) > 7 && (s[5] == ')' || s[5] == ']')) { s[5] = 0; if (year(s + 1)) o->p[a] = trim(s + 6); else s[5] = ')'; }
    bool split = o->n - a > 1 && !disc_of(o->p[a + 1]);
    if (split && !keeps(o->p[a])) snprintf(f->artist, sizeof f->artist, "%s", o->p[a]);
    if (split) a++;
    char text[PN_TEXT];
    join(text, sizeof text, o->p + a, o->n - a);
    snprintf(f->album, sizeof f->album, "%.*s%s", (int)(sizeof f->album - sizeof disc), text, disc);
    free(o);
    if (!f->artist[0] && up(dir, &end, above, sizeof above) && !keeps(above)) {
        for (char *c = above; !strchr(above, ' ') && *c; c++) if (*c == '_') *c = ' ';
        snprintf(f->artist, sizeof f->artist, "%s", trim(above));
    }
}

static void stem_of(const char *file, char *out, size_t cap)
{
    const char *dot = strrchr(file, '.');
    snprintf(out, cap, "%.*s", dot && dot > file ? (int)(dot - file) : (int)strlen(file), file);
}
static bool version(const char *s)                /* of the song, not its title: "Live", "Radio Edit", but not "Bliss (Mystica Mix)" */
{
    if (strchr(s, '(') > s || strchr(s, '[') > s) return false;
    static const char *const w[] = { "live", "mix", "remix", "version", "edit", "demo", "acoustic", "instrumental", "bonus", "remaster", "remastered", "reprise", "dub", "karaoke", NULL };
    for (const char *c = s; *c; ) {
        while (*c && !isalnum((unsigned char)*c)) c++;
        size_t n = 0;
        while (isalnum((unsigned char)c[n])) n++;
        for (int i = 0; n && w[i]; i++) if (strlen(w[i]) == n && !strncasecmp(c, w[i], n)) return true;
        c += n;
    }
    return false;
}

/* its pieces without the number, and where those start that are about this song only */
static int about(const path_folder_t *f, pieces_t *o, number_t *no, bool take)
{
    if (o->n > 2 && o->scene && f->tail[0] && !strcmp(o->p[o->n - 1], f->tail)) o->n--;
    *no = find_number(o);
    if (no->at < 0 || !take) return 0;
    if (*no->rest) { o->p[no->at] = no->rest; return no->at; }
    for (int i = no->at; i < o->n - 1; i++) o->p[i] = o->p[i + 1];
    o->n--;
    return no->at < o->n ? no->at : 0;
}

void path_folder_see(path_folder_t *f, const char *file)
{
    pieces_t *o = malloc(sizeof *o);
    char stem[PN_TEXT + 40];
    if (!o) return;
    stem_of(file, stem, sizeof stem);
    cut(o, stem);
    f->files++;
    if (o->scene && o->n > 2 && strlen(o->p[o->n - 1]) < sizeof f->tail) {      /* the group's name, at the end of each */
        if (!f->tail[0]) snprintf(f->tail, sizeof f->tail, "%s", o->p[o->n - 1]);
        f->tails += !strcmp(f->tail, o->p[o->n - 1]);
    }
    number_t no;
    const int a = about(f, o, &no, true);
    if (no.at >= 0) { if (!f->numbered++) f->first = (uint16_t)no.value; else f->same += f->first == no.value; }
    if (o->n - a > 1 && !version(o->p[a + 1]) && (!alike(o->p[a], f->album) || alike(f->album, f->artist))) {
        f->pairs++;
        if (!alike(o->p[a], f->artist)) {
            if (!f->other[0]) snprintf(f->other, sizeof f->other, "%.*s", (int)sizeof f->other - 1, o->p[a]);
            else if (strncasecmp(f->other, o->p[a], sizeof f->other - 1)) f->mixed = true;
        }
    }
    free(o);
}

void path_names(const path_folder_t *f, const char *file, const char *title, path_names_t *out)
{
    memset(out, 0, sizeof *out);
    pieces_t *o = malloc(sizeof *o);
    char stem[PN_TEXT + 40];
    if (!o) return;
    path_folder_t g = *f;
    if (!f->group && (f->files < 2 || f->tails * 2 < f->files)) g.tail[0] = 0;
    stem_of(file, stem, sizeof stem);
    cut(o, stem);
    number_t no = find_number(o);
    const bool all = f->files > 2 && f->numbered * 2 >= f->files && f->same * 2 < f->numbered;      /* 311 - Down isn't track 311 */
    bool take = no.at >= 0 && (no.sure || all);
    if (take && !path_no_name(title) && alike(stem, title) && !all) take = false;                     /* 99 Luftballons */
    if (!take && no.at >= 0 && *no.rest && title[0]) take = alike(no.rest, title);
    const int a = about(&g, o, &no, take);
    if (take) out->track = (uint16_t)no.value;
    char *const *p = o->p + a;
    int n = o->n - a;
    const char *folder = NULL;
    if (n > 1 && f->album[0] && alike(p[0], f->album) && !alike(f->album, f->artist)) { folder = p[0]; p++, n--; }
    bool pair = n > 1 && !version(p[1]) && (take || !f->artist[0] || alike(p[0], f->artist) || f->pairs * 2 >= f->files);
    if (pair) {
        snprintf(out->artist, sizeof out->artist, "%s", p[0]);
        p++, n--;
        if (n > 1 && !take && f->album[0] && alike(p[0], f->album)) p++, n--;
    } else if (f->artist[0]) snprintf(out->artist, sizeof out->artist, "%s", f->artist);
    else if (a && !alike(o->p[0], f->album)) snprintf(out->artist, sizeof out->artist, "%s", o->p[0]);
    else if (folder) snprintf(out->artist, sizeof out->artist, "%s", folder);       /* Lamp7/Lamp 7 - Song: nobody else is named, so the folder is somebody's */
    join(out->title, sizeof out->title, p, n);
    if (!out->title[0]) snprintf(out->title, sizeof out->title, "%.*s", PN_TEXT - 1, stem);
    if (!out->track && path_no_name(stem) && (stem[0] == 't' || stem[0] == 'T')) out->track = (uint16_t)atoi(stem + strcspn(stem, "0123456789"));      /* Track 07 */
    if (f->mixed && f->artist[0] && f->album[0] && strncasecmp(f->album, f->artist, strlen(f->artist))) snprintf(out->album, sizeof out->album, "%.*s - %.*s", 60, f->artist, PN_TEXT - 64, f->album);
    else snprintf(out->album, sizeof out->album, "%s", f->album);
    free(o);
}
