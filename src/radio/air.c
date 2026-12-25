#include "radio/air.h"
#include "audiofiles/mp3_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define LOST_MAX (256 * 1024)               /* this much without a frame: it isn't sound we know */

/* ---- text ---- */
static size_t utf8_len(const uint8_t *p)    /* of a proper character, 0: it isn't one */
{
    const size_t n = p[0] < 0x80 ? 1 : p[0] >= 0xC2 && p[0] < 0xE0 ? 2 : (p[0] & 0xF0) == 0xE0 ? 3 : p[0] >= 0xF0 && p[0] < 0xF5 ? 4 : 0;
    for (size_t i = 1; i < n; i++) if ((p[i] & 0xC0) != 0x80) return 0;
    return n;
}

void air_utf8(char *out, size_t cap, const char *in)
{
    const uint8_t *p = (const uint8_t *)in;
    bool ok = true;
    for (const uint8_t *q = p; *q && ok;) { const size_t k = utf8_len(q); ok = k; q += k; }
    size_t n = 0;
    while (*p) {
        const size_t k = ok ? utf8_len(p) : 1, need = ok || *p < 0x80 ? k : 2;
        if (n + need >= cap) break;
        if (*p < 0x20 || *p == 0x7F) { if (n && out[n - 1] != ' ') out[n++] = ' '; }
        else if (*p == ' ' && !n) { }
        else if (!ok && *p >= 0x80) { out[n++] = (char)(0xC0 | *p >> 6); out[n++] = (char)(0x80 | (*p & 0x3F)); }
        else { memcpy(out + n, p, k); n += k; }
        p += k;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}

/* what stands from p up to `end`, or up to the next quotation mark if that isn't there; returns where it stopped */
static const char *upto(const char *p, const char *end, char *out, size_t cap)
{
    const char *e = p;
    while (*e && strncasecmp(e, end, strlen(end))) e++;
    if (!*e) e = p + strcspn(p, "\"");
    char t[2 * AIR_TEXT];
    snprintf(t, sizeof t, "%.*s", (int)(e - p), p);
    air_utf8(out, cap, t);
    return e;
}

bool air_song(const char *raw, char *artist, char *title, size_t cap)
{
    char s[2 * AIR_TEXT];
    artist[0] = title[0] = 0;
    air_utf8(s, sizeof s, raw);
    if (!strncasecmp(s, "title=\"", 7)) {    /* the same network's other way: title="...",artist="...",url="song_spot="M" ..." */
        const char *p = upto(strchr(raw, '"') + 1, "\",artist=\"", title, cap);
        if (!strncasecmp(p, "\",artist=\"", 10)) upto(p + 10, "\",url=\"", artist, cap);
        return title[0] && !strstr(raw, "song_spot=\"T\"");               /* T: an advertisement */
    }
    const char *quoted = strstr(raw, "text=\"");
    if (quoted) {                           /* one big network packs a whole record into it: song_spot="M" is music */
        if (!strstr(raw, "song_spot=\"M\"")) return false;
        char t[2 * AIR_TEXT];
        snprintf(t, sizeof t, "%.*s", (int)strcspn(quoted + 6, "\""), quoted + 6);
        air_utf8(title, cap, t);
        char *e = strstr(s, "text=\"");
        if (e) *e = 0;
        size_t n = strlen(s);
        while (n && strchr(" -", s[n - 1])) n--;
        s[n] = 0;
        air_utf8(artist, cap, s);
        return title[0];
    }
    char *d = strstr(s, " - ");
    if (d && d > s) { *d = 0; air_utf8(artist, cap, s); air_utf8(title, cap, d + 3); }
    else air_utf8(title, cap, !strncmp(s, "- ", 2) ? s + 2 : s);
    if (!title[0] && artist[0]) { memmove(title, artist, strlen(artist) + 1); artist[0] = 0; }
    return title[strspn(title, " -.")] != 0;
}

uint32_t air_song_ms(const char *raw)
{
    const char *p = strstr(raw, " length=\"");
    unsigned h, m, s;
    char q;
    if (!p || sscanf(p + 9, "%2u:%2u:%2u%c", &h, &m, &s, &q) != 4 || q != '"' || m > 59 || s > 59) return 0;
    const uint32_t all = h * 3600 + m * 60 + s;
    return all >= 30 && all <= 3600 ? all * 1000 : 0;
}

/* ---- addresses ---- */
bool air_split_url(const char *url, bool *tls, char *host, size_t cap, uint16_t *port, const char **path)
{
    if (!strncasecmp(url, "http://", 7)) { *tls = false; url += 7; }
    else if (!strncasecmp(url, "https://", 8)) { *tls = true; url += 8; }
    else return false;
    for (const char *p = url; *p; p++) if ((uint8_t)*p <= ' ' || *p == 0x7F) return false;
    const size_t all = strcspn(url, "/?#"), n = strcspn(url, ":/?#");
    if (!n || n >= cap || memchr(url, '@', all)) return false;
    memcpy(host, url, n);
    host[n] = 0;
    *port = *tls ? 443 : 80;
    if (url[n] == ':' && all > n + 1) {
        char *e;
        const unsigned long v = strtoul(url + n + 1, &e, 10);
        if (e != url + all || !v || v > 65535) return false;
        *port = (uint16_t)v;
    }
    *path = url + all;                      /* may be "", or begin with ? */
    return true;
}

bool air_at_home(const uint8_t *ip, size_t n)
{
    static const uint8_t v4[12] = { [10] = 0xFF, [11] = 0xFF };
    if (n == 16 && !memcmp(ip, v4, 12)) { ip += 12; n = 4; }
    if (n == 4) return ip[0] == 0 || ip[0] == 10 || ip[0] == 127 || ip[0] >= 224 || (ip[0] == 100 && (ip[1] & 0xC0) == 64) ||
                       (ip[0] == 169 && ip[1] == 254) || (ip[0] == 172 && (ip[1] & 0xF0) == 16) || (ip[0] == 192 && ip[1] == 168);
    return n != 16 || (ip[0] & 0xE0) != 0x20;                  /* all of the public IPv6 is 2000::/3 */
}

int air_request(char *out, size_t cap, const char *host, uint16_t port, bool tls, const char *path, bool titles, uint64_t from)
{
    char at[8] = "", range[48] = "";
    if (port != (tls ? 443 : 80)) snprintf(at, sizeof at, ":%u", port);
    if (from) snprintf(range, sizeof range, "Range: bytes=%llu-\r\n", (unsigned long long)from);
    /* MusicBrainz wants to know where to complain. Nobody else is told */
    const char *who = !strcmp(host, "musicbrainz.org") ? " ( https://github.com/davidcode26/TapeDeck )" : "";
    const int n = snprintf(out, cap, "GET %s%.*s HTTP/1.1\r\nHost: %s%s\r\nUser-Agent: TapeDeck/0.2%s\r\nAccept: */*\r\n%s%sConnection: close\r\n\r\n",
                           *path == '/' ? "" : "/", (int)strcspn(path, "#"), path, host, at, who, titles ? "Icy-MetaData: 1\r\n" : "", range);
    return n > 0 && (size_t)n < cap ? n : 0;
}

int air_post(char *out, size_t cap, const char *host, uint16_t port, bool tls, const char *path, const char *action, size_t len)
{
    char at[8] = "";
    if (port != (tls ? 443 : 80)) snprintf(at, sizeof at, ":%u", port);
    const int n = snprintf(out, cap, "POST %s%.*s HTTP/1.1\r\nHost: %s%s\r\nUser-Agent: TapeDeck/0.2 UPnP/1.0 DLNADOC/1.50\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPACTION: \"%s\"\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
                           *path == '/' ? "" : "/", (int)strcspn(path, "#"), path, host, at, action, (unsigned)len);
    return n > 0 && (size_t)n < cap ? n : 0;
}

/* `to` as seen from a->url, into a->url */
static bool move_to(air_t *a, const char *to)
{
    char *const u = a->to_url;
    int n;
    const char *slashes = strstr(a->url, "://");
    if (!strncasecmp(to, "http://", 7) || !strncasecmp(to, "https://", 8)) n = snprintf(u, sizeof a->to_url, "%s", to);
    else if (!slashes) return false;
    else if (!strncmp(to, "//", 2)) n = snprintf(u, sizeof a->to_url, "%.*s%s", (int)(slashes + 1 - a->url), a->url, to);
    else {
        const size_t root = (size_t)(slashes + 3 - a->url) + strcspn(slashes + 3, "/?#");
        size_t keep = root;
        if (*to != '/') for (size_t i = root; a->url[i] && !strchr("?#", a->url[i]); i++) if (a->url[i] == '/') keep = i;
        n = snprintf(u, sizeof a->to_url, "%.*s%s%s", (int)keep, a->url, *to == '/' ? "" : "/", to);
    }
    if (n <= 0 || (size_t)n >= sizeof a->to_url) return false;
    memcpy(a->url, u, (size_t)n + 1);
    return true;
}

/* ---- a playlist instead of the sound: the first address in it ---- */
static air_result_t from_list(air_t *a)
{
    a->buf[a->n < sizeof a->buf ? a->n : sizeof a->buf - 1] = 0;
    char *s = (char *)a->buf;
    if (strstr(s, "#EXT-X-")) return AIR_CANT_PLAY;
    for (char *l = strtok(s, "\r\n"); l; l = strtok(NULL, "\r\n")) {
        l += strspn(l, " \t\xEF\xBB\xBF");
        if (!strncasecmp(l, "File", 4) && strchr(l, '=')) l = strchr(l, '=') + 1;
        l[strcspn(l, " \t")] = 0;
        if (!strncasecmp(l, "http://", 7) || !strncasecmp(l, "https://", 8)) return move_to(a, l) ? AIR_GO_TO : AIR_CANT_PLAY;
    }
    return AIR_CANT_PLAY;
}

/* ---- frames ---- */
static size_t adts(const uint8_t *p, air_fmt_t *f, size_t *head)        /* 7 bytes; the whole size, 0: isn't one */
{
    static const uint32_t rates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000 };
    const unsigned r = p[2] >> 2 & 15, ch = (p[2] & 1u) << 2 | p[3] >> 6;
    const size_t size = (size_t)(p[3] & 3) << 11 | (size_t)p[4] << 3 | p[5] >> 5;
    *head = p[1] & 1 ? 7 : 9;
    if (p[0] != 0xFF || (p[1] & 0xF6) != 0xF0 || p[2] >> 6 != 1 || r >= 12 || ch > 2 || p[6] & 3 || size <= *head) return 0;
    *f = (air_fmt_t){ .codec = AIR_AAC, .ch = (uint8_t)(ch ? ch : 2), .samples = 1024, .rate = rates[r] };
    f->kbps = (uint16_t)(size * 8 * f->rate / 1024 / 1000);
    return size;
}

static size_t frame_at(const uint8_t *p, air_fmt_t *f, size_t *head, uint32_t *sig)
{
    mp3_hdr_t h;
    size_t n = adts(p, f, head);
    if (n) { *sig = 0x80000000u | (uint32_t)(p[1] & 0xF8) << 8 | (p[2] & 0xFC); return n; }
    if (p[0] != 0xFF || !mp3_header(p, &h)) return 0;
    *head = 0;
    *f = (air_fmt_t){ .codec = AIR_MP3, .ch = (uint8_t)h.ch, .samples = (uint16_t)h.spf, .kbps = (uint16_t)(h.bitrate / 1000), .rate = h.rate };
    *sig = 0x40000000u | (uint32_t)(p[1] & 0xFE) << 8 | (p[2] & 0x0C);
    return h.size;
}

/* An ID3 tag in front of a file may have a picture larger than what we would search for sound. True: wait, or it's being skipped */
static bool tagged(air_t *a)
{
    if (!a->to.song || a->eaten || (a->partial && a->to.from) || memcmp(a->buf, "ID3", a->n < 3 ? a->n : 3)) return false;
    if (a->n < 10) return true;
    const uint8_t *b = a->buf;
    const uint64_t size = 10 + ((uint64_t)(b[6] & 127) << 21 | (uint32_t)(b[7] & 127) << 14 | (uint32_t)(b[8] & 127) << 7 | (b[9] & 127)) + (b[5] & 0x10 ? 10 : 0);
    const size_t k = size < a->n ? (size_t)size : a->n;
    a->skip = size - k;
    a->eaten = k;
    a->n -= k;
    memmove(a->buf, a->buf + k, a->n);
    return a->skip != 0;
}

static air_result_t frames(air_t *a)
{
    size_t at = 0;
    air_result_t rc = AIR_OK;
    if (tagged(a)) return AIR_OK;
    if (!a->frames && a->n >= 7 && (!memcmp(a->buf, "#EXTM3U", 7) || !strncasecmp((char *)a->buf, "http://", 7) || !strncasecmp((char *)a->buf, "https:/", 7) || !memcmp(a->buf, "[playli", 7))) {
        a->list = true;
        return AIR_OK;
    }
    if (!a->frames && a->n >= 4 && (!memcmp(a->buf, "OggS", 4) || !memcmp(a->buf, "fLaC", 4))) return AIR_CANT_PLAY;
    while (a->n - at >= 7) {
        const uint8_t *p = a->buf + at;
        air_fmt_t f, f2;
        size_t head, head2;
        uint32_t sig, sig2;
        const size_t size = frame_at(p, &f, &head, &sig);
        bool ok = size && size <= AIR_FRAME && (!a->sig || sig == a->sig);
        if (ok && a->n - at < size + (a->sig ? 0 : 7)) break;            /* the rest of it is on its way */
        if (ok && !a->sig) ok = frame_at(p + size, &f2, &head2, &sig2) && sig2 == sig;       /* two in a row: that is no chance */
        if (!ok) {
            a->sig = 0;
            at++;
            if (++a->lost > LOST_MAX) { rc = AIR_CANT_PLAY; break; }
            continue;
        }
        a->sig = sig;
        a->lost = 0;
        a->fmt = f;
        a->frames++;
        a->at = (a->partial ? a->to.from : 0) + a->eaten + at;
        a->to.frame(a->to.ctx, &f, p + head, size - head);
        at += size;
    }
    a->n -= at;
    a->eaten += at;
    memmove(a->buf, a->buf + at, a->n);
    return rc;
}

static air_result_t sound(air_t *a, const uint8_t *p, size_t len)
{
    a->passed += len;
    if (a->to.body) { a->to.body(a->to.ctx, p, len); return AIR_OK; }
    while (len) {
        if (a->skip) {
            const size_t s = len < a->skip ? len : (size_t)a->skip;
            a->skip -= s;
            a->eaten += s;
            p += s;
            len -= s;
            continue;
        }
        const size_t room = sizeof a->buf - 1 - a->n, k = len < room ? len : room;
        memcpy(a->buf + a->n, p, k);
        a->n += k;
        p += k;
        len -= k;
        if (!a->list) { const air_result_t rc = frames(a); if (rc) return rc; }
        if (a->list && a->n == sizeof a->buf - 1) return from_list(a);
    }
    return AIR_OK;
}

/* ---- titles ---- */
static void give_title(air_t *a)
{
    a->meta[a->meta_len] = 0;
    char *s = strstr(a->meta, "StreamTitle='");
    if (!s) return;
    s += 13;
    char *e = strstr(s, "';");                                 /* it may have ' in it */
    if (!e && (e = strrchr(s, '\'')) == NULL) e = s + strlen(s);
    *e = 0;
    a->to.title(a->to.ctx, s);
}

static air_result_t untitle(air_t *a, const uint8_t *p, size_t len)
{
    if (!a->meta_every) return sound(a, p, len);
    while (len) {
        if (a->meta_n < 0) {
            const size_t k = len < a->meta_left ? len : a->meta_left;
            const air_result_t rc = sound(a, p, k);
            if (rc) return rc;
            p += k;
            len -= k;
            a->meta_left -= (uint32_t)k;
            if (!a->meta_left) a->meta_n = 0;
        } else if (!a->meta_n) {
            a->meta_n = *p++ * 16;
            len--;
            a->meta_len = 0;
            if (!a->meta_n) { a->meta_n = -1; a->meta_left = a->meta_every; }
        } else {
            const size_t k = len < (size_t)a->meta_n ? len : (size_t)a->meta_n;
            memcpy(a->meta + a->meta_len, p, k);
            a->meta_len += k;
            p += k;
            len -= k;
            a->meta_n -= (int)k;
            if (!a->meta_n) { give_title(a); a->meta_n = -1; a->meta_left = a->meta_every; }
        }
    }
    return AIR_OK;
}

/* ---- chunks: "1f4\r\n" 500 bytes "\r\n" ---- */
enum { CH_SIZE, CH_REST_OF_LINE, CH_DATA, CH_AFTER, CH_DONE };
static air_result_t unchunk(air_t *a, const uint8_t *p, size_t len)
{
    if (!a->chunked) return untitle(a, p, len);
    while (len) {
        if (a->chunk_at == CH_DATA) {
            const size_t k = len < a->chunk_left ? len : (size_t)a->chunk_left;
            const air_result_t rc = untitle(a, p, k);
            if (rc) return rc;
            p += k;
            len -= k;
            a->chunk_left -= k;
            if (!a->chunk_left) a->chunk_at = CH_AFTER;
            continue;
        }
        const uint8_t c = *p++;
        len--;
        if (a->chunk_at == CH_DONE) return AIR_OK;
        if (a->chunk_at == CH_AFTER) { if (c == '\n') a->chunk_at = CH_SIZE; continue; }
        const int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
        if (a->chunk_at == CH_SIZE && d >= 0) {
            if (a->chunk_left >> 32) return AIR_CANT_PLAY;
            a->chunk_left = a->chunk_left << 4 | (unsigned)d;
        }
        else if (c == '\n') a->chunk_at = a->chunk_left ? CH_DATA : CH_DONE;
        else a->chunk_at = CH_REST_OF_LINE;
    }
    return AIR_OK;
}

/* ---- the header ---- */
static const char *value(const char *line, const char *name)
{
    const size_t n = strlen(name);
    if (strncasecmp(line, name, n) || line[n] != ':') return NULL;
    line += n + 1;
    return line + strspn(line, " \t");
}

static air_result_t header(air_t *a)        /* a line of it */
{
    const char *l = a->line, *v;
    if (a->first_line) {
        a->first_line = false;
        const char *sp = strchr(l, ' ');
        if ((strncmp(l, "HTTP/", 5) && strncmp(l, "ICY", 3)) || !sp) return AIR_REFUSED;
        a->status = atoi(sp + 1);
        return AIR_OK;
    }
    if (*l) {
        if ((v = value(l, "Location"))) a->moved = move_to(a, v);
        else if ((v = value(l, "Transfer-Encoding"))) a->chunked = !strncasecmp(v, "chunked", 7);
        else if ((v = value(l, "Content-Length"))) a->length = *v >= '0' && *v <= '9' ? strtoull(v, NULL, 10) : UINT64_MAX;
        else if ((v = value(l, "Content-Range"))) a->partial = !strncasecmp(v, "bytes ", 6) && v[6] >= '0' && v[6] <= '9' && strtoull(v + 6, NULL, 10) == a->to.from;
        else if ((v = value(l, "icy-metaint"))) { const long m = atol(v); a->meta_every = a->meta_left = m > 0 && m < 1 << 24 ? (uint32_t)m : 0; }
        else if ((v = value(l, "Content-Type")))
            a->list = !strncasecmp(v, "audio/x-mpegurl", 15) || !strncasecmp(v, "audio/mpegurl", 13) || !strncasecmp(v, "application/vnd.apple.mpegurl", 29) ||
                      !strncasecmp(v, "application/x-mpegurl", 21) || !strncasecmp(v, "audio/x-scpls", 13) || !strncasecmp(v, "application/pls", 15);
        return AIR_OK;
    }
    if (a->status == 100) { a->first_line = true; return AIR_OK; }
    if (a->status >= 300 && a->status < 400) return a->moved ? AIR_GO_TO : AIR_REFUSED;
    if (a->status != 200 && !(a->status == 206 && (a->to.file || a->to.song) && a->to.from && a->partial)) return AIR_REFUSED;
    a->partial = a->status == 206;
    a->in_body = true;
    if (a->to.body) a->list = false;
    return AIR_OK;
}

void air_begin(air_t *a, const char *url, const air_to_t *to)
{
    memset(a, 0, sizeof *a);
    a->to = *to;
    snprintf(a->url, sizeof a->url, "%s", url);
    a->first_line = true;
    a->meta_n = -1;
    a->length = UINT64_MAX;
}

air_result_t air_feed(air_t *a, const uint8_t *data, size_t len)
{
    if (a->failed) return AIR_REFUSED;
    air_result_t rc = AIR_OK;
    while (len && !a->in_body && !rc) {
        const char c = (char)*data++;
        len--;
        if (c == '\n') {
            while (a->line_n && a->line[a->line_n - 1] == '\r') a->line_n--;
            a->line[a->line_n] = 0;
            a->line_n = 0;
            rc = header(a);
        } else if (a->line_n < sizeof a->line - 1) a->line[a->line_n++] = c;     /* what doesn't fit isn't one we need */
    }
    if (!rc && len) rc = unchunk(a, data, len);
    a->failed = rc != AIR_OK;
    return rc;
}

air_result_t air_end(air_t *a) { return a->failed ? AIR_REFUSED : a->list && a->n ? from_list(a) : AIR_OK; }
bool         air_whole(const air_t *a) { return a->in_body && (a->chunked ? a->chunk_at == CH_DONE : a->passed == a->length); }
