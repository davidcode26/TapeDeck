#include "ui/ui_about.h"
#include "ui/ui_parts.h"
#ifdef TD_SLICES
#include "work/slicer.h"
#include <stdio.h>
#endif
#include <string.h>

#if __has_include("td_notice.h")                /* the apps' builds make it of NOTICE (mac/headers.sh) */
static const char k_notice[] =
#include "td_notice.h"
;
#else
static const char k_notice[] = "";
#endif

#define WIDE 440                             /* the text */
static lv_obj_t *s_over;
static void (*s_github)(void), (*s_guide)(void);

static void on_back(lv_event_t *e)   { (void)e; if (s_over) lv_obj_delete_async(s_over); s_over = NULL; }
static void on_github(lv_event_t *e) { (void)e; s_github(); }
static void on_guide(lv_event_t *e)  { (void)e; s_guide(); }


static int para(lv_obj_t *p, int y, const char *head, const char *text)
{
    const int w = WIDE, x = (UI_UP_W - w) / 2;
    up_text(p, x, y, 0, &lv_font_montserrat_14, C_AMBER3, head);
    lv_obj_t *l = up_text(p, x, y + 20, 0, &lv_font_montserrat_20, C_TEXT, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w);
    lv_obj_update_layout(l);
    return y + 20 + lv_obj_get_height(l) + 16;
}

#ifdef TD_STORE
/* NOTICE is about the boards and the full apps, too. What it says of those isn't for this one: "(Only in the apps; ...)" goes, and on the iPhone
 * the paragraph of what only the Mac app has. false: leave it out */
static bool for_store(char *b)
{
    if (!strncmp(b, "PARTS BY OTHERS", 15)) strcpy(b, "PARTS BY OTHERS");
#ifdef TD_PLAIN_FILES
    if (strstr(b, "(Not in the iPhone app.)")) return false;
#endif
    static const char *const cut[] = { " (Only in the apps", " (Not in the iPhone app.)" };
    for (int i = 0; i < 2; i++) {
        char *from = strstr(b, cut[i]), *to = from ? strchr(from, ')') : NULL;
        if (to) memmove(from, to + 1, strlen(to + 1) + 1);
    }
    return true;
}
#endif

/* Each paragraph is a label, so that only those in view are drawn; its lines are joined, but for lists */
static int notice(lv_obj_t *p, int y)
{
    static char b[2048];
    for (const char *s = k_notice; *s;) {
        const char *e = strstr(s, "\n\n");
        const size_t n = e ? (size_t)(e - s) : strlen(s);
        size_t k = 0;
        for (size_t i = 0; i < n && k < sizeof b - 1; i++) {
            if (s[i] == ' ' && (!k || b[k - 1] == ' ')) continue;         /* LICENSE is indented */
            b[k++] = s[i] == '\n' && i + 1 < n && s[i + 1] != '-' && s[i + 1] != '\n' && s[i + 1] >= ' ' ? ' ' : s[i];
        }
        while (k && b[k - 1] == '\n') k--;
        b[k] = 0;
        s += n;
        while (*s == '\n') s++;
#ifdef TD_STORE
        if (!for_store(b)) continue;
#endif
        lv_obj_t *l = up_text(p, (UI_UP_W - WIDE) / 2, y, 0, &lv_font_montserrat_14, C_MUTED, "");
        lv_label_set_text(l, b);                /* up_text cuts what is this long */
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, WIDE);
        lv_obj_update_layout(l);
        y += lv_obj_get_height(l) + 10;
    }
    return y;
}

void ui_about_open(lv_obj_t *screen, void (*github)(void), void (*guide)(void))
{
    if (s_over) return;
    s_github = github;
    s_guide = guide;
    s_over = up_box(screen, 0, 0, UI_UP_W, UI_UP_H, C_FACE, 0);
    lv_obj_set_clickable(s_over, true);
    lv_obj_t *bar = up_box(s_over, 0, 0, UI_UP_W, 48, C_BAR, 0);
    up_button(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(bar, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, "ABOUT");
    lv_obj_t *page = up_box(s_over, 0, 48, UI_UP_W, UI_UP_H - 48, C_FACE, 0);
    lv_obj_set_scrollable(page, true);
    lv_obj_set_clickable(page, true);                   /* or a finger on it goes to what is behind, which doesn't scroll */
    lv_obj_set_style_width(page, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(page, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(page, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(page, C_AMBER3, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, LV_PART_SCROLLBAR);
    lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_ON);
    lv_obj_set_scroll_dir(page, LV_DIR_VER);
    int y = 18;
    if (guide) {
        up_button(page, (UI_UP_W - WIDE) / 2, y, WIDE, 48, "HOW TO USE IT  " LV_SYMBOL_RIGHT, NULL, on_guide, NULL);
        y += 66;
    }
#ifdef TD_SLICES
    {                                                   /* a test build: how fast the new prints are made, and where the time goes */
        uint32_t songs, ms;
        int part[4];
        char s[240];
        if (slicer_speed(&songs, &ms, part)) {
            snprintf(s, sizeof s, "Since it was opened: %u songs in %u s, %.1f a second. Of the work %d%% is reading and decoding, %d%% bringing the sound to 8 kHz, %d%% the prints. %d songs at once.",
                     (unsigned)songs, (unsigned)(ms / 1000), ms ? songs * 1000.0 / ms : 0.0, part[0], part[1], part[2], part[3]);
            y = para(page, y, "TEST: NEW PRINTS", s);
        }
    }
#endif
    y = para(page, y, "WHAT IT DOES", 
#ifdef TD_STORE
                                      "Tape Deck plays your songs, finds them by how they sound, and tells you which song of your library is on in the room. If you have timed lyrics for it, they are shown along with it.");
#else
                                      "Tape Deck plays and records music the way a cassette deck does. It plays your songs, records from a microphone "
                                      "and from internet radio, "
                                      "shows lyrics in time, and tells you which song of your library is on in the room.");
#endif
#ifdef TD_STORE
    y = para(page, y, "WHERE IT COMES FROM", "It is open source, on GitHub.");
#else
    y = para(page, y, "WHERE IT COMES FROM", "It is open source, on GitHub, for the Mac and the iPhone. The same code is made for a pocket cassette deck, too, that you can put "
                                             "together yourself from a small touch-screen board. That one hasn't run on a real board yet.");
#endif
    up_button(page, (UI_UP_W - WIDE) / 2, y + 4, WIDE, 48, "OPEN  " ABOUT_PAGE, NULL, on_github, NULL);
    y += 72;
    if (k_notice[0]) {
        up_text(page, (UI_UP_W - WIDE) / 2, y, 0, &lv_font_montserrat_14, C_AMBER3, "LICENSES");
        y = notice(page, y + 24);
    }
    up_box(page, 0, y, 1, 20, C_FACE, 0);               /* room below it */
}
