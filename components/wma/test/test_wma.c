/*
 * The WMA decoder against sound that is known: a small encoder makes blocks as the format has them (frames that go on in the next
 * block, blocks of several lengths, both ways to say the exponents, middle and side), and what comes out has to be what went in.
 * Then damaged ones. It has the decoder in it for its tables, so it is under the same license: LGPL 2.1 or later, COPYING.LGPLv2.1.
 */
#include "../src/wma_dec.c"
#include <stdio.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

/* ---- bits ---- */
typedef struct { uint8_t b[1 << 16]; uint32_t n; } put_t;
static void put(put_t *p, uint32_t v, int n)
{
    while (n--) { if (!(p->n & 7)) p->b[p->n >> 3] = 0; p->b[p->n >> 3] |= (uint8_t)((v >> n & 1) << (7 - (p->n & 7))); p->n++; }
    CHECK(p->n < sizeof p->b * 8 - 64);
}

/* ---- the encoder ---- */
#define FRAMES 40
static struct { int version, channels, rate, bytes, align, flags; bool ms; } P;
static double tone(int ch, double t) { return ch ? 5000 * sin(2 * PI * 1234.5 * t) : 6000 * sin(2 * PI * 440 * t) + 2000 * sin(2 * PI * 3333 * t + 1); }
static int s_len[FRAMES * 32], s_blocks;                     /* lengths of all blocks, as powers of 2 */
static double s_sign;                                        /* the decoder's transform turns the sound over, or not */

static void coef_put(put_t *p, const wma_t *s, int which, int gain, const int *q, int num)
{
    const double bps = P.bytes * 8.0 / (P.channels * P.rate) * (P.channels == 2 ? 1.6 : 1);
    const CoefVLCTable *t = &coef_vlcs[(s->rate < 32000 || bps >= 1.16 ? 4 : bps < 0.72 ? 0 : 2) + which];
    int run = 0, at = 0;
    for (int i = 0; i < num; i++) {
        if (!q[i]) { run++; continue; }
        const int l = abs(q[i]);
        int code = 0;
        for (int c = 2; c < t->n && !code; c++) if (s->run_table[which][c] == run && s->level_table[which][c] == l) code = c;
        put(p, t->huffcodes[code], t->huffbits[code]);
        if (!code) { CHECK(l < 1 << gain_bits(gain)); put(p, (uint32_t)l, gain_bits(gain)); put(p, (uint32_t)run, s->frame_len_bits); }
        put(p, q[i] > 0, 1);
        run = 0;
        at = i + 1;
    }
    if (at < num) put(p, t->huffcodes[1], t->huffbits[1]);
}

/* What block b of all of them holds of the tones, middle: at sample `mid` of the sound */
static void forward(const wma_t *s, int b, double mid, int ch, double *x)
{
    const int n = 1 << s_len[b], before = b ? s_len[b - 1] : s_len[b], after = s_len[b + 1];
    static double w[2 * BLOCK_MAX_SIZE];
    for (int i = 0; i < 2 * n; i++) {
        const bool left = i < n;
        const int m = 1 << (left ? before : after), slope = m < n ? m : n, k = (left ? i : 2 * n - 1 - i) - (n - slope) / 2;
        const double v = k < 0 ? 0 : k >= slope ? 1 : sin((k + 0.5) * PI / (2 * slope)), t = (mid - n + i) / s->rate;
        const double l = tone(0, t), r = tone(1, t);
        w[i] = v * (P.channels == 1 ? l : P.ms ? (ch ? (l - r) / 2 : (l + r) / 2) : ch ? r : l);
    }
    for (int k = 0; k < n; k++) {
        double a = 0;
        const double c = cos(PI * (2 * k + 1) / (2 * n)), step = 2 * c;                  /* cos((2i + 1 + n)(2k + 1) pi / 4n), each from the two before it */
        double y1 = cos(PI * (2 * k + 1) * (n - 1) / (4.0 * n)), y = cos(PI * (2 * k + 1) * (n + 1) / (4.0 * n));
        for (int i = 0; i < 2 * n; i++) { a += w[i] * y; const double z = step * y - y1; y1 = y; y = z; }
        x[k] = s_sign * a * 2 / n;
    }
}

/* One frame. first: of those that begin in this block of bytes */
static void frame_put(put_t *p, wma_t *s, int *b, double *at, bool first)
{
    static double x[2][BLOCK_MAX_SIZE];
    static int q[BLOCK_MAX_SIZE];
    for (int pos = 0; pos < s->frame_len;) {
        const int n = 1 << s_len[*b], size = s->frame_len_bits - s_len[*b], num = s->coefs_end[size] - s->coefs_start;
        if (s->use_variable_block_len) {
            const int w = log2i((uint32_t)(s->nb_block_sizes - 1)) + 1;
            if (first) { put(p, (uint32_t)(s->frame_len_bits - (*b ? s_len[*b - 1] : s_len[*b])), w); put(p, (uint32_t)size, w); }
            put(p, (uint32_t)(s->frame_len_bits - s_len[*b + 1]), w);
            first = false;
        }
        if (P.channels == 2) put(p, P.ms, 1);
        double most = 0;
        for (int ch = 0; ch < P.channels; ch++) {
            forward(s, *b, *at + s->frame_len / 2.0 + n / 2.0, ch, x[ch]);
            for (int k = 0; k < n; k++) if (fabs(x[ch][k]) > most) most = fabs(x[ch][k]);
        }
        const bool quiet = most < 1e-9;
        for (int ch = 0; ch < P.channels; ch++) put(p, !quiet, 1);
        if (!quiet) {
            static put_t ex[2];
            s->block_len_bits = s_len[*b];                           /* what the decoder will make of the exponents */
            s->block_len = n;
            for (int ch = 0; ch < P.channels; ch++) {
                put_t *const e = &ex[ch];
                e->n = 0;
                if (!s->use_exp_vlc) for (int i = 0; i < NB_LSP_COEFS; i++) put(e, (uint32_t)(i + ch) % 8, i == 0 || i >= 8 ? 3 : 4);
                else {
                    const int bands = s->exponent_sizes[P.version == 1 ? 0 : size];
                    if (P.version == 1) put(e, 26, 5);
                    int last = 36;
                    for (int i = P.version == 1; i < bands; i++) {
                        const int v = 36 + (i * 7 + ch) % 5 - 2, c = v - last + 60;
                        put(e, exp_code[c], exp_bits[c]);
                        last = v;
                    }
                }
                bits_of(&s->gb, e->b, e->n);
                if (s->use_exp_vlc) CHECK(decode_exp_vlc(s, ch)); else decode_exp_lsp(s, ch);
                e->n = s->gb.at;                                     /* version 1 stops at the end of a short block */
                for (int k = 0; k < num; k++) most = fmax(most, fabs(x[ch][k + s->coefs_start]) * s->max_exponent[ch] / s->exponents[ch][k + (P.version == 1 ? 0 : s->coefs_start)]);
            }
            double norm = 1.0 / (n / 2);
            if (P.version == 1) norm *= sqrt(n / 2);
            int gain = (int)ceil(20 * log10(most / 200 / norm));     /* so that the largest is below 200 (the exponents make it up to 1.8 times that) */
            if (gain < 1) gain = 1;
            int g = gain - 1;
            for (; g >= 127; g -= 127) put(p, 127, 7);
            put(p, (uint32_t)g, 7);
            if (s->use_noise_coding) for (int ch = 0; ch < P.channels; ch++) for (int i = 0; i < s->exponent_high_sizes[size]; i++) put(p, 0, 1);
            if (n != s->frame_len) put(p, 1, 1);
            for (int ch = 0; ch < P.channels; ch++) for (uint32_t i = 0; i < ex[ch].n; i++) put(p, ex[ch].b[i >> 3] >> (7 - (i & 7)) & 1, 1);
            for (int ch = 0; ch < P.channels; ch++) {
                const double mult = pow(10, gain * 0.05) / s->max_exponent[ch] * norm;
                for (int k = 0; k < num; k++) {
                    const double v = x[ch][k + s->coefs_start] / (s->exponents[ch][k + (P.version == 1 ? 0 : s->coefs_start)] * mult);
                    q[k] = (int)lrint(v);
                }
                coef_put(p, s, ch == 1 && P.ms, gain, q, num);
                if (P.version == 1 && P.channels == 2) while (p->n & 7) put(p, 0, 1);
            }
        }
        pos += n;
        *at += n;
        ++*b;
    }
}

/* All of it, as blocks of P.align bytes. How many */
static int encode(uint8_t *fmt, uint8_t **out)
{
    memset(fmt, 0, 28);
    const uint32_t v[] = { (uint32_t)P.version + 0x15F, (uint32_t)P.channels };
    fmt[0] = (uint8_t)v[0]; fmt[1] = (uint8_t)(v[0] >> 8); fmt[2] = (uint8_t)v[1];
    for (int i = 0; i < 4; i++) { fmt[4 + i] = (uint8_t)(P.rate >> 8 * i); fmt[8 + i] = (uint8_t)(P.bytes >> 8 * i); }
    fmt[12] = (uint8_t)P.align; fmt[13] = (uint8_t)(P.align >> 8); fmt[14] = 16; fmt[16] = 10;
    fmt[P.version == 1 ? 20 : 22] = (uint8_t)P.flags;
    wma_t *s = wma_open(fmt, 28);
    CHECK(s);
    s_blocks = 0;
    for (int f = 0; f <= FRAMES; f++) {                      /* long ones, and now and then shorter ones */
        int left = s->frame_len, i = 0;
        while (left) {
            int bits = s->frame_len_bits;
            if (s->use_variable_block_len && f % 5 == 3) bits -= (int[]){ 1, 2, 3, 3 }[i++ % 4] % s->nb_block_sizes;
            if (s->use_variable_block_len && f % 5 == 4) bits -= (s->nb_block_sizes - 1);
            while (1 << bits > left) bits--;
            s_len[s_blocks++] = bits;
            left -= 1 << bits;
        }
    }
    uint8_t *to = *out = calloc(FRAMES * 4 + 4, (size_t)P.align);
    static put_t f, one;
    int b = 0, n = 0, made = 0, offset = s->byte_offset_bits + 3;
    double at = 0;
    if (!(P.flags & 2)) {
        for (; made < FRAMES; made++) {
            f.n = 0;
            frame_put(&f, s, &b, &at, !made);
            CHECK(f.n <= (uint32_t)P.align * 8);
            memcpy(to + n++ * P.align, f.b, (f.n + 7) / 8);
        }
        wma_close(s);
        return n;
    }
    f.n = 0;
    uint32_t rest = 0;                                       /* bits of f that are still to go */
    while (made < FRAMES || rest) {
        one.n = 0;
        const uint32_t room = (uint32_t)P.align * 8;
        if (rest > room - 8 - (uint32_t)offset) {
            put(&one, 0, 8);
            for (; one.n < room; rest--) { const uint32_t i = f.n - rest; put(&one, f.b[i >> 3] >> (7 - (i & 7)) & 1, 1); }
        } else {
            put(&one, 0, 8);
            CHECK(rest < 1u << offset);
            put(&one, rest, offset);
            for (; rest; rest--) { const uint32_t i = f.n - rest; put(&one, f.b[i >> 3] >> (7 - (i & 7)) & 1, 1); }
            int whole = 1;
            for (bool first = true; one.n < room; first = false) {
                CHECK(whole < 16);
                f.n = 0;
                if (made < FRAMES) { frame_put(&f, s, &b, &at, first); made++; } else break;
                if (f.n < room - one.n) { for (uint32_t i = 0; i < f.n; i++) put(&one, f.b[i >> 3] >> (7 - (i & 7)) & 1, 1); whole++; continue; }
                rest = f.n;
                while (one.n < room) { const uint32_t i = f.n - rest--; put(&one, f.b[i >> 3] >> (7 - (i & 7)) & 1, 1); }
            }
            one.b[0] |= (uint8_t)whole;
        }
        memcpy(to + n++ * P.align, one.b, (one.n + 7) / 8);
    }
    wma_close(s);
    return n;
}

/* ---- */
static int16_t s_pcm[(FRAMES + 64) * BLOCK_MAX_SIZE * 2];
static size_t s_n;
static void take(void *ctx, int16_t *p, size_t frames, uint8_t ch) { (void)ctx; CHECK((s_n + frames) * ch <= sizeof s_pcm / 2); memcpy(s_pcm + s_n * ch, p, frames * ch * 2); s_n += frames; }

/* how much louder the sound is than what is wrong in it */
static double clean(size_t from, size_t to, size_t shift)
{
    double sound = 0, wrong = 0;
    for (size_t i = from; i < to; i++) for (int ch = 0; ch < P.channels; ch++) {
        const double t = tone(ch, (double)(i + shift) / P.rate), d = s_pcm[i * (size_t)P.channels + (size_t)ch] - t;
        sound += t * t; wrong += d * d;
    }
    return 10 * log10(sound / (wrong + 1e-9));
}

static void transform(void)
{
    static float in[BLOCK_MAX_SIZE], out[2 * BLOCK_MAX_SIZE], wave[WAVE + WAVE / 4];
    for (int i = 0; i < WAVE + WAVE / 4; i++) wave[i] = (float)sin(2 * PI * i / WAVE);
    for (int bits = BLOCK_MIN_BITS; bits <= BLOCK_MAX_BITS; bits++) {
        const int n = 1 << bits;
        mdct_t m = { 0 };
        CHECK(mdct_make(&m, bits, 1));
        for (int i = 0; i < n; i++) in[i] = (float)((i * 7919 + 13) % 2001 - 1000) / 100;
        mdct_back(&m, wave, out, in);
        double wrong[2] = { 0 };
        for (int i = 0; i < 2 * n; i += 7) {
            double a = 0;
            for (int k = 0; k < n; k++) a += in[k] * cos(PI * (2 * i + 1 + n) * (2 * k + 1) / (4.0 * n));
            for (int j = 0; j < 2; j++) wrong[j] = fmax(wrong[j], fabs(out[i] - (j ? -a : a)));
        }
        const double sign = wrong[0] < wrong[1] ? 1 : -1;
        CHECK(fmin(wrong[0], wrong[1]) < 0.02 && (!s_sign || s_sign == sign));
        s_sign = sign;
        mdct_free(&m);
    }
    printf("the inverse MDCT is the one of the books, %s, in 5 lengths\n", s_sign < 0 ? "turned over" : "upright");
}

int main(void)
{
    transform();
    static const struct { int version, channels, rate, bytes, align, flags; bool ms; double db; } K[] = {
        { 2, 2, 44100, 24000, 3000, 0x0f, false, 36 },       /* 192 kbit/s, as most are: frames go on, blocks of several lengths */
        { 2, 2, 44100, 16000, 900, 0x0f, true, 36 },        /* 128, middle and side */
        { 2, 2, 44100, 8000, 400, 0x0f, true, 25 },          /* 64, noise where nothing is coded; frames longer than a block */
        { 2, 1, 22050, 6000, 1200, 0x07, false, 30 },
        { 2, 2, 48000, 24000, 4000, 0x01, false, 36 },       /* a block for each frame */
        { 2, 2, 44100, 24000, 500, 0x02, false, 20 },       /* the other way to say the exponents */
        { 1, 2, 44100, 24000, 4000, 0x05, false, 36 },       /* version 1 */
        { 1, 1, 44100, 12000, 2500, 0x01, false, 36 },
        { 2, 1, 8000, 2000, 100, 0x03, false, 25 },
    };
    for (size_t t = 0; t < sizeof K / sizeof *K; t++) {
        P.version = K[t].version; P.channels = K[t].channels; P.rate = K[t].rate; P.bytes = K[t].bytes; P.align = K[t].align; P.flags = K[t].flags; P.ms = K[t].ms;
        uint8_t fmt[28], *b;
        const int n = encode(fmt, &b);
        const size_t len = (size_t)wma_frame_len(fmt), a = (size_t)P.align;
        wma_t *w = wma_open(fmt, sizeof fmt);
        CHECK(w);
        s_n = 0;
        size_t said = 0;
        for (int i = 0; i < n; i++) { said += (size_t)wma_block_frames(fmt, b + (size_t)i * a, a, !i) * len; 
            int rc; size_t had = s_n;                         /* one frame at a time */
            for (rc = wma_begin(w, b + (size_t)i * a, a, take, NULL); rc > 0; had = s_n, rc = wma_next(w, take, NULL)) CHECK(s_n == had + len && wma_more(w));
            CHECK(rc == 0 && s_n <= had + len && !wma_more(w) && s_n == said);
        }
        CHECK(s_n == FRAMES * len);
        const double db = clean(len, (FRAMES - 1) * len, 0);
        printf("version %d, %d x %d Hz, %d kbit/s, flags %x: %d blocks, %.0f dB\n", P.version, P.channels, P.rate, P.bytes / 125, P.flags, n, db);
        CHECK(db > K[t].db);
        /* a jump into the middle: the first frame there has only half of its sound */
        size_t before = 0;
        const int to = n / 2;
        for (int i = 0; i < to; i++) before += (size_t)wma_block_frames(fmt, b + (size_t)i * a, a, !i) * len;
        if (P.flags & 2) before += b[(size_t)to * a] & 15 ? len : 0;     /* that whose end is there is left out */
        wma_reset(w);
        s_n = 0;
        int at = to;
        while (P.flags & 2 && !(b[(size_t)at * a] & 15)) { CHECK(!wma_block_frames(fmt, b + (size_t)at * a, a, true)); at++; before += b[(size_t)at * a] & 15 ? len : 0; }
        for (int i = at; i < n; i++) wma_run(w, b + (size_t)i * a, a, take, NULL);
        CHECK(s_n > 3 * len);
        if ((P.flags & 6) != 4) CHECK(clean(len, s_n - len, before) > K[t].db);      /* else the lengths of its blocks can't be known there */
        /* damage: it goes on, says the time that it takes, and reads nothing that isn't there */
        uint8_t *one = malloc(a);
        srand(5);
        for (int k = 0; k < 40; k++) {
            wma_reset(w);
            for (int i = 0; i < n; i++) {
                memcpy(one, b + (size_t)i * a, a);
                for (int j = rand() % 6; j; j--) one[(size_t)rand() % a] = (uint8_t)rand();
                s_n = 0;
                wma_run(w, one, a, take, NULL);
                CHECK(s_n <= 16 * len);
            }
        }
        CHECK(wma_run(w, one, a - 1, take, NULL) == -1);
        free(one);
        for (int k = 0; k < 3000; k++) {                     /* and what is said of it */
            uint8_t odd[28];
            memcpy(odd, fmt, sizeof odd);
            for (int j = 1 + rand() % 3; j; j--) odd[rand() % 28] = (uint8_t)rand();
            if (k % 60) { CHECK(wma_known(odd, 17) == false); continue; }
            wma_t *o = wma_open(odd, sizeof odd);
            CHECK(!!o == wma_known(odd, sizeof odd));
            if (o && o->align <= P.align) for (int i = 0; i < 4 && i < n; i++) { s_n = 0; wma_run(o, b + (size_t)i * a, a, take, NULL); }
            wma_close(o);
        }
        wma_close(w);
        free(b);
    }
    puts("ok");
    return 0;
}
