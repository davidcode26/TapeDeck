#include "server/subsonic.h"
#include "webtext/webtext.h"
#include "musicweb/air.h"
#include "rec/rec_files.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define API  "1.16.1"

/* ---- MD5 (RFC 1321): the protocol asks for it ---- */
static void md5_block(uint32_t h[4], const uint8_t *p)
{
    static const uint8_t r[] = { 7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21 };
    static const uint32_t k[] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391 };
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], w[16];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] | (uint32_t)p[4 * i + 1] << 8 | (uint32_t)p[4 * i + 2] << 16 | (uint32_t)p[4 * i + 3] << 24;
    for (int i = 0; i < 64; i++) {
        const uint32_t f = i < 16 ? (b & c) | (~b & d) : i < 32 ? (d & b) | (~d & c) : i < 48 ? b ^ c ^ d : c ^ (b | ~d);
        const int g = i < 16 ? i : i < 32 ? (5 * i + 1) & 15 : i < 48 ? (3 * i + 5) & 15 : (7 * i) & 15;
        const uint32_t x = a + f + k[i] + w[g];
        const int s = r[i / 16 * 4 + i % 4];
        a = d; d = c; c = b;
        b += x << s | x >> (32 - s);
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
}

void sub_md5(const void *data, size_t n, char hex[33])
{
    uint32_t h[4] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
    const uint8_t *p = data;
    size_t left = n;
    for (; left >= 64; p += 64, left -= 64) md5_block(h, p);
    uint8_t last[128] = { 0 };
    memcpy(last, p, left);
    last[left] = 0x80;
    const size_t all = left < 56 ? 64 : 128;
    for (int i = 0; i < 8; i++) last[all - 8 + (size_t)i] = (uint8_t)((uint64_t)n * 8 >> (8 * i));
    md5_block(h, last);
    if (all == 128) md5_block(h, last + 64);
    for (int i = 0; i < 16; i++) snprintf(hex + 2 * i, 3, "%02x", (unsigned)(h[i / 4] >> (8 * (i % 4)) & 255));
}

/* ---- addresses ---- */
bool sub_address(char *out, size_t cap, const char *typed)
{
    char s[160];
    typed += strspn(typed, " ");
    const int n = snprintf(s, sizeof s, "%s", typed);
    if (n <= 0 || (size_t)n >= sizeof s) return false;
    char *host = strstr(s, "://");
    const bool http = !strncasecmp(s, "http://", 7), https = !strncasecmp(s, "https://", 8);
    if (host && !http && !https) return false;
    host = host ? host + 3 : s;
    size_t k = strcspn(host, " \t?#");
    while (k && host[k - 1] == '/') k--;
    host[k] = 0;
    if (k > 5 && !strcasecmp(host + k - 5, "/rest")) host[k - 5] = 0;
    /* not said: a name of the internet will have a certificate, a computer in the house won't */
    const size_t hn = strcspn(host, ":/");
    const bool number = strspn(host, "0123456789.") >= hn, local = hn > 6 && !strncasecmp(host + hn - 6, ".local", 6);
    const bool safe = https || (!http && !number && !local && host[hn] != ':' && memchr(host, '.', hn));
    const int m = snprintf(out, cap, "http%s://%s", safe ? "s" : "", host);
    bool tls;
    char h[128];
    uint16_t port;
    const char *path;
    return m > 0 && (size_t)m < cap && hn && !strchr(host, '@') && web_url_split(out, &tls, h, sizeof h, &port, &path);
}

static bool add(char *out, size_t cap, size_t *n, const char *s)
{
    const size_t k = strlen(s);
    if (*n + k >= cap) return false;
    memcpy(out + *n, s, k + 1);
    *n += k;
    return true;
}

static bool add_coded(char *out, size_t cap, size_t *n, const char *s)
{
    for (; *s; s++) {
        char c[4] = { *s };
        if (!isalnum((unsigned char)*s) && !strchr("-_.~", *s)) snprintf(c, sizeof c, "%%%02X", (unsigned char)*s);
        if (!add(out, cap, n, c)) return false;
    }
    return true;
}

int sub_request(char *out, size_t cap, const sub_server_t *s, const char *salt, const char *method, ...)
{
    char both[sizeof s->pass + 40], token[33];
    size_t n = 0;
    snprintf(both, sizeof both, "%s%s", s->pass, salt);
    sub_md5(both, strlen(both), token);
    memset(both, 0, sizeof both);
    bool ok = add(out, cap, &n, s->url) && add(out, cap, &n, "/rest/") && add(out, cap, &n, method) && add(out, cap, &n, ".view?v=" API "&c=TapeDeck&u=") &&
              add_coded(out, cap, &n, s->user) && add(out, cap, &n, "&t=") && add(out, cap, &n, token) && add(out, cap, &n, "&s=") && add_coded(out, cap, &n, salt);
    va_list v;
    va_start(v, method);
    for (const char *k; ok && (k = va_arg(v, const char *));) ok = add(out, cap, &n, "&") && add(out, cap, &n, k) && add(out, cap, &n, "=") && add_coded(out, cap, &n, va_arg(v, const char *));
    va_end(v);
    return ok ? (int)n : 0;
}

/* ---- XML ---- */
enum { X_TEXT, X_OPEN, X_NAME, X_IN, X_KEY, X_EQ, X_VAL, X_CDATA, X_END, X_SKIP, X_BANG };

void sub_xml_begin(sub_xml_t *x, void (*tag)(void *, const char *, const char *, const char *), void *ctx)
{
    memset(x, 0, sizeof *x);
    x->tag = tag;
    x->ctx = ctx;
}

static void put(sub_xml_t *x, char *b, size_t cap, char c) { if (x->n < cap - 1) b[x->n++] = c; b[x->n] = 0; }

/* one character, of a value or of the text */
static void emit(sub_xml_t *x, const char *u)
{
    if (x->n + strlen(u) < sizeof x->val) for (const char *p = u; *p; p++) put(x, x->val, sizeof x->val, *p);
    if (x->at != X_VAL && x->chr) for (; *u; u++) x->chr(x->ctx, x->name, *u);
}

static void entity(sub_xml_t *x)             /* "amp", "#233", "#xE9" */
{
    static const struct { const char *name; char c; } k[] = { { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' } };
    x->ent[x->ent_n] = 0;
    x->in_ent = false;
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) if (!strcmp(x->ent, k[i].name)) { emit(x, (const char[2]){ k[i].c, 0 }); return; }
    if (x->ent[0] != '#') return;
    uint32_t c = (uint32_t)(x->ent[1] == 'x' ? strtoul(x->ent + 2, NULL, 16) : strtoul(x->ent + 1, NULL, 10));
    if (c < 0x20) c = ' ';
    if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return;
    char u[5] = { 0 };
    if (c < 0x80) u[0] = (char)c;
    else if (c < 0x800) { u[0] = (char)(0xC0 | c >> 6); u[1] = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { u[0] = (char)(0xE0 | c >> 12); u[1] = (char)(0x80 | (c >> 6 & 63)); u[2] = (char)(0x80 | (c & 63)); }
    else { u[0] = (char)(0xF0 | c >> 18); u[1] = (char)(0x80 | (c >> 12 & 63)); u[2] = (char)(0x80 | (c >> 6 & 63)); u[3] = (char)(0x80 | (c & 63)); }
    emit(x, u);
}

/* a character that may belong to an entity */
static void letter(sub_xml_t *x, char c)
{
    if (x->in_ent) { if (c == ';') entity(x); else if (x->ent_n < sizeof x->ent - 1) x->ent[x->ent_n++] = c; else x->in_ent = false; }
    else if (c == '&') { x->in_ent = true; x->ent_n = 0; }
    else emit(x, (const char[2]){ c, 0 });
}

static void text_begins(sub_xml_t *x) { x->at = X_TEXT; x->n = 0; x->val[0] = 0; x->in_ent = false; }

static bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

void sub_xml_feed(sub_xml_t *x, const char *p, size_t len)
{
    for (; len; p++, len--) {
        const char c = *p;
        switch (x->at) {
        case X_TEXT: if (c == '<') { x->at = X_OPEN; x->in_ent = false; } else if (x->text) letter(x, c); break;
        case X_OPEN:
            if (c == '!') { x->at = X_BANG; x->ent_n = x->bang = 0; break; }                /* the text goes on after it */
            x->n = 0;
            if (c == '/' && x->text) { x->at = X_END; x->name[0] = 0; }
            else if (c == '/' || c == '?') x->at = X_SKIP;
            else { x->at = X_NAME; put(x, x->name, sizeof x->name, c); }
            break;
        case X_SKIP: if (c == '>') x->at = X_TEXT; break;
        case X_BANG:                         /* a comment ends with two dashes, and may have anything in it; ent_n: 2 it is one, then + dashes */
            if (x->bang < 2) { if (!x->bang && c == '[' && x->text) { x->at = X_CDATA; x->bang = 0; break; } x->ent_n = (uint8_t)(x->ent_n + (c == '-')); x->bang++; if (c == '>') x->at = X_TEXT; break; }
            if (x->ent_n < 2) { if (c == '>') x->at = X_TEXT; break; }
            if (c == '>' && x->ent_n >= 4) x->at = X_TEXT;
            x->ent_n = c == '-' ? (uint8_t)(x->ent_n < 4 ? x->ent_n + 1 : 4) : 2;
            break;
        case X_CDATA:                        /* "[CDATA[" it began with; bang: 6 that is over, then + brackets */
            if (x->bang < 6) { x->bang++; break; }
            if (c == '>' && x->bang == 8) { x->at = X_TEXT; break; }
            if (c == ']' && x->bang < 8) { x->bang++; break; }
            if (c == ']') { emit(x, "]"); break; }
            for (; x->bang > 6; x->bang--) emit(x, "]");
            emit(x, (const char[2]){ c, 0 });
            break;
        case X_END: {                        /* its name goes after the text, for which there is no other place */
            if (c != '>') { if (!blank(c) && strlen(x->name) < sizeof x->name - 1) strncat(x->name, &c, 1); break; }
            x->text(x->ctx, x->name, x->val);
            x->name[0] = 0;                  /* what follows is in none we know */
            text_begins(x);
            break;
        }
        case X_NAME:
            if (!blank(c) && c != '>' && c != '/') { put(x, x->name, sizeof x->name, c); break; }
            x->at = X_IN;
            /* fall through */
        case X_IN:
            if (c == '>') { x->tag(x->ctx, x->name, NULL, NULL); text_begins(x); }
            else if (!blank(c) && c != '/') { x->n = 0; put(x, x->key, sizeof x->key, c); x->at = X_KEY; }
            break;
        case X_KEY:
            if (c == '=') x->at = X_EQ;
            else if (c == '>') { x->tag(x->ctx, x->name, NULL, NULL); text_begins(x); }
            else if (!blank(c)) put(x, x->key, sizeof x->key, c);
            break;
        case X_EQ:
            if (c == '"' || c == '\'') { x->quote = c; x->n = 0; x->val[0] = 0; x->in_ent = false; x->at = X_VAL; }
            else if (c == '>') { x->tag(x->ctx, x->name, NULL, NULL); text_begins(x); }
            break;
        case X_VAL:
            if (c == x->quote) { x->tag(x->ctx, x->name, x->key, x->val); x->at = X_IN; }
            else letter(x, c);
            break;
        }
    }
}

/* ---- what is in them ---- */
#define TEXT(to) web_utf8(to, sizeof (to), v)
static uint16_t small(const char *v) { const long n = strtol(v, NULL, 10); return (uint16_t)(n > 0 && n < 65536 ? n : 0); }
static void id(char out[SUB_ID], const char *v) { const size_t n = strlen(v); if (n < SUB_ID) memcpy(out, v, n + 1); else out[0] = 0; }    /* cut short it would be another one */

static void take_album(sub_answer_t *r, const sub_album_t *a)
{
    if (!a->id[0] || r->n_albums == r->max_albums) return;
    for (int i = a->song[0] ? 0 : r->n_albums; i < r->n_albums; i++) if (!strcmp(r->albums[i].id, a->id)) return;
    r->albums[r->n_albums++] = *a;
}

void sub_tag(void *ctx, const char *name, const char *key, const char *v)
{
    sub_answer_t *r = ctx;
    if (!strcmp(name, "subsonic-response")) {
        if (key && !strcmp(key, "status")) { r->ok = !strcmp(v, "ok"); r->error = SUB_E_NONE; }
        else if (key && !strcmp(key, "type")) TEXT(r->kind);
    } else if (!strcmp(name, "openSubsonicExtensions")) {
        if (key && !strcmp(key, "name") && !strcmp(v, "transcodeOffset")) r->can_start_at = true;
    } else if (!strcmp(name, "error")) {
        if (key && !strcmp(key, "code")) r->error = atoi(v);
    } else if (!strcmp(name, "album") || !strcmp(name, "playlist")) {
        sub_album_t *a = &r->a;
        a->list = name[0] == 'p';
        if (!key) { r->seen++; if (r->max_albums) take_album(r, a); if (!r->max_songs) memset(a, 0, sizeof *a); }
        else if (!strcmp(key, "id")) id(a->id, v);
        else if (!strcmp(key, "name") || (!strcmp(key, "title") && !a->name[0])) TEXT(a->name);
        else if (!strcmp(key, a->list ? "owner" : "artist")) TEXT(a->artist);
        else if (!strcmp(key, "songCount")) a->songs = small(v);
        else if (!strcmp(key, "year")) a->year = small(v);
    } else if (!strcmp(name, "song") || !strcmp(name, "entry")) {
        sub_song_t *s = &r->s;
        if (!key) {
            if (!r->dir && s->id[0] && r->n_songs < r->max_songs) r->songs[r->n_songs++] = *s;
            if (!r->max_songs && r->max_albums && s->album_id[0]) {      /* a search: the album it is on */
                sub_album_t a = { 0 };
                memcpy(a.id, s->album_id, sizeof a.id);
                memcpy(a.name, s->album, sizeof a.name);
                memcpy(a.artist, s->artist, sizeof a.artist);
                snprintf(a.song, sizeof a.song, "%.*s", (int)sizeof a.song - 1, s->title);
                take_album(r, &a);
            }
            memset(s, 0, sizeof *s);
            r->dir = false;
        }
        else if (!strcmp(key, "id")) id(s->id, v);
        else if (!strcmp(key, "title")) TEXT(s->title);
        else if (!strcmp(key, "artist")) TEXT(s->artist);
        else if (!strcmp(key, "album")) TEXT(s->album);
        else if (!strcmp(key, "displayAlbumArtist")) TEXT(s->album_artist);
        else if (!strcmp(key, "albumId")) id(s->album_id, v);
        else if (!strcmp(key, "genre")) TEXT(s->genre);
        else if (!strcmp(key, "coverArt")) id(s->cover, v);
        else if (!strcmp(key, "suffix")) { if (strlen(v) < sizeof s->suffix) strcpy(s->suffix, v); }
        else if (!strcmp(key, "track")) s->track = small(v);
        else if (!strcmp(key, "discNumber")) s->disc = small(v);
        else if (!strcmp(key, "duration")) s->seconds = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(key, "size")) s->size = strtoull(v, NULL, 10);
        else if (!strcmp(key, "ms")) s->ms = (uint32_t)strtoul(v, NULL, 10);
        else if (!strcmp(key, "file")) s->file = strtoull(v, NULL, 16);
        else if (!strcmp(key, "isDir")) r->dir = !strcmp(v, "true");
    }
}

/* ---- files ---- */
sub_file_t sub_file_kind(const uint8_t *p, size_t n)
{
    if (n < 12) return SUB_FILE_ODD;
    if (!memcmp(p, "fLaC", 4)) return SUB_FILE_FLAC;
    if (!memcmp(p, "ID3", 3)) return SUB_FILE_MP3;                                  /* a few put it before other things: probing finds out */
    if (p[0] == 0xFF && (p[1] & 0xE6) == 0xE2) return SUB_FILE_MP3;
    if (!memcmp(p + 4, "ftyp", 4)) return SUB_FILE_M4A;
    if (!memcmp(p, "RIFF", 4) && !memcmp(p + 8, "WAVE", 4))                         /* some old programs wrapped an MP3 in one */
        return n >= 22 && !memcmp(p + 12, "fmt ", 4) && p[20] == 0x55 && !p[21] ? SUB_FILE_MP3 : SUB_FILE_WAV;
    if (!memcmp(p, "RF64", 4)) return SUB_FILE_WAV;
    if (!memcmp(p, "FORM", 4) && !memcmp(p + 8, "AIF", 3)) return SUB_FILE_AIFF;
    if (!memcmp(p, "\x30\x26\xB2\x75\x8E\x66\xCF\x11", 8)) return SUB_FILE_WMA;
    if (!memcmp(p, "OggS", 4)) return n >= 36 && !memcmp(p + 28, "OpusHead", 8) ? SUB_FILE_OPUS : n >= 35 && !memcmp(p + 28, "\1vorbis", 7) ? SUB_FILE_VORBIS : SUB_FILE_ODD;
    if (p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF) return SUB_FILE_JPEG;
    size_t i = !memcmp(p, "\xEF\xBB\xBF", 3) ? 3 : 0;
    while (i < n && blank((char)p[i])) i++;
    return i < n && (p[i] == '<' || p[i] == '{') ? SUB_FILE_ANSWER : SUB_FILE_ODD;
}

const char *sub_file_ext(sub_file_t k)
{
    static const char *const e[] = { [SUB_FILE_MP3] = "mp3", [SUB_FILE_M4A] = "m4a", [SUB_FILE_OPUS] = "opus", [SUB_FILE_VORBIS] = "ogg", [SUB_FILE_FLAC] = "flac", [SUB_FILE_WAV] = "wav", [SUB_FILE_AIFF] = "aiff", [SUB_FILE_WMA] = "wma" };
    return (size_t)k < sizeof e / sizeof *e && e[k] ? e[k] : "";
}

bool sub_playable(const char *suffix)
{
    static const char *const k[] = { "mp3", "m4a", "mp4", "opus", "ogg", "flac", "wav", "aif", "aiff", "aifc", "wma" };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) if (!strcasecmp(suffix, k[i])) return true;
    return !suffix[0];                       /* it doesn't say */
}

bool sub_place(const char *lib, const sub_album_t *a, const sub_song_t *s, char *dir, size_t dir_cap, char *stem, size_t stem_cap)
{
    char artist[61], album[61], title[61], no[16] = "";
    const char *by = a->list ? s->album_artist : a->artist;
    rf_sanitize(artist, sizeof artist, by[0] ? by : s->artist, "Unknown Artist");
    rf_sanitize(album, sizeof album, a->list ? s->album : a->name, "Unknown Album");
    rf_sanitize(title, sizeof title, s->title, "Untitled");
    if (s->track && s->disc > 1) snprintf(no, sizeof no, "%u-%02u ", s->disc, s->track);
    else if (s->track) snprintf(no, sizeof no, "%02u ", s->track);
    const int d = snprintf(dir, dir_cap, "%s/%s/%s", lib, artist, album), t = snprintf(stem, stem_cap, "%s%s", no, title);
    return d > 0 && (size_t)d < dir_cap && t > 0 && (size_t)t < stem_cap && d + t + 7 < 256;       /* the library's limit */
}
