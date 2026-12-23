#include "ui/ui_about.h"
#include "ui/ui_parts.h"

static lv_obj_t *s_over;
static void (*s_github)(void);

static void on_back(lv_event_t *e)   { (void)e; if (s_over) lv_obj_delete_async(s_over); s_over = NULL; }
static void on_github(lv_event_t *e) { (void)e; s_github(); }

static int para(lv_obj_t *p, int y, const char *head, const char *text)
{
    const int w = 640, x = (UI_W - w) / 2;
    up_text(p, x, y, 0, &lv_font_montserrat_14, C_AMBER3, head);
    lv_obj_t *l = up_text(p, x, y + 20, 0, &lv_font_montserrat_20, C_TEXT, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, w);
    lv_obj_update_layout(l);
    return y + 20 + lv_obj_get_height(l) + 16;
}

void ui_about_open(lv_obj_t *screen, void (*github)(void))
{
    if (s_over) return;
    s_github = github;
    s_over = up_box(screen, 0, 0, UI_W, 480, C_FACE, 0);
    lv_obj_set_clickable(s_over, true);
    lv_obj_t *bar = up_box(s_over, 0, 0, UI_W, 48, C_BAR, 0);
    up_button(bar, 8, 8, 108, 32, LV_SYMBOL_LEFT "  BACK", NULL, on_back, NULL);
    up_text(bar, 132, 12, 0, &lv_font_montserrat_20, C_TEXT, "ABOUT");
    lv_obj_t *page = up_box(s_over, 0, 48, UI_W, 432, C_FACE, 0);
    lv_obj_set_scrollable(page, true);
    lv_obj_set_scroll_dir(page, LV_DIR_VER);
    int y = 18;
    y = para(page, y, "WHAT THIS IS", "This app tests the firmware of Tape Deck, a pocket cassette deck you can put together yourself from a small "
                                      "touch-screen board. The screens and the code behind them are the deck's own.");
    y = para(page, y, "HOW FAR IT IS", "It hasn't run on a real board yet. The app plays, records from a microphone and tunes in to internet radio; "
                                       "recording from a phone over Bluetooth needs the real deck.");
    y = para(page, y, "WHERE IT COMES FROM", "It is open source, on GitHub: the code, the parts you need and how to build it. There is a Mac version and an iPhone version of the app.");
    up_button(page, (UI_W - 640) / 2, y + 4, 640, 48, "OPEN  " ABOUT_PAGE, NULL, on_github, NULL);
    up_box(page, 0, y + 52, 1, 20, C_FACE, 0);          /* room below it */
}
