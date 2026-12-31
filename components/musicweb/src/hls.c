#include "musicweb/hls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- playlists ---- */
static const char *line(const char **p, size_t *n)           /* the next one that isn't empty; NULL: no more */
{
    for (const char *s = *p; *s;) {
        const size_t k = strcspn(s, "\r\n");
        *p = s + k + (s[k] != 0);
        if (k) { *n = k; return s; }
        s = *p;
    }
    return NULL;
}
static bool begins(const char *s, size_t n, const char *with) { const size_t k = strlen(with); return n >= k && !memcmp(s, with, k); }
static const char *attr(const char *s, size_t n, const char *name, size_t *len)      /* NAME=value or NAME="value" */
{
    const size_t k = strlen(name);
    bool quoted = false;
    for (size_t i = 0; i + k < n; i++) {
        if (s[i] == '"') quoted = !quoted;
        if (quoted || memcmp(s + i, name, k) || s[i + k] != '=' || (i && s[i - 1] != ',' && s[i - 1] != ':')) continue;
        const char *v = s + i + k + 1, *end = s + n;
        const bool q = v < end && *v == '"';
        v += q;
        const char *e = v;
        while (e < end && *e != (q ? '"' : ',')) e++;
        *len = (size_t)(e - v);
        return v;
    }
    return NULL;
}
static bool has(const char *s, size_t n, const char *what) { const size_t k = strlen(what); for (size_t i = 0; i + k <= n; i++) if (!strncasecmp(s + i, what, k)) return true; return false; }

bool hls_variant(const char *text, char *out, size_t cap)
{
    const char *p = text, *s;
    size_t n;
    long best = -1;
    bool next = false;
    long worth = 0;
    while ((s = line(&p, &n))) {
        if (begins(s, n, "#EXT-X-STREAM-INF:")) {
            size_t k;
            const char *v = attr(s, n, "BANDWIDTH", &k);
            long bps = v ? strtol(v, NULL, 10) : 1;
            if (bps < 0 || bps > 100000000) bps = 1;
            v = attr(s, n, "CODECS", &k);
            const bool seen = attr(s, n, "RESOLUTION", &(size_t){ 0 }) || (v && (has(v, k, "avc") || has(v, k, "hvc") || has(v, k, "hev")));
            const bool cant = v && !has(v, k, "mp4a");
            /* only sound before pictures; of those the best sound, but no more of it than the Wi-Fi is sure to bring; with pictures the least */
            worth = cant ? 0 : seen ? 100000000 - bps : bps <= 330000 ? 200000000 + bps : 200000000 - bps / 1000;
            next = true;
        } else if (*s != '#' && next) {
            next = false;
            if (worth > best && n < cap) { best = worth; memcpy(out, s, n); out[n] = 0; }
        }
    }
    return best >= 0;
}

bool hls_info(const char *text, hls_info_t *o)
{
    const char *p = text, *s;
    size_t n, k;
    memset(o, 0, sizeof *o);
    if (!strstr(text, "#EXTM3U")) return false;
    while ((s = line(&p, &n))) {
        if (*s != '#') { o->n++; continue; }
        if (begins(s, n, "#EXT-X-MEDIA-SEQUENCE:")) o->first = strtoull(s + 22, NULL, 10);
        else if (begins(s, n, "#EXT-X-TARGETDURATION:")) { const double d = strtod(s + 22, NULL); o->target_ms = d > 0 && d < 60 ? (uint32_t)(d * 1000) : 0; }
        else if (begins(s, n, "#EXT-X-ENDLIST")) o->ended = true;
        else if (begins(s, n, "#EXT-X-MAP") || begins(s, n, "#EXT-X-BYTERANGE")) return false;
        else if (begins(s, n, "#EXT-X-KEY")) { const char *m = attr(s, n, "METHOD", &k); if (!m || k != 4 || memcmp(m, "NONE", 4)) return false; }
    }
    if (!o->target_ms) o->target_ms = 6000;
    if (o->first > UINT64_MAX / 2) o->first = 0;
    return true;
}

bool hls_piece(const char *text, uint64_t number, hls_piece_t *o)
{
    hls_info_t i;
    const char *p = text, *s;
    size_t n;
    if (!hls_info(text, &i) || number < i.first || number - i.first >= i.n) return false;
    uint64_t left = number - i.first;
    memset(o, 0, sizeof *o);
    while ((s = line(&p, &n))) {
        if (begins(s, n, "#EXTINF:")) {
            const double d = strtod(s + 8, NULL);
            o->ms = d > 0 && d < 600 ? (uint32_t)(d * 1000) : 0;
            const char *c = memchr(s, ',', n);
            size_t k = c ? (size_t)(s + n - c - 1) : 0;
            if (k >= sizeof o->title) k = sizeof o->title - 1;
            if (k) memcpy(o->title, c + 1, k);
            o->title[k] = 0;
            /* many write anything there: a file's name, "no desc" */
            if (!strstr(o->title, "title=\"") && !strstr(o->title, " - ")) o->title[0] = 0;
        } else if (*s != '#') {
            if (left--) { o->title[0] = 0; continue; }
            if (n >= sizeof o->url) return false;
            memcpy(o->url, s, n);
            o->url[n] = 0;
            return true;
        }
    }
    return false;
}

uint64_t hls_begin_at(const char *text, const hls_info_t *i)
{
    static const uint32_t enough = 12000;
    const char *p = text, *s;
    size_t n;
    uint32_t last[3] = { 0 };                                /* how long the last three are */
    while ((s = line(&p, &n))) if (begins(s, n, "#EXTINF:")) { const double d = strtod(s + 8, NULL); last[0] = last[1]; last[1] = last[2]; last[2] = d > 0 && d < 600 ? (uint32_t)(d * 1000) : 0; }
    uint32_t k = 0, ms = 0;
    while (k < 3 && k < i->n && ms < enough) ms += last[2 - k++];
    return i->first + i->n - k;
}

static void no_dots(char *path)                              /* "/a/./b/../c?d": "/a/c?d" */
{
    char *to = path;
    const char *p = path, *const end = path + strcspn(path, "?#");
    while (p < end) {                                        /* at a / */
        size_t n = 1 + strcspn(p + 1, "/?#");
        const bool last = p + n >= end;
        if (n == 2 && p[1] == '.') { if (last) *to++ = '/'; }
        else if (n == 3 && p[1] == '.' && p[2] == '.') { while (to > path && *--to != '/') { } if (last) *to++ = '/'; }
        else { memmove(to, p, n); to += n; }
        p += n;
    }
    memmove(to, end, strlen(end) + 1);
}
bool hls_join(char *out, size_t cap, const char *at, const char *to)
{
    int n;
    const char *slashes = strstr(at, "://");
    if (!strncasecmp(to, "http://", 7) || !strncasecmp(to, "https://", 8)) n = snprintf(out, cap, "%s", to);
    else if (!slashes) return false;
    else if (!strncmp(to, "//", 2)) n = snprintf(out, cap, "%.*s%s", (int)(slashes + 1 - at), at, to);
    else {
        const size_t root = (size_t)(slashes + 3 - at) + strcspn(slashes + 3, "/?#");
        size_t keep = root;
        if (*to != '/') for (size_t i = root; at[i] && !strchr("?#", at[i]); i++) if (at[i] == '/') keep = i;
        n = snprintf(out, cap, "%.*s%s%s", (int)keep, at, *to == '/' ? "" : "/", to);
    }
    if (n <= 0 || (size_t)n >= cap) return false;
    char *s = strstr(out, "://");
    if (s) { s += 3; s += strcspn(s, "/?#"); if (*s == '/') no_dots(s); }
    return true;
}

/* ---- pieces ---- */
void hls_un_begin(hls_un_t *u) { memset(u, 0, sizeof *u); u->pmt = u->pid = -1; }

static const uint8_t *table(const uint8_t *p, size_t n, uint8_t id, size_t *len)    /* a table that begins in this packet */
{
    if (!n || (size_t)p[0] + 1 + 3 > n) return NULL;
    n -= (size_t)p[0] + 1;
    p += p[0] + 1;
    if (p[0] != id) return NULL;
    const size_t k = (size_t)(p[1] & 15) << 8 | p[2];
    *len = k + 3 < n ? k + 3 : n;
    return p;
}
static bool packet(hls_un_t *u, void (*out)(void *, const uint8_t *, size_t), void *ctx)
{
    const uint8_t *p = u->pkt;
    const int pid = (p[1] & 31) << 8 | p[2];
    const bool start = p[1] & 0x40;
    size_t at = 4, len;
    if (p[1] & 0x80 || !(p[3] & 0x10)) return true;          /* damaged; or nothing in it */
    if (p[3] & 0x20) at += (size_t)p[4] + 1;
    if (at >= sizeof u->pkt) return true;
    const uint8_t *d = p + at;
    size_t n = sizeof u->pkt - at;
    if (!pid && start) {
        const uint8_t *t = table(d, n, 0, &len);
        for (size_t i = 8; t && i + 4 <= len; i += 4) if (t[i] || t[i + 1]) { u->pmt = (t[i + 2] & 31) << 8 | t[i + 3]; break; }
        return true;
    }
    if (pid == u->pmt && start) {
        const uint8_t *t = table(d, n, 2, &len);
        if (!t || len < 12) return true;
        int sound = -1;
        bool other = false;
        for (size_t i = 12 + ((size_t)(t[10] & 15) << 8 | t[11]); i + 5 <= len; i += 5 + ((size_t)(t[i + 3] & 15) << 8 | t[i + 4])) {
            if ((t[i] == 0x0F || t[i] == 3 || t[i] == 4) && sound < 0) sound = (t[i + 1] & 31) << 8 | t[i + 2];
            else if (t[i] == 0x11 || t[i] == 0x81 || t[i] == 0xDB || t[i] == 0xCF) other = true;       /* LATM, AC-3, encrypted */
        }
        if (sound != u->pid) { u->pid = sound; u->in = false; u->skip = 0; }
        return sound >= 0 || !other;
    }
    if (pid != u->pid) return true;
    if (start) {
        if (n < 9 || d[0] || d[1] || d[2] != 1) { u->in = false; return true; }
        u->in = true;
        u->skip = 9u + d[8];
    }
    if (!u->in) return true;
    const size_t k = u->skip < n ? u->skip : n;
    u->skip -= (uint32_t)k;
    if (n > k) out(ctx, d + k, n - k);
    return true;
}

bool hls_un_feed(hls_un_t *u, const uint8_t *data, size_t len, void (*out)(void *, const uint8_t *, size_t), void *ctx)
{
    while (len) {
        if (u->kind == HLS_NOT) return false;
        if (u->kind == HLS_PLAIN) { out(ctx, data, len); return true; }
        if (u->kind == HLS_TAG) {                            /* an ID3 tag, with the time in it */
            const size_t k = len < u->skip ? len : u->skip;
            u->skip -= (uint32_t)k;
            data += k;
            len -= k;
            if (!u->skip) u->kind = HLS_WHAT;
            continue;
        }
        const size_t want = u->kind == HLS_TS ? sizeof u->pkt : 10, k = len < want - u->n ? len : want - u->n;
        memcpy(u->pkt + u->n, data, k);
        u->n += k;
        data += k;
        len -= k;
        if (u->n < want) return true;
        const uint8_t *p = u->pkt;
        if (u->kind == HLS_TS) {
            if (p[0] != 0x47) {                              /* out of step: on to the next one */
                size_t i = 1;
                while (i < u->n && p[i] != 0x47) i++;
                u->n -= i;
                memmove(u->pkt, u->pkt + i, u->n);
                continue;
            }
            u->n = 0;
            if (!packet(u, out, ctx)) u->kind = HLS_NOT;
        } else if (!memcmp(p, "ID3", 3)) {
            u->skip = (uint32_t)(p[6] & 127) << 21 | (uint32_t)(p[7] & 127) << 14 | (uint32_t)(p[8] & 127) << 7 | (p[9] & 127);
            u->n = 0;
            u->kind = u->skip ? HLS_TAG : HLS_WHAT;
        } else if (p[0] == 0x47) u->kind = HLS_TS;           /* those ten bytes are of the first packet */
        else if (!memcmp(p + 4, "ftyp", 4) || !memcmp(p + 4, "styp", 4) || !memcmp(p + 4, "moof", 4) || !memcmp(p + 4, "sidx", 4)) u->kind = HLS_NOT;
        else { u->kind = HLS_PLAIN; u->n = 0; uint8_t b[10]; memcpy(b, p, 10); out(ctx, b, 10); }
    }
    return u->kind != HLS_NOT;
}
