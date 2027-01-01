/* Writes WMA files, for test_media.c and test_player.c, which have CHECK */
#pragma once
/* What a decoder would get, from every way to wrap it. Its blocks here only say how many frames are in them, and which one they are */
static uint8_t s_asf[1 << 20];
static size_t s_at;
static int asf_per = 3;                                      /* way 4: frames in each block, 14 at most */
static void raw(const void *b, size_t n) { CHECK(s_at + n <= sizeof s_asf); memcpy(s_asf + s_at, b, n); s_at += n; }
static void num(uint64_t v, int n) { while (n--) { const uint8_t b = (uint8_t)v; raw(&b, 1); v >>= 8; } }
static void wide(const char *t) { do num((uint8_t)*t, 2); while (*t++); }
static size_t object_begin(const char *guid) { uint8_t g[16]; for (int i = 0; i < 16; i++) { unsigned v; sscanf(guid + 2 * i, "%2x", &v); g[i] = (uint8_t)v; } const size_t at = s_at; raw(g, 16); num(0, 8); return at; }
static void object_end(size_t at) { const size_t to = s_at; s_at = at + 16; num(to - at, 8); s_at = to; }
static void attr(const char *name, int kind, const void *v, size_t n) { num(2 * strlen(name) + 2, 2); wide(name); num((uint64_t)kind, 2); num(n, 2); raw(v, n); }

enum { ASF_N = 300, ASF_ALIGN = 120, ASF_PACKET = 700, ASF_ROLL = 1500 };
/* way 0: a block in each part, 1: long ones over several packets, 2: small ones in a row, 3: spread, 4: as 0, with frames that go on in the next block */
static uint32_t asf_time(int way, int i)                     /* ms of block i. In way 4 as real files have it: its bytes' share, 0.55 or 1 frame before what is decoded by then */
{
    const double at = i * (way == 4 ? (double)asf_per : 1.0) * 2048 - (way == 4 && i ? 2048 * (i % 2 ? 0.55 : 1.0) : 0);
    return (uint32_t)(at * 1000 / 44100 + 0.5);
}
static void asf_make(const char *path, int way, bool locked, const uint8_t *cover, size_t cover_len)
{
    static uint8_t block[ASF_N][ASF_ALIGN], pkt[ASF_PACKET];
    for (int i = 0; i < ASF_N; i++) { for (int k = 0; k < ASF_ALIGN; k++) block[i][k] = (uint8_t)(i * 31 + k * 7); block[i][0] = way == 4 ? (uint8_t)(asf_per + !i) : 0; block[i][1] = (uint8_t)i; block[i][2] = (uint8_t)(i >> 8); }
    s_at = 0;
    const size_t head = object_begin("3026B2758E66CF11A6D900AA0062CE6C");
    num(5, 4); num(0x0201, 2);
    size_t o = object_begin("A1DCAB8C47A9CF118EE400C00C205365");
    num(0, 8); num(0, 8); num(0, 8); num(0, 8); num(0, 8);
    num(((uint64_t)asf_time(way, ASF_N) + ASF_ROLL) * 10000, 8); num(0, 8); num(ASF_ROLL, 8); num(2, 4); num(ASF_PACKET, 4); num(ASF_PACKET, 4); num(128000, 4);
    object_end(o);
    o = object_begin("9107DCB7B7A9CF118EE600C00C205365");
    raw("\x40\x9E\x69\xF8\x4D\x5B\xCF\x11\xA8\xFD\x00\x80\x5F\x5C\x44\x2B", 16);
    if (way == 3) raw("\x50\xCD\xC3\xBF\x8F\x61\xCF\x11\x8B\xB2\x00\xAA\x00\xB4\xE2\x20", 16); else num(0, 16);
    num(0, 8); num(28, 4); num(8, 4); num(2, 2); num(0, 4);
    num(0x161, 2); num(2, 2); num(44100, 4); num(16000, 4); num(ASF_ALIGN, 2); num(16, 2); num(10, 2); num(0, 4); num(way == 4 ? 15 : 1, 2); num(0, 4);
    num(way == 3 ? 4 : 1, 1); num(ASF_ALIGN, 2); num(way == 3 ? 20 : ASF_ALIGN, 2); num(0, 3);
    object_end(o);
    if (locked) { o = object_begin("FBB3112223BDD211B4B700A0C955FC6E"); num(0, 40); object_end(o); }
    o = object_begin("3326B2758E66CF11A6D900AA0062CE6C");
    num(14, 2); num(12, 2); num(0, 2); num(0, 2); num(0, 2);
    raw("W\0i\0n\0d\0\x7A\x26!\0\0", 14); wide("Queen"); object_end(o);
    o = object_begin("40A4D0D207E3D21197F000A0C95EA850");
    num(6, 2);
    static const uint8_t album[] = { 'O', 0, 'n', 0, 'e', 0, 0, 0 }, genre[] = { '(', 0, '1', 0, '7', 0, ')', 0, 0, 0 }, year[] = { '1', 0, '9', 0, '9', 0, '9', 0, 0, 0 }, words[] = { 'l', 0, 'a', 0, 0xE9, 0, 0, 0 };
    attr("WM/AlbumTitle", 0, album, sizeof album); attr("WM/Track", 3, "\6\0\0", 4); attr("WM/TrackNumber", 3, "\7\0\0", 4); attr("WM/Genre", 0, genre, sizeof genre); attr("WM/Year", 0, year, sizeof year);
    attr("WM/Lyrics", 0, words, sizeof words);
    object_end(o);
    o = object_begin("B503BF5F2EA9CF118EE300C00C205365");                /* the picture is too long for the other list */
    num(0, 16); num(6, 2); num(0, 4);
    const size_t l = object_begin("941C23449894D149A1411D134E457054");
    num(1, 2); num(0, 2); num(1, 2); num(22, 2); num(1, 2); num(1 + 4 + 22 + 2 + cover_len, 4); wide("WM/Picture");
    num(3, 1); num(cover_len, 4); wide("image/jpeg"); wide(""); raw(cover, cover_len);
    object_end(l); object_end(o);
    object_end(head);
    const size_t data = object_begin("3626B2758E66CF11A6D900AA0062CE6C");
    num(0, 16);
    const size_t count_at = s_at;
    num(0, 8); num(0x0101, 2);
    /* the packets: 3 blocks belong together in way 1, 4 in way 3 */
    const int per = way == 1 ? 8 : way == 3 ? 4 : 1;
    int next = 0, no = 0, packets = 0;
    uint32_t off = 0;
    while (next < ASF_N) {
        memset(pkt, 0, sizeof pkt);
        size_t p = 0;
        pkt[p++] = 0x82; p += 2;
        pkt[p++] = 0x11;                                     /* padding in 16 bits, several parts */
        pkt[p++] = 0x5D;                                     /* object number 8 bits, offset 32, rest 8 */
        const size_t pad = p; p += 2;
        p += 6;
        const size_t parts = p++;
        int n = 0;
        while (next < ASF_N && n < 60) {
            if (way == 2) {                                  /* a length for each: 1 byte, so blocks of 120 fit */
                if (p + 13 + 121 > ASF_PACKET) break;
                pkt[p++] = 2; pkt[p++] = (uint8_t)no; const uint32_t t = asf_time(way, next) + ASF_ROLL; for (int i = 0; i < 4; i++) pkt[p++] = (uint8_t)(t >> 8 * i);
                pkt[p++] = 1; pkt[p++] = 46;
                const size_t len = p; p += 2;
                const size_t from = p;
                while (next < ASF_N && p + 121 <= ASF_PACKET) { pkt[p++] = ASF_ALIGN; memcpy(pkt + p, block[next++], ASF_ALIGN); p += ASF_ALIGN; no++; }
                pkt[len] = (uint8_t)(p - from); pkt[len + 1] = (uint8_t)((p - from) >> 8);
                n++;
                continue;
            }
            static uint8_t obj[8 * ASF_ALIGN];
            const int have = next + per <= ASF_N ? per : ASF_N - next;
            const uint32_t size = (uint32_t)have * ASF_ALIGN;
            for (int i = 0; i < have; i++) memcpy(obj + i * ASF_ALIGN, block[next + i], ASF_ALIGN);
            if (way == 3 && have == 4) for (int i = 0; i < 24; i++) memcpy(obj + (i / 4 + i % 4 * 6) * 20, block[next + i / 6] + i % 6 * 20, 20);
            if (p + 17 + 40 > ASF_PACKET) break;
            uint32_t len = size - off;
            if (p + 17 + len > ASF_PACKET) len = (uint32_t)(ASF_PACKET - p - 17);
            if (way != 1 && len < size) break;
            if (n == 1 && packets % 7 == 3) { pkt[p++] = 5; pkt[p++] = 9; p += 4; pkt[p++] = 0; pkt[p++] = 11; pkt[p++] = 0; p += 11; n++; continue; }      /* another stream's */
            pkt[p++] = 0x82;
            pkt[p++] = (uint8_t)no;
            for (int i = 0; i < 4; i++) pkt[p++] = (uint8_t)(off >> 8 * i);
            pkt[p++] = 8;
            for (int i = 0; i < 4; i++) pkt[p++] = (uint8_t)(size >> 8 * i);
            const uint32_t t = asf_time(way, next) + ASF_ROLL;
            for (int i = 0; i < 4; i++) pkt[p++] = (uint8_t)(t >> 8 * i);
            pkt[p++] = (uint8_t)len; pkt[p++] = (uint8_t)(len >> 8);
            memcpy(pkt + p, obj + off, len); p += len; n++;
            off += len;
            if (off == size) { off = 0; no++; next += have; }
        }
        pkt[parts] = (uint8_t)(n | 0x80);
        pkt[pad] = (uint8_t)(ASF_PACKET - p); pkt[pad + 1] = (uint8_t)((ASF_PACKET - p) >> 8);
        raw(pkt, ASF_PACKET);
        packets++;
    }
    object_end(data);
    const size_t end = s_at; s_at = count_at; num((uint64_t)packets, 8); s_at = end;
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(s_asf, 1, s_at, f) == s_at && !fclose(f));
}
