#include "webtext/webtext.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- text ---- */
static size_t utf8_len(const uint8_t *p)    /* of a proper character, 0: it isn't one */
{
    const size_t n = p[0] < 0x80 ? 1 : p[0] >= 0xC2 && p[0] < 0xE0 ? 2 : (p[0] & 0xF0) == 0xE0 ? 3 : p[0] >= 0xF0 && p[0] < 0xF5 ? 4 : 0;
    for (size_t i = 1; i < n; i++) if ((p[i] & 0xC0) != 0x80) return 0;
    return n;
}

void web_utf8(char *out, size_t cap, const char *in)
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

/* ---- addresses ---- */
bool web_url_split(const char *url, bool *tls, char *host, size_t cap, uint16_t *port, const char **path)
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

void web_url_add(char *out, size_t cap, size_t *n, const char *s)
{
    for (; *s; s++) {
        const uint8_t c = (uint8_t)*s;
        const bool as_is = c < 128 && (isalnum(c) || strchr("-_.~", c));
        if (*n + (as_is ? 1u : 3u) >= cap) { *n = cap; return; }
        if (as_is) out[(*n)++] = (char)c;
        else *n += (size_t)snprintf(out + *n, 4, "%%%02X", c);
        out[*n] = 0;
    }
}

/* ---- JSON ---- */
enum { J_OUT, J_STR, J_BARE };

void web_json_begin(web_json_t *j, void (*pair)(void *, const char *, const char *), void *ctx)
{
    memset(j, 0, sizeof *j);
    j->pair = pair;
    j->ctx = ctx;
    j->level = 2;
}

static void put(web_json_t *j, char c)       /* what is too long is cut: web_utf8 takes care of half a character */
{
    char *b = !j->is_val ? j->key : j->to ? j->to : j->val;
    const size_t cap = !j->is_val ? sizeof j->key : j->to ? j->to_cap : sizeof j->val;
    if (j->n < cap - 1) b[j->n++] = c;
}

static void put_uni(web_json_t *j, uint32_t c)
{
    if (c < 0x20 && !(c == '\n' && j->to && j->is_val)) c = ' ';
    if (c < 0x80) { put(j, (char)c); return; }
    if (c < 0x800) put(j, (char)(0xC0 | c >> 6));
    else {
        if (c < 0x10000) put(j, (char)(0xE0 | c >> 12));
        else { put(j, (char)(0xF0 | c >> 18)); put(j, (char)(0x80 | (c >> 12 & 63))); }
        put(j, (char)(0x80 | (c >> 6 & 63)));
    }
    put(j, (char)(0x80 | (c & 63)));
}

static void ended(web_json_t *j)
{
    char *v = j->to ? j->to : j->val;
    (j->is_val ? v : j->key)[j->n] = 0;
    if (j->is_val) {
        size_t k = j->n;                    /* cut in the middle of a character? */
        while (k && k + 4 > j->n && (v[k - 1] & 0xC0) == 0x80) k--;
        if (k && (v[k - 1] & 0xC0) == 0xC0 && k - 1 + ((uint8_t)v[k - 1] >= 0xF0 ? 4u : (uint8_t)v[k - 1] >= 0xE0 ? 3u : 2u) > j->n) v[k - 1] = 0;
        if (j->depth == j->level) j->pair(j->ctx, j->key, v);
    }
    j->at = J_OUT;
}

bool web_json_feed(web_json_t *j, const char *p, size_t len)
{
    for (; len && !j->bad; p++, len--) {
        const char c = *p;
        if (j->at == J_STR) {
            if (j->esc == 1) {
                j->esc = 0;
                if (c == 'u') { j->esc = 2; j->uni = 0; }
                else put_uni(j, c == 'n' ? '\n' : c == 't' || c == 'r' || c == 'b' || c == 'f' ? ' ' : (uint8_t)c);
            } else if (j->esc) {
                const int d = isdigit((unsigned char)c) ? c - '0' : isxdigit((unsigned char)c) ? (c | 32) - 'a' + 10 : -1;
                if (d < 0) { j->bad = true; break; }
                j->uni = (uint16_t)(j->uni << 4 | d);
                if (++j->esc == 6) {
                    j->esc = 0;
                    if (j->uni >= 0xD800 && j->uni < 0xDC00) j->high = j->uni;
                    else if (j->uni >= 0xDC00 && j->uni < 0xE000) { if (j->high) put_uni(j, 0x10000u + ((j->high - 0xD800u) << 10) + (j->uni - 0xDC00u)); j->high = 0; }
                    else put_uni(j, j->uni);
                }
            } else if (c == '\\') j->esc = 1;
            else if (c == '"') ended(j);
            else put(j, c);
            continue;
        }
        if (j->at == J_BARE) {
            if (!strchr(",}] \r\n\t", c)) { put(j, c); continue; }
            ended(j);
        }
        switch (c) {
        case '[': case '{': if (++j->depth > 8) j->bad = true; j->is_val = false; j->n = 0; break;
        case ']': case '}':
            if (!j->depth) { j->bad = true; break; }
            if (c == '}' && j->depth == j->level) j->pair(j->ctx, NULL, NULL);
            j->depth--;
            break;
        case ':': j->is_val = true; break;
        case ',': j->is_val = false; break;
        case '"': j->at = J_STR; j->n = 0; j->high = 0; break;
        case ' ': case '\r': case '\n': case '\t': break;
        default:
            if (!j->depth || (!j->is_val && j->depth <= 2)) { j->bad = true; break; }
            j->at = J_BARE;
            j->n = 0;
            put(j, c);
        }
    }
    return !j->bad;
}
