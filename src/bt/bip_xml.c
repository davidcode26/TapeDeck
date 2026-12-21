#include "bip_xml.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* value of attr="..." inside [p, end), copied to out; false if absent */
static bool attr(const char *p, const char *end, const char *name, char *out, size_t cap)
{
    size_t nl = strlen(name);
    for (const char *q = p; q + nl + 2 < end; q++) {
        if (strncmp(q, name, nl) || q[nl] != '=' || (q[nl + 1] != '"' && q[nl + 1] != '\'')) continue;
        if (q > p && q[-1] != ' ' && q[-1] != '\t' && q[-1] != '\n' && q[-1] != '\r') continue;
        char quote = q[nl + 1];
        const char *v = q + nl + 2, *e = memchr(v, quote, (size_t)(end - v));
        if (!e || (size_t)(e - v) >= cap) return false;
        memcpy(out, v, (size_t)(e - v));
        out[e - v] = 0;
        return true;
    }
    return false;
}

static bool parse_wh(const char *s, uint32_t *w, uint32_t *h, const char **rest)
{
    char *e;
    unsigned long a = strtoul(s, &e, 10);
    if (e == s || *e != '*') return false;
    const char *s2 = e + 1;
    unsigned long b = strtoul(s2, &e, 10);
    if (e == s2) return false;
    *w = (uint32_t)a; *h = (uint32_t)b;
    if (rest) *rest = e;
    return true;
}

bool bip_pick_jpeg(const char *xml, size_t len, uint32_t max_px, uint32_t *bw, uint32_t *bh)
{
    const char *p = xml, *end = xml + len;
    uint64_t best = 0;
    *bw = *bh = 0;
    while (p < end) {
        const char *lt = memchr(p, '<', (size_t)(end - p));
        if (!lt) break;
        const char *gt = memchr(lt, '>', (size_t)(end - lt));
        if (!gt) break;
        size_t tl = (size_t)(gt - lt);
        bool is_img = (tl > 7 && !strncmp(lt + 1, "native", 6)) || (tl > 8 && !strncmp(lt + 1, "variant", 7));
        char enc[16], px[48];
        if (is_img && attr(lt, gt, "encoding", enc, sizeof enc) && !strcmp(enc, "JPEG") &&
            attr(lt, gt, "pixel", px, sizeof px)) {
            uint32_t w1, h1, w = 0, h = 0;
            const char *rest;
            if (parse_wh(px, &w1, &h1, &rest)) {
                uint32_t w2, h2;
                if (*rest == '-' && parse_wh(rest + 1, &w2, &h2, NULL)) {
                    uint32_t s = w2 < h2 ? w2 : h2;
                    if (s > max_px) s = max_px;
                    if (s >= w1 && s >= h1) { w = h = s; }
                } else if (w1 <= max_px && h1 <= max_px) {
                    w = w1; h = h1;
                }
                if ((uint64_t)w * h > best) { best = (uint64_t)w * h; *bw = w; *bh = h; }
            }
        }
        p = gt + 1;
    }
    return best > 0;
}

size_t bip_descriptor(char *out, size_t cap, uint32_t w, uint32_t h)
{
    int n = snprintf(out, cap,
                     "<image-descriptor version=\"1.0\">\r\n"
                     "<image encoding=\"JPEG\" pixel=\"%u*%u\"/>\r\n"
                     "</image-descriptor>", (unsigned)w, (unsigned)h);
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}

bool jpeg_size(const uint8_t *p, size_t len, uint16_t *w, uint16_t *h)
{
    if (len < 4 || p[0] != 0xFF || p[1] != 0xD8) return false;
    size_t i = 2;
    while (i + 4 <= len) {
        if (p[i] != 0xFF) return false;
        uint8_t m = p[i + 1];
        if (m == 0xFF) { i++; continue; }                         /* fill byte */
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { i += 2; continue; }
        if (m == 0xD9 || m == 0xDA) return false;                 /* no SOF before the scan */
        size_t seg = (size_t)p[i + 2] << 8 | p[i + 3];
        bool sof = m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC;
        if (sof) {
            if (i + 9 > len) return false;
            *h = (uint16_t)(p[i + 5] << 8 | p[i + 6]);
            *w = (uint16_t)(p[i + 7] << 8 | p[i + 8]);
            return *w && *h;
        }
        i += 2 + seg;
    }
    return false;
}
