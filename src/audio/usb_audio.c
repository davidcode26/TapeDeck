#include "audio/usb_audio.h"
#include <string.h>

enum { D_IFACE = 0x04, D_EP = 0x05, D_CS_IFACE = 0x24, D_CS_EP = 0x25 };
enum { AC_IN_TERM = 0x02, AC_OUT_TERM = 0x03, AC_MIXER = 0x04, AC_SELECT = 0x05, AC_FEATURE = 0x06, AC2_CLOCK = 0x0A, AC2_SELECTOR = 0x0B, AC2_MULTIPLIER = 0x0C };

static uint32_t le(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }

/* the next descriptor, NULL at the end or where the lengths stop making sense */
static const uint8_t *next(const uint8_t *cfg, size_t len, size_t *off)
{
    if (*off + 2 > len) return NULL;
    const uint8_t *d = cfg + *off;
    if (d[0] < 2 || d[0] > len - *off) return NULL;
    *off += d[0];
    return d;
}

/* a class 2.0 control entity by id: terminals and clocks share one number space */
static const uint8_t *entity(const uint8_t *cfg, size_t len, uint8_t ac, uint8_t id)
{
    bool in = false;
    size_t off = 0;
    for (const uint8_t *d; (d = next(cfg, len, &off));) {
        if (d[1] == D_IFACE && d[0] >= 9) in = d[2] == ac && d[5] == 1 && d[6] == 1;
        else if (in && d[1] == D_CS_IFACE && d[0] >= 5 && d[2] != 1 && d[3] == id) return d;
    }
    return NULL;
}

uint8_t ua_selector_pin(const uint8_t *cfg, size_t len, uint8_t ac, uint8_t sel, uint8_t pin)
{
    const uint8_t *d = entity(cfg, len, ac, sel);
    if (!d || d[2] != AC2_SELECTOR || !pin || pin > d[4] || d[0] < 5 + pin) return 0;
    return d[4 + pin];
}

/* from the stream's terminal to the clock that sets its rate */
static void find_clock(const uint8_t *cfg, size_t len, ua_alt_t *a, uint8_t terminal)
{
    const uint8_t *d = entity(cfg, len, a->ac_iface, terminal);
    if (!d) return;
    uint8_t id = 0;
    if (d[2] == AC_OUT_TERM && d[0] >= 9) id = d[8];
    else if (d[2] == AC_IN_TERM && d[0] >= 8) id = d[7];
    for (int hop = 0; hop < 4 && id; hop++) {
        if (!(d = entity(cfg, len, a->ac_iface, id))) return;
        if (d[2] == AC2_CLOCK) { a->clock = id; return; }
        if (d[2] == AC2_SELECTOR) { a->selector = id; id = ua_selector_pin(cfg, len, a->ac_iface, id, 1); }
        else if (d[2] == AC2_MULTIPLIER) id = d[4];
        else return;
    }
}

/* the speakers a class 1.0 stream is for: its terminal knows */
static uint32_t terminal_mask(const uint8_t *cfg, size_t len, const ua_alt_t *a)
{
    const uint8_t *d = entity(cfg, len, a->ac_iface, a->terminal);
    return d && d[2] == AC_IN_TERM && d[0] >= 10 && d[7] == a->channels ? le(d + 8, 2) : 0;
}

static int parse(const uint8_t *cfg, size_t len, ua_alt_t *out, int max, bool speaker)
{
    int n = 0;
    ua_alt_t a;
    uint8_t ac = 0;
    bool in_as = false, pcm = false, ep = false;
    size_t off = 0;
    for (;;) {
        const uint8_t *d = next(cfg, len, &off);
        /* an interface descriptor or the end finishes the setting before it */
        if ((!d || d[1] == D_IFACE) && in_as && pcm && ep && a.channels && a.bytes >= 2 && a.bytes <= 4 && a.mps && n < max) {
            if (a.ver == 2) find_clock(cfg, len, &a, a.terminal);
            else if (speaker) a.mask = terminal_mask(cfg, len, &a);
            out[n++] = a;
        }
        if (!d) return n;
        switch (d[1]) {
        case D_IFACE:
            in_as = pcm = ep = false;
            if (d[0] < 9 || d[5] != 1) break;
            if (d[6] == 1) ac = d[2];
            if (d[6] == 2 && d[3]) {
                in_as = true;
                memset(&a, 0, sizeof a);
                a.ver = d[7] == 0x20 ? 2 : 1;
                a.iface = d[2];
                a.alt = d[3];
                a.ac_iface = ac;
            }
            break;
        case D_CS_IFACE:
            if (!in_as || d[0] < 4) break;
            if (d[2] == 1 && a.ver == 1 && d[0] >= 7) {
                a.terminal = d[3];
                pcm = le(d + 5, 2) == 1;
            } else if (d[2] == 1 && a.ver == 2 && d[0] >= 11) {
                a.terminal = d[3];
                pcm = d[5] == 1 && (d[6] & 1);
                a.channels = d[10];
                if (d[0] >= 15) a.mask = le(d + 11, 4) & 0x7FFFFFFF;      /* the top bit: "raw data" */
            } else if (d[2] == 2 && d[3] == 1 && a.ver == 1 && d[0] >= 8) {
                a.channels = d[4];
                a.bytes = d[5];
                a.bits = d[6];
                if (!d[7]) {
                    if (d[0] >= 14) { a.rate_min = le(d + 8, 3); a.rate_max = le(d + 11, 3); }
                } else {
                    for (int i = 0; i < d[7] && 8 + 3 * i + 3 <= d[0] && a.nrates < UA_RATES; i++)
                        a.rates[a.nrates++] = le(d + 8 + 3 * i, 3);
                }
            } else if (d[2] == 2 && d[3] == 1 && a.ver == 2 && d[0] >= 6) {
                a.bytes = d[4];
                a.bits = d[5];
            }
            break;
        case D_EP:
            if (!in_as || d[0] < 7 || (d[3] & 3) != 1 || !d[6]) break;       /* isochronous only */
            /* beside a speaker's own endpoint, one to the host is its feedback */
            if (!speaker && !(d[2] & 0x80)) pcm = false;                      /* a speaker's setting: not for the microphone */
            else if (speaker && (d[2] & 0x80)) {
                a.fb_ep = d[2];
                a.fb_mps = (uint16_t)(le(d + 4, 2) & 0x7FF);
                a.fb_interval = d[6];
            } else if (!ep && (speaker || (d[2] & 0x80)) && (d[3] >> 4 & 3) != 1) {
                ep = true;
                a.async = (d[3] >> 2 & 3) == 1;
                a.ep = d[2];
                a.mps = (uint16_t)(le(d + 4, 2) & 0x7FF);
                a.multi = le(d + 4, 2) >> 11 & 3;
                a.interval = d[6];
            }
            break;
        case D_CS_EP:
            if (in_as && a.ver == 1 && d[0] >= 4 && d[2] == 1) a.rate_ctl = d[3] & 1;
            break;
        }
    }
}

int ua_parse(const uint8_t *cfg, size_t len, ua_alt_t *out, int max) { return parse(cfg, len, out, max, false); }
int ua_parse_out(const uint8_t *cfg, size_t len, ua_alt_t *out, int max) { return parse(cfg, len, out, max, true); }

/* does what comes out of this entity come from the terminal? */
static bool comes_from(const uint8_t *cfg, size_t len, uint8_t ac, uint8_t id, uint8_t terminal)
{
    for (int hop = 0; hop < 8 && id; hop++) {
        if (id == terminal) return true;
        const uint8_t *d = entity(cfg, len, ac, id);
        if (!d) return false;
        if (d[2] == AC_FEATURE) id = d[4];
        else if ((d[2] == AC_MIXER || d[2] == AC_SELECT) && d[0] >= 6 && d[4]) id = d[5];       /* the first input */
        else if (d[2] >= 7 && d[2] <= 9 && d[0] >= 8 && d[6]) id = d[7];                         /* some processing */
        else return false;
    }
    return false;
}

/* one entry for all together, then one for each channel; 2.0: two bits per control, 3 = can be set */
static void feature(const uint8_t *d, uint8_t ver, ua_feature_t *f)
{
    memset(f, 0, sizeof *f);
    f->unit = d[3];
    int size = ver == 2 ? 4 : d[5], at = ver == 2 ? 5 : 6;
    for (int ch = 0; size && ch < 32 && at + size < d[0]; ch++, at += size) {
        if (ver == 2 ? (d[at] & 3) == 3 : d[at] & 1) f->mute |= 1u << ch;
        if (ver == 2 ? (d[at] >> 2 & 3) == 3 : d[at] >> 1 & 1) f->volume |= 1u << ch;
    }
}

bool ua_feature_in(const uint8_t *cfg, size_t len, uint8_t ver, uint8_t ac, uint8_t terminal, ua_feature_t *f)
{
    const uint8_t *d = entity(cfg, len, ac, terminal);
    if (!d || d[2] != AC_OUT_TERM || d[0] < 8) return false;
    uint8_t id = d[7];
    for (int hop = 0; hop < 4 && id && (d = entity(cfg, len, ac, id)) && d[2] == AC_FEATURE && d[0] >= 7; hop++) {
        feature(d, ver, f);
        if (f->volume) return true;
        id = d[4];
    }
    return false;
}

bool ua_feature(const uint8_t *cfg, size_t len, uint8_t ver, uint8_t ac, uint8_t terminal, ua_feature_t *f)
{
    bool in = false;
    size_t off = 0;
    for (const uint8_t *d; (d = next(cfg, len, &off));) {
        if (d[1] == D_IFACE && d[0] >= 9) in = d[2] == ac && d[5] == 1 && d[6] == 1;
        if (!in || d[1] != D_CS_IFACE || d[0] < 7 || d[2] != AC_FEATURE || !comes_from(cfg, len, ac, d[4], terminal)) continue;
        feature(d, ver, f);
        return true;
    }
    return false;
}

uint32_t ua_feedback(const uint8_t *p, size_t n, uint32_t nominal)
{
    if (n < 3 || !nominal) return 0;
    uint64_t v = le(p, n > 4 ? 4 : (int)n), half = nominal / 2;
    if (!v) return 0;
    while (v < nominal - nominal / 4) v <<= 1;
    while (v > nominal + half) v >>= 1;
    /* a clock is off by a tenth of a percent at the very most; a device filling up asks for a little more */
    return v > nominal - nominal / 8 && v < nominal + nominal / 8 ? (uint32_t)v : 0;
}

void ua_add_ranges(ua_alt_t *a, const uint8_t *data, size_t len)
{
    if (len < 2) return;
    size_t n = le(data, 2);
    for (size_t i = 0; i < n && 2 + 12 * i + 12 <= len; i++) {
        uint32_t lo = le(data + 2 + 12 * i, 4), hi = le(data + 6 + 12 * i, 4);
        if (lo == hi) { if (a->nrates < UA_RATES) a->rates[a->nrates++] = lo; }
        else if (hi > lo) { if (!a->rate_min || lo < a->rate_min) a->rate_min = lo; if (hi > a->rate_max) a->rate_max = hi; }
    }
}

static bool has_rate(const ua_alt_t *a, uint32_t r)
{
    for (int i = 0; i < a->nrates; i++) if (a->rates[i] == r) return true;
    return a->rate_max && r >= a->rate_min && r <= a->rate_max;
}

ua_fit_t ua_choose(const ua_alt_t *a, int n, bool hs, int *idx, uint32_t *rate)
{
    static const uint32_t want[] = { 48000, 44100, 32000, 24000, 22050, 16000, 8000 };
    int best = 0;
    bool many = false;
    for (int i = 0; i < n; i++) {
        /* packets a second; the host library's schedule holds 64 (micro)frames */
        if (a[i].multi || !a[i].interval || a[i].interval > 5 || a[i].bits < 16 || a[i].bits > a[i].bytes * 8) continue;
        uint32_t pps = (hs ? 8000u : 1000u) >> (a[i].interval - 1);
        for (int r = 0; r < (int)(sizeof want / sizeof *want); r++) {
            if (!has_rate(&a[i], want[r])) continue;
            if (want[r] / pps * a[i].channels * a[i].bytes > a[i].mps) continue;
            if (a[i].channels > 2) { many = true; break; }
            int score = 1000 - 100 * r + (a[i].bits > 16 ? 20 : 0) + a[i].channels;
            if (score > best) { best = score; *idx = i; *rate = want[r]; }
            break;
        }
    }
    return best ? UA_OK : many ? UA_MANY_CHANNELS : UA_NONE;
}

ua_fit_t ua_choose_raw(const ua_alt_t *a, int n, bool hs, uint32_t max_rate, int *idx, uint32_t *rate)
{
    static const uint32_t want[] = { 192000, 176400, 96000, 88200, 48000, 44100, 32000, 24000, 16000, 8000 };   /* whole in 10 ms */
    uint32_t best = 0;
    for (int i = 0; i < n; i++) {
        if (a[i].multi || !a[i].interval || a[i].interval > 5 || a[i].bits < 16 || a[i].bits > a[i].bytes * 8 || a[i].channels > UA_RAW_CH) continue;
        uint32_t pps = (hs ? 8000u : 1000u) >> (a[i].interval - 1);
        for (uint32_t r = 0; r < sizeof want / sizeof *want; r++) {
            if (want[r] > max_rate || !has_rate(&a[i], want[r]) || want[r] / pps * a[i].channels * a[i].bytes > a[i].mps) continue;
            uint32_t score = a[i].channels * 100u + (a[i].bits > 16 ? 50 : 0) + 10 - r;
            if (score > best) { best = score; *idx = i; *rate = want[r]; }
            break;
        }
    }
    return best ? UA_OK : UA_NONE;
}

ua_fit_t ua_choose_out(const ua_alt_t *a, int n, bool hs, uint16_t max_mps, int *idx, uint32_t *rate)
{
    static const uint32_t want[] = { 48000, 44100, 96000, 88200, 192000, 176400, 32000, 24000, 22050, 16000 };
    enum { RATES = sizeof want / sizeof *want };
    int best = 0;
    for (int i = 0; i < n; i++) {
        if (a[i].multi || !a[i].interval || a[i].interval > 5 || a[i].bits < 16 || a[i].bits > a[i].bytes * 8 || a[i].channels > UA_RAW_CH || a[i].mps > max_mps) continue;
        uint32_t pps = (hs ? 8000u : 1000u) >> (a[i].interval - 1);
        for (int r = 0; r < RATES; r++) {
            if (!has_rate(&a[i], want[r]) || (want[r] + pps - 1) / pps * a[i].channels * a[i].bytes > a[i].mps) continue;
            int score = 1000 * a[i].channels + 20 * (RATES - r) + (a[i].bits > 16);
            if (score > best) { best = score; *idx = i; *rate = want[r]; }
            break;
        }
    }
    return best ? UA_OK : UA_NONE;
}
