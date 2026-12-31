#include "audiofiles/mp3_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIN        8192
#define SYNC_MAX   (128 * 1024)      /* how far to look for the first frame */
#define COVER_MAX  (4u * 1024 * 1024)
#define RUNUP      10                /* frames decoded before a seek target (bit reservoir) */

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t be24(const uint8_t *p) { return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]; }
static uint32_t syncsafe(const uint8_t *p) { return (uint32_t)(p[0] & 0x7F) << 21 | (uint32_t)(p[1] & 0x7F) << 14 | (uint32_t)(p[2] & 0x7F) << 7 | (p[3] & 0x7F); }

/* ---- text ---------------------------------------------------------------------------- */
static size_t put_utf8(char *d, size_t cap, size_t n, uint32_t c)
{
    size_t need = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    if (n + need >= cap) return SIZE_MAX;                       /* full: stop on a whole character */
    static const uint8_t lead[] = { 0, 0, 0xC0, 0xE0, 0xF0 };
    for (size_t i = need; i-- > 1;) { d[n + i] = (char)(0x80 | (c & 0x3F)); c >>= 6; }
    d[n] = (char)(need == 1 ? c : lead[need] | c);
    return n + need;
}

/* ID3 text (first of several values) to UTF-8. enc: 0 Latin-1, 1 UTF-16 with BOM, 2 UTF-16BE, 3 UTF-8 */
static size_t text_raw(char *d, size_t cap, uint8_t enc, const uint8_t *s, size_t len)
{
    size_t n = 0, i = 0;
    if (enc == 1 || enc == 2) {
        bool le = false;
        if (len >= 2 && s[0] == 0xFF && s[1] == 0xFE) { le = true; i = 2; }
        else if (len >= 2 && s[0] == 0xFE && s[1] == 0xFF) i = 2;
        else if (enc == 1) le = true;                           /* no BOM: Windows taggers mean little-endian */
        while (i + 2 <= len) {
            uint32_t c = le ? s[i] | (uint32_t)s[i + 1] << 8 : (uint32_t)s[i] << 8 | s[i + 1];
            i += 2;
            if (!c) break;
            if (c >= 0xD800 && c < 0xDC00 && i + 2 <= len) {
                uint32_t lo = le ? s[i] | (uint32_t)s[i + 1] << 8 : (uint32_t)s[i] << 8 | s[i + 1];
                if (lo >= 0xDC00 && lo < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
            }
            if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
            size_t k = put_utf8(d, cap, n, c);
            if (k == SIZE_MAX) break;
            n = k;
        }
    } else if (enc == 3) {
        while (i < len && s[i]) i++;
        n = i;
        if (n >= cap) { n = cap - 1; while (n && (s[n] & 0xC0) == 0x80) n--; }
        memcpy(d, s, n);
    } else {
        for (; i < len && s[i]; i++) {
            size_t k = put_utf8(d, cap, n, s[i]);
            if (k == SIZE_MAX) break;
            n = k;
        }
    }
    d[n] = 0;
    return n;
}

static void text_utf8(char *d, size_t cap, uint8_t enc, const uint8_t *s, size_t len);
void id3_text(char *d, size_t cap, uint8_t enc, const uint8_t *s, size_t len) { text_utf8(d, cap, enc, s, len); }
static void text_utf8(char *d, size_t cap, uint8_t enc, const uint8_t *s, size_t len)
{
    size_t n = text_raw(d, cap, enc, s, len);
    while (n && d[n - 1] == ' ') n--;                           /* ID3v1 pads with spaces */
    d[n] = 0;
}

static const char *const GENRES[] = {
    "Blues", "Classic Rock", "Country", "Dance", "Disco", "Funk", "Grunge", "Hip-Hop", "Jazz", "Metal",
    "New Age", "Oldies", "Other", "Pop", "R&B", "Rap", "Reggae", "Rock", "Techno", "Industrial",
    "Alternative", "Ska", "Death Metal", "Pranks", "Soundtrack", "Euro-Techno", "Ambient", "Trip-Hop", "Vocal", "Jazz+Funk",
    "Fusion", "Trance", "Classical", "Instrumental", "Acid", "House", "Game", "Sound Clip", "Gospel", "Noise",
    "Alternative Rock", "Bass", "Soul", "Punk", "Space", "Meditative", "Instrumental Pop", "Instrumental Rock", "Ethnic", "Gothic",
    "Darkwave", "Techno-Industrial", "Electronic", "Pop-Folk", "Eurodance", "Dream", "Southern Rock", "Comedy", "Cult", "Gangsta",
    "Top 40", "Christian Rap", "Pop/Funk", "Jungle", "Native American", "Cabaret", "New Wave", "Psychedelic", "Rave", "Showtunes",
    "Trailer", "Lo-Fi", "Tribal", "Acid Punk", "Acid Jazz", "Polka", "Retro", "Musical", "Rock & Roll", "Hard Rock",
    "Folk", "Folk-Rock", "National Folk", "Swing", "Fast Fusion", "Bebop", "Latin", "Revival", "Celtic", "Bluegrass",
    "Avantgarde", "Gothic Rock", "Progressive Rock", "Psychedelic Rock", "Symphonic Rock", "Slow Rock", "Big Band", "Chorus", "Easy Listening", "Acoustic",
    "Humour", "Speech", "Chanson", "Opera", "Chamber Music", "Sonata", "Symphony", "Booty Bass", "Primus", "Porn Groove",
    "Satire", "Slow Jam", "Club", "Tango", "Samba", "Folklore", "Ballad", "Power Ballad", "Rhythmic Soul", "Freestyle",
    "Duet", "Punk Rock", "Drum Solo", "A Cappella", "Euro-House", "Dance Hall",
};
#define NGENRES (sizeof GENRES / sizeof GENRES[0])

/* "17", "(17)", "(17)Rock" and plain names */
static void set_genre(media_info_t *mi, const char *s)
{
    const char *p = s;
    if (*p == '(') p++;
    if (*p >= '0' && *p <= '9') {
        char *e;
        unsigned long n = strtoul(p, &e, 10);
        if (*s == '(' && *e == ')' && e[1]) { snprintf(mi->genre, sizeof mi->genre, "%s", e + 1); return; }
        if ((*s == '(' ? *e == ')' : !*e) && n < NGENRES) { snprintf(mi->genre, sizeof mi->genre, "%s", GENRES[n]); return; }
    }
    snprintf(mi->genre, sizeof mi->genre, "%s", s);
}

void id3_genre(media_info_t *mi, const char *s) { set_genre(mi, s); }

/* ---- ID3v2 --------------------------------------------------------------------------- */
typedef struct { bf_t *f; const uint8_t *mem; uint32_t base, len; } src_t;   /* tag body in the file, or in memory */

static bool src_read(const src_t *s, uint32_t off, void *buf, uint32_t n)
{
    if (off > s->len || n > s->len - off) return false;
    if (s->mem) { memcpy(buf, s->mem + off, n); return true; }
    return bf_seek(s->f, s->base + off) == 0 && bf_read(s->f, buf, n) == n;
}

static uint32_t deunsync(uint8_t *b, uint32_t n)               /* FF 00 -> FF */
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        b[o++] = b[i];
        if (b[i] == 0xFF && i + 1 < n && b[i + 1] == 0) i++;
    }
    return o;
}

/* Cover frame body: encoding, MIME (or 3 letters in v2.2), picture type, description, image */
static bool take_picture(uint8_t *b, uint32_t n, bool v22, uint8_t **img, size_t *len, bool *front)
{
    uint32_t p = 1;
    if (n < 8) return false;
    if (v22) p += 3;
    else { while (p < n && b[p]) p++; p++; }
    if (p >= n) return false;
    *front = b[p++] == 3;
    if (b[0] == 1 || b[0] == 2) { while (p + 1 < n && (b[p] || b[p + 1])) p += 2; p += 2; }
    else { while (p < n && b[p]) p++; p++; }
    if (p + 4 > n) return false;
    memmove(b, b + p, n - p);
    *img = b;
    *len = n - p;
    return true;
}

/* ---- lyrics: LRC or plain text ---- */
#define LYRICS_MAX (256u * 1024)
typedef struct { char *text; bool timed; } words_t;

/* past one zero-terminated string */
static uint32_t skip_str(const uint8_t *b, uint32_t p, uint32_t n, uint8_t enc)
{
    if (enc == 1 || enc == 2) { while (p + 1 < n && (b[p] || b[p + 1])) p += 2; p += 2; }
    else { while (p < n && b[p]) p++; p++; }
    return p < n ? p : n;
}

/* USLT: encoding, language, description, text */
static char *plain_words(const uint8_t *b, uint32_t n)
{
    if (n < 5) return NULL;
    uint32_t p = skip_str(b, 4, n, b[0]);
    size_t cap = (size_t)(n - p) * 2 + 4;
    char *t = malloc(cap);
    if (!t) return NULL;
    text_utf8(t, cap, b[0], b + p, n - p);
    if (!t[0]) { free(t); return NULL; }
    return t;
}

/* SYLT: encoding, language, time unit, kind, description, then text and time in turn. Either a line each, or a
 * syllable each with a line break in front of the ones that start a line. */
static char *timed_words(const uint8_t *b, uint32_t n)
{
    if (n < 7 || b[4] != 2 || b[5] > 2) return NULL;           /* milliseconds only; words, not chords or events */
    const uint8_t enc = b[0];
    const uint32_t from = skip_str(b, 6, n, enc);
    bool syllables = false;
    size_t cap = 64, o = 0;
    char *out = NULL;
    for (int pass = 0; pass < 2; pass++) {
        for (uint32_t p = from; p < n;) {
            uint32_t e = skip_str(b, p, n, enc);
            if (n - e < 4) break;
            uint32_t ms = be32(b + e);
            size_t tc = (size_t)(e - p) * 2 + 4;
            if (!pass) {
                char t[24];
                text_utf8(t, sizeof t, enc, b + p, e - p);
                if (t[0] == '\n' || t[0] == '\r') syllables = true;
                cap += tc + 24;
            } else {
                char *t = out + o + 20;                        /* leaves room for the time in front of it */
                text_raw(t, tc, enc, b + p, e - p);
                bool nl = t[0] == '\n' || t[0] == '\r';
                while (*t == '\n' || *t == '\r') t++;
                if (!syllables || nl || !o)
                    o += (size_t)snprintf(out + o, 20, "%s[%02u:%02u.%03u]", o ? "\n" : "", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60), (unsigned)(ms % 1000));
                size_t tl = strlen(t);
                for (size_t i = 0; i < tl; i++) out[o + i] = t[i] == '\n' || t[i] == '\r' ? ' ' : t[i];
                o += tl;
                out[o] = 0;
            }
            p = e + 4;
        }
        if (!pass && !(out = calloc(1, cap))) return NULL;
    }
    if (!o) { free(out); return NULL; }
    return out;
}

/* Parses one ID3v2 tag at file offset off. mi: fill text; img: extract the cover instead; ly: the lyrics.
 * wm: the 16 bytes Windows Media Player numbers an album with.
 * Returns the tag's total size, 0 if there is none. */
static uint32_t id3v2(bf_t *f, uint32_t off, media_info_t *mi, uint8_t **img, size_t *img_len, words_t *ly, uint8_t *wm)
{
    uint8_t h[10];
    if (bf_seek(f, off) || bf_read(f, h, 10) != 10 || memcmp(h, "ID3", 3) || h[3] == 0xFF) return 0;
    uint32_t size = syncsafe(h + 6), total = size + 10 + (h[3] == 4 && (h[5] & 0x10) ? 10 : 0);
    int ver = h[3];
    if (ver < 2 || ver > 4) return total;
    src_t s = { .f = f, .base = off + 10, .len = size };
    uint8_t *mem = NULL;
    if ((h[5] & 0x80) && ver < 4) {                            /* whole tag unsynchronised: undo it in memory */
        if (size > COVER_MAX || !(mem = malloc(size ? size : 1)) || bf_read(f, mem, size) != size) { free(mem); return total; }
        s.len = deunsync(mem, size);
        s.mem = mem;
    }
    uint32_t p = 0;
    uint8_t fh[10];
    if ((h[5] & 0x40) && ver >= 3 && src_read(&s, 0, fh, 4)) p = ver == 4 ? syncsafe(fh) : be32(fh) + 4;
    const uint32_t hl = ver == 2 ? 6 : 10;
    char album_artist[MR_STR] = "";
    bool have_front = false;
    while (src_read(&s, p, fh, hl) && fh[0]) {
        uint32_t n = ver == 2 ? be24(fh + 3) : be32(fh + 4);
        if (ver == 4 && !((fh[4] | fh[5] | fh[6] | fh[7]) & 0x80)) {
            /* syncsafe by the spec, but old iTunes wrote plain sizes: believe whichever leads to another frame */
            uint32_t ss = syncsafe(fh + 4);
            if (ss != n) {
                uint8_t t[4];
                bool ok = p + hl + ss == s.len ||
                          (src_read(&s, p + hl + ss, t, 4) && (!t[0] || (t[0] >= 'A' && t[0] <= 'Z' && t[1] >= '0' && t[1] <= 'Z')));
                if (ok) n = ss;
            }
        }
        p += hl;
        if (!n || n > s.len - p) break;
        uint32_t body = p, bn = n;
        p += n;
        bool uns = false;
        if (ver == 4) {
            if (fh[9] & 0x0C) continue;                        /* compressed or encrypted */
            uns = fh[9] & 0x02;
            if (fh[9] & 0x40) { body++; bn--; }                /* group id */
            if (fh[9] & 0x01) { if (bn < 4) continue; body += 4; bn -= 4; }
        } else if (ver == 3) {
            if (fh[9] & 0xC0) continue;
            if (fh[9] & 0x20) { body++; bn--; }
        }
#define IS(a, b) (ver == 2 ? !memcmp(fh, b, 3) : !memcmp(fh, a, 4))
        if (IS("APIC", "PIC")) {
            if (mi) mi->has_cover = true;
            if (!img || have_front || bn > COVER_MAX) continue;
            uint8_t *b = malloc(bn ? bn : 1), *got;
            size_t gl;
            bool front;
            if (b && src_read(&s, body, b, bn) && take_picture(b, uns ? deunsync(b, bn) : bn, ver == 2, &got, &gl, &front)) {
                if (front || !*img) { free(*img); *img = got; *img_len = gl; have_front = front; b = NULL; }
            }
            free(b);
            continue;
        }
        if (ly && (IS("SYLT", "SLT") || IS("USLT", "ULT"))) {
            bool timed = fh[0] == 'S';
            if (bn > LYRICS_MAX || (ly->text && (ly->timed || !timed))) continue;       /* the first, but timed ones win */
            uint8_t *b = malloc(bn ? bn : 1);
            char *t = NULL;
            if (b && src_read(&s, body, b, bn)) {
                if (uns) bn = deunsync(b, bn);
                t = timed ? timed_words(b, bn) : plain_words(b, bn);
            }
            free(b);
            if (t) { free(ly->text); *ly = (words_t){ t, timed }; }
            continue;
        }
        static const char wm_name[] = "WM/WMCollectionID";     /* whose, a 0, and what they like */
        if (wm && ver != 2 && !memcmp(fh, "PRIV", 4) && bn >= sizeof wm_name + 16 && bn < 64) {
            uint8_t b[64];
            if (src_read(&s, body, b, bn) && !memcmp(b, wm_name, sizeof wm_name) && (!uns || deunsync(b, bn) == sizeof wm_name + 16)) memcpy(wm, b + sizeof wm_name, 16);
            continue;
        }
        if (!mi || fh[0] != 'T' || bn < 2) continue;
        uint8_t t[512];
        uint32_t tn = bn < sizeof t ? bn : sizeof t;
        if (!src_read(&s, body, t, tn)) break;
        if (uns) tn = deunsync(t, tn);
        char v[MR_STR];
        text_utf8(v, sizeof v, t[0], t + 1, tn - 1);
        if (!v[0]) continue;
        if (!memcmp(fh, "TXXX", 4)) {                          /* what it is about, a 0, and the text */
            const size_t k = strlen(v) + 2;
            if ((t[0] != 0 && t[0] != 3) || k >= tn) continue;
            if (!strcmp(v, "SOURCE")) text_utf8(mi->source, sizeof mi->source, t[0], t + k, tn - k);
            else if (!strcmp(v, "PLACE")) text_utf8(mi->place, sizeof mi->place, t[0], t + k, tn - k);
            else if (!strcmp(v, "FROM")) {
                char w[16];
                text_utf8(w, sizeof w, t[0], t + k, tn - k);
                for (int i = 1; i < FROM_KINDS; i++) if (!strcmp(w, media_from_word((media_from_t)i))) mi->from = (uint8_t)i;
            }
            else if (!strcmp(v, "STREAM_URL") && !mi->from) mi->from = FROM_RADIO;
            else if (!strcmp(v, "PARTIAL")) mi->partial = t[k] == '1';
        }
        else if (IS("TSSE", "TSS")) mi->ours = !strncmp(v, "Tape Deck", 9);
        else if (IS("TIT2", "TT2")) strcpy(mi->title, v);
        else if (IS("TPE1", "TP1")) strcpy(mi->artist, v);
        else if (IS("TPE2", "TP2")) strcpy(album_artist, v);
        else if (IS("TALB", "TAL")) strcpy(mi->album, v);
        else if (IS("TCON", "TCO")) set_genre(mi, v);
        else if (IS("TDRC", "TYE") || !memcmp(fh, "TYER", 4)) snprintf(mi->date, sizeof mi->date, "%.23s", v);
        else if (IS("TRCK", "TRK")) {
            char *sl = strchr(v, '/');
            mi->track_no = (uint16_t)strtoul(v, NULL, 10);
            if (sl) mi->track_total = (uint16_t)strtoul(sl + 1, NULL, 10);
        }
#undef IS
    }
    if (mi && !mi->artist[0]) strcpy(mi->artist, album_artist);
    free(mem);
    return total;
}

static void id3v1(const uint8_t *t, media_info_t *mi)          /* fills only what ID3v2 didn't */
{
    if (!mi->title[0]) text_utf8(mi->title, sizeof mi->title, 0, t + 3, 30);
    if (!mi->artist[0]) text_utf8(mi->artist, sizeof mi->artist, 0, t + 33, 30);
    if (!mi->album[0]) text_utf8(mi->album, sizeof mi->album, 0, t + 63, 30);
    if (!mi->date[0]) text_utf8(mi->date, sizeof mi->date, 0, t + 93, 4);
    if (!mi->track_no && !t[125]) mi->track_no = t[126];
    if (!mi->genre[0] && t[127] < NGENRES) strcpy(mi->genre, GENRES[t[127]]);
}

/* ---- frames -------------------------------------------------------------------------- */
typedef mp3_hdr_t hdr_t;

bool mp3_header(const uint8_t *p, mp3_hdr_t *h)
{
    static const uint16_t br1[] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 };
    static const uint16_t br2[] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 };
    static const uint32_t rates[] = { 44100, 48000, 32000 };
    if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0) return false;
    int v = p[1] >> 3 & 3, bi = p[2] >> 4, ri = p[2] >> 2 & 3;
    if (v == 1 || (p[1] >> 1 & 3) != 1 || bi == 0 || bi == 15 || ri == 3) return false;     /* Layer III only */
    h->mpeg1 = v == 3;
    h->rate = rates[ri] >> (v == 3 ? 0 : v == 2 ? 1 : 2);
    h->spf = h->mpeg1 ? 1152 : 576;
    h->bitrate = (h->mpeg1 ? br1 : br2)[bi] * 1000u;
    h->size = h->spf / 8 * h->bitrate / h->rate + (p[2] >> 1 & 1);
    h->ch = (p[3] >> 6) == 3 ? 1 : 2;
    return true;
}

/* same version, layer and sample rate: what must match from frame to frame */
static uint32_t sig(const uint8_t *p) { return (uint32_t)(p[1] & 0xFE) << 8 | (p[2] & 0x0C); }

/* n bytes at the read position, or NULL near the end */
static const uint8_t *peek(mp3_t *m, uint32_t n)
{
    if (m->at >= m->end || n > m->end - m->at) return NULL;
    if (m->at < m->win_off || m->at + n > m->win_off + m->win_len) {
        m->win_off = m->at;
        m->win_len = 0;
        if (bf_seek(m->f, m->at)) return NULL;
        m->win_len = (uint32_t)bf_read(m->f, m->win, WIN);
        if (n > m->win_len) return NULL;
    }
    return m->win + (m->at - m->win_off);
}

/* moves to the next frame header: one that is followed by another (or by the end) */
static bool resync(mp3_t *m, hdr_t *h, uint32_t limit)
{
    for (uint32_t tried = 0; tried < limit; tried++, m->at++) {
        const uint8_t *p = peek(m, 4);
        if (!p) return false;
        if (p[0] != 0xFF || !mp3_header(p, h) || (m->hdr_sig && sig(p) != m->hdr_sig)) continue;
        uint32_t s = sig(p), at = m->at;
        if (h->size > m->end - at) continue;
        m->at = at + h->size;
        hdr_t h2;
        const uint8_t *q = peek(m, 4);
        bool ok = !q || (mp3_header(q, &h2) && sig(q) == s);
        m->at = at;
        if (ok) return true;
    }
    return false;
}

int mp3_open(mp3_t *m, bf_t *f, media_info_t *mi)
{
    memset(m, 0, sizeof *m);
    m->f = f;
    const uint64_t fsz = bf_size(f);
    if (fsz < 128 || fsz > INT32_MAX) return -1;           /* no MP3 is that long */
    m->end = (uint32_t)fsz;
    uint32_t off = 0, n;
    while (off < m->end && (n = id3v2(f, off, mi, NULL, NULL, NULL, NULL))) off += n;
    uint8_t v1[128];
    if (!bf_far(f) && bf_seek(f, fsz - 128) == 0 && bf_read(f, v1, 128) == 128 && !memcmp(v1, "TAG", 3)) {
        id3v1(v1, mi);
        m->end -= 128;
    }
    if (!(m->win = malloc(WIN))) return -1;
    m->at = off;
    hdr_t h;
    if (!resync(m, &h, SYNC_MAX)) return -1;
    const uint8_t *p = peek(m, h.size < 200 ? h.size : 200);
    if (!p) return -1;
    m->hdr_sig = sig(p);
    m->rate = h.rate;
    m->spf = h.spf;
    m->bitrate = h.bitrate;
    m->exact = true;
    mi->sample_rate = h.rate;
    mi->channels = h.ch;

    /* the first frame may be a header made by the encoder, holding no audio */
    uint32_t stream_bytes = 0, delay = 0, pad = 0;
    bool lame = false, header = false;
    const uint32_t avail = h.size < 200 ? h.size : 200;
    uint32_t x = 4 + (h.mpeg1 ? (h.ch == 1 ? 17 : 32) : (h.ch == 1 ? 9 : 17));
    if (!(p[1] & 1)) x += 2;                                   /* CRC */
    if (x + 8 <= avail && (!memcmp(p + x, "Xing", 4) || !memcmp(p + x, "Info", 4))) {
        header = true;
        m->vbr = p[x] == 'X';
        uint32_t fl = be32(p + x + 4), q = x + 8;
        if ((fl & 1) && q + 4 <= avail) { m->frames = be32(p + q); q += 4; }
        if ((fl & 2) && q + 4 <= avail) { stream_bytes = be32(p + q); q += 4; }
        if ((fl & 4) && q + 100 <= avail) { memcpy(m->toc, p + q, 100); m->has_toc = true; q += 100; }
        if (fl & 8) q += 4;
        if (q + 24 <= avail && (!memcmp(p + q, "LAME", 4) || !memcmp(p + q, "Lavc", 4) || !memcmp(p + q, "Lavf", 4))) {
            uint32_t g = be24(p + q + 21);
            delay = g >> 12;
            pad = g & 0xFFF;
            lame = true;
        }
    } else if (36 + 18 <= avail && !memcmp(p + 36, "VBRI", 4)) {
        header = true;
        m->vbr = true;
        stream_bytes = be32(p + 36 + 10);
        m->frames = be32(p + 36 + 14);
    }
    if (header) m->at += h.size;
    m->audio_off = m->at;
    uint32_t bytes = m->end - m->audio_off;
    if (stream_bytes > h.size && stream_bytes - h.size < bytes) bytes = stream_bytes - h.size;
    if (m->frames) m->avg_q8 = (uint32_t)(((uint64_t)bytes << 8) / m->frames);
    else {
        m->avg_q8 = (uint32_t)(((uint64_t)m->spf / 8 * h.bitrate << 8) / h.rate);
        m->frames = 0;
    }
    if (!m->avg_q8) return -1;
    uint64_t est = m->frames ? m->frames : ((uint64_t)bytes << 8) / m->avg_q8;
    uint64_t samples = est * m->spf;
    mi->frame_count = (uint32_t)est;
    if (lame && m->frames && samples > delay + pad) {          /* gapless: exact start and length known */
        mi->pre_skip = (uint16_t)(delay + 529);                /* 529: every MP3 decoder's own delay */
        samples -= delay + pad;
        mi->total_samples = samples;
    }
    mi->duration_ms = (uint32_t)(samples * 1000 / m->rate);
    mi->vbr = m->vbr;
    mi->kbps = (uint16_t)(m->frames ? ((uint64_t)m->avg_q8 * m->rate / m->spf * 8 / 256 + 500) / 1000 : m->bitrate / 1000);       /* a header may be a frame of another rate */
    return 0;
}

int mp3_read(mp3_t *m, uint8_t *buf, size_t cap, size_t *len, uint32_t *samples)
{
    hdr_t h;
    const uint8_t *p = peek(m, 4);
    if (!p) return 0;
    if (!mp3_header(p, &h) || sig(p) != m->hdr_sig) {
        if (!resync(m, &h, UINT32_MAX)) return 0;              /* damaged stretch, or trailing tags */
    }
    if (h.size > m->end - m->at) return 0;                     /* cut-off last frame */
    if (h.size <= cap) {
        if (!(p = peek(m, h.size))) return -1;
        memcpy(buf, p, h.size);
    }
    *len = h.size;
    *samples = m->spf;
    m->at += h.size;
    m->pos += m->spf;
    return 1;
}

int mp3_seek(mp3_t *m, uint64_t sample)
{
    uint64_t fr = sample / m->spf;
    if (m->frames && fr >= m->frames) fr = m->frames - 1;
    fr = fr > RUNUP ? fr - RUNUP : 0;
    uint32_t bytes = m->end - m->audio_off, off;
    if (m->vbr && m->has_toc && m->frames) {                   /* table: byte position at each 1 % of the time */
        double pc = 100.0 * (double)fr / m->frames;
        int i = pc < 99 ? (int)pc : 99;
        double a = m->toc[i], b = i < 99 ? m->toc[i + 1] : 256;
        off = (uint32_t)((a + (b - a) * (pc - i)) / 256 * bytes);
    } else {
        off = (uint32_t)(((uint64_t)fr * m->avg_q8) >> 8);
    }
    m->exact = fr == 0 || !m->vbr;
    if (fr == 0) off = 0;
    else if (!m->vbr) off = off > 8 ? off - 8 : 0;             /* padding drifts by a byte or so: next header is ours */
    if (off >= bytes) off = bytes ? bytes - 1 : 0;
    m->at = m->audio_off + off;
    hdr_t h;
    if (!resync(m, &h, 65536)) return -1;
    m->pos = fr * m->spf;
    return 0;
}

void mp3_go_on(mp3_t *m, uint32_t at, uint64_t pos)
{
    m->at = at < m->audio_off ? m->audio_off : at < m->end ? at : m->end;
    m->pos = pos;
    m->exact = !m->vbr;
}

void mp3_close(mp3_t *m)
{
    free(m->win);
    m->win = NULL;
}

int mp3_cover(bf_t *f, uint8_t **img, size_t *len)
{
    uint32_t off = 0, n;
    while (!*img && (n = id3v2(f, off, NULL, img, len, NULL, NULL))) off += n;
    return *img ? 0 : -1;
}

char *mp3_lyrics(bf_t *f)
{
    words_t w = { 0 };
    uint32_t off = 0, n;
    while (!w.timed && (n = id3v2(f, off, NULL, NULL, NULL, &w, NULL))) off += n;
    return w.text;
}

bool mp3_wm_album(bf_t *f, uint8_t id[16])
{
    static const uint8_t none[16];
    memset(id, 0, 16);
    for (uint32_t off = 0, n; !memcmp(id, none, 16) && (n = id3v2(f, off, NULL, NULL, NULL, NULL, id));) off += n;
    return memcmp(id, none, 16) != 0;
}
void id3_names(bf_t *f, uint32_t at, media_info_t *mi) { id3v2(f, at, mi, NULL, NULL, NULL, NULL); }
int id3_cover(bf_t *f, uint32_t at, uint8_t **img, size_t *len) { id3v2(f, at, NULL, img, len, NULL, NULL); return *img ? 0 : -1; }
char *id3_lyrics(bf_t *f, uint32_t at) { words_t w = { 0 }; id3v2(f, at, NULL, NULL, NULL, &w, NULL); return w.text; }
