#include "ui/ui_text.h"
#include <stdio.h>
#include <string.h>

/* U+00C0–U+017F, two characters each; a space means "just the first one" */
static const char LATIN[] =
    "A A A A A A AEC E E E E I I I I DhN O O O O O x O U U U U Y Thss"
    "a a a a a a aec e e e e i i i i dhn o o o o o / o u u u u y thy "
    "A a A a A a C c C c C c C c D d D d E e E e E e E e E e G g G g "
    "G g G g H h H h I i I i I i I i I i IJijJ j K k k L l L l L l L "
    "l L l N n N n N n n N n O o O o O o OEoeR r R r R r S s S s S s "
    "S s T t T t T t U u U u U u U u U u U u W w Y y Y Z z Z z Z z s ";
_Static_assert(sizeof LATIN == 2 * 0xC0 + 1, "one pair per character");

static const char *spell(uint32_t c, char pair[3])
{
    if (c >= 0xC0 && c < 0x180) {
        const char *p = &LATIN[(c - 0xC0) * 2];
        pair[0] = p[0];
        pair[1] = p[1] == ' ' ? 0 : p[1];
        pair[2] = 0;
        return pair;
    }
    if (c >= 0x300 && c < 0x370) return "";                 /* accents stored apart from their letter */
    if (c >= 0x2010 && c <= 0x2015) return "-";
    if (c >= 0x2000 && c <= 0x200A) return " ";
    switch (c) {
    case 0xA0: return " ";
    case 0xA1: return "!";
    case 0xBF: return "?";
    case 0xAB: case 0xBB: case 0x201C: case 0x201D: case 0x201E: return "\"";
    case 0xB4: case 0x2018: case 0x2019: case 0x2032: return "'";
    case 0xB7: return "\xE2\x80\xA2";                       /* middle dot → bullet */
    case 0xA9: return "(c)";
    case 0xAE: return "(R)";
    case 0x2026: return "...";
    case 0x2122: return "(TM)";
    case 0x2192: return ">";
    case 0x2212: return "-";
    case 0x2713: return "\xEF\x80\x8C";                     /* LV_SYMBOL_OK */
    case 0xAD: case 0x200B: case 0x200D: case 0xFE0F: case 0xFEFF: return "";
    default: return "?";
    }
}

void ui_text(char *out, size_t n, const char *s)
{
    size_t o = 0;
    while (*s) {
        const uint8_t *u = (const uint8_t *)s;
        int len = u[0] < 0x80 ? 1 : (u[0] & 0xE0) == 0xC0 ? 2 : (u[0] & 0xF0) == 0xE0 ? 3 : (u[0] & 0xF8) == 0xF0 ? 4 : 0;
        uint32_t c = len == 1 ? u[0] : len ? u[0] & (0x7Fu >> len) : 0xFFFD;
        for (int i = 1; i < len; i++) {
            if ((u[i] & 0xC0) != 0x80) { len = 0; c = 0xFFFD; break; }          /* cut short */
            c = c << 6 | (u[i] & 0x3F);
        }
        if (!len) len = 1;
        char pair[3], same[5] = { 0 };
        bool has = c < 0x80 || c == 0xB0 || c == 0x2022 || (c >= 0xF000 && c < 0xF900);
        if (has) memcpy(same, s, (size_t)len);
        const char *t = has ? same : spell(c, pair);
        size_t k = strlen(t);
        if (o + k + 1 > n) break;
        memcpy(out + o, t, k);
        o += k;
        s += len;
    }
    out[o] = 0;
}

const char *ui_clock(char *b, size_t n, uint32_t ms)
{
    const unsigned s = (unsigned)(ms / 1000);
    if (s >= 86400) snprintf(b, n, "%ud %u:%02u:%02u", s / 86400, s / 3600 % 24, s / 60 % 60, s % 60);
    else if (s >= 3600) snprintf(b, n, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    else snprintf(b, n, "%u:%02u", s / 60, s % 60);
    return b;
}

void ui_label(lv_obj_t *label, const char *s)
{
    char t[400];
    ui_text(t, sizeof t, s);
    if (strcmp(lv_label_get_text(label), t)) lv_label_set_text(label, t);
}
