/* The apps for the App Store (TD_STORE): only the library, with the settings where the deck's key is, and few of those. */
#include "pages.h"
#include "ui/ui_about.h"

static void opened(void) {}

static bool row(const char *text)
{
    lv_obj_t *list = lv_obj_get_child(lv_screen_active(), 1);
    for (int y = 0; y < 3000; y += 80) {
        lv_obj_scroll_to_y(list, y, LV_ANIM_OFF); run(50);
        if (sees(text)) return true;
    }
    return false;
}

int main(void)
{
    start();
    ui_show_find(); run(600); OK(sees(LV_SYMBOL_SETTINGS) && sees("FILTER") && !sees("DECK")); shot("store_library");
    /* whatever wants another page stays here */
    ui_show_deck_anim(); ui_show_deck(); ui_show_radio(); ui_show_workbench(); ui_show_history(); ui_show_inputs(); ui_show_levels(); run(600);
    OK(sees("FILTER") && !ui_deck_visible()); shot("store_stays");
    s_last = -1; tap_text(LV_SYMBOL_SETTINGS); OK(posted(TD_EVT_UI_SETTINGS));
    ui_settings_info("1204 songs in the library\nThe music takes 5.8 GB\n58.0 GB free of 64.0 GB", "Tape Deck 0.1 on the iPhone");
    lv_obj_t *lib = lv_screen_active();
    ui_show_settings(); run(100);                            /* it comes in from the left, straight: neither page is higher or lower meanwhile */
    printf("library at %d, %d\n", (int)lv_obj_get_x(lib), (int)lv_obj_get_y(lib)); OK(lv_obj_get_y(lib) == 0 && lv_obj_get_x(lib) > 0);
    run(500); shot("store_settings");
    {   /* how far the listening is, and how long it takes yet; nothing of that before it is known */
        extern uint32_t s_printed, s_toprint, s_listened, s_to_hear, s_eta;
        s_printed = s_toprint = s_to_hear = 1204; s_listened = 300; run(2500); OK(sees("Listening to how your songs sound (CLAP)") && !sees("left, plugged in"));
        s_eta = 60; run(2500); OK(sees("About 1 minute left")); s_eta = 9 * 3600 + 600; run(2500); OK(sees("About 9 hours left, plugged in")); shot("store_listening");
        s_eta = 60 * 3600; run(2500); OK(sees("About 3 days left")); s_listened = 1204; s_eta = 0; run(2500); OK(sees("All songs are done"));
        s_printed = s_toprint = s_listened = s_to_hear = 0;
    }
    OK(sees("LIBRARY") && sees("Tape Deck group") && !sees("WORKBENCH") && !sees("Music server") && !sees("Microphones start the tape") && !sees("Phones and speakers"));
    OK(row("REBUILD") && !row("Erase") && !row("CHECK FOR UPDATE") && !row("Clock")); shot("store_settings_end");
    lv_obj_scroll_to_y(lv_obj_get_child(lv_screen_active(), 1), 0, LV_ANIM_OFF); run(100);
    tap_text("Tape Deck group"); run(400); OK(sees("BACK")); shot("store_group"); tap_text("BACK"); run(300);
    /* what it says of itself: nothing of the deck, the boards or the full apps */
    ui_about_open(lv_screen_active(), opened, opened); run(300); shot("store_about"); OK(sees("HOW TO USE IT"));
    OK(!sees("LRCLIB") && sees("open source") && !sees("cassette deck does") && !sees("touch-screen board"));
    lv_obj_t *page = lv_obj_get_parent(seen(ABOUT_PAGE, 0, false));
    while (!lv_obj_is_scrollable(page)) page = lv_obj_get_parent(page);
    bool lvgl = false, clap = false, ffmpeg = false, gpl = false;
    for (int i = 0; i < 200 && lv_obj_get_scroll_bottom(page) > 0; i++) {
        lv_obj_scroll_by(page, 0, -300, LV_ANIM_OFF); run(50);
        if (i == 1) shot("store_licenses");
        if (!ffmpeg && sees("FFmpeg")) { ffmpeg = true; shot("store_ffmpeg"); }
        gpl |= sees("GNU LESSER GENERAL PUBLIC LICENSE");
        lvgl |= sees("LVGL"); clap |= sees("CLAP");
        OK(!sees("Only in the apps") && !sees("IN THE FIRMWARE") && !sees("iPhone app"));
    }
    OK(lvgl && clap && ffmpeg && gpl);
    shot("store_license_end"); OK(sees("limitations under the License"));    /* the Apache License itself is its end: NOTICE only names it */
    tap_text("BACK"); run(300);
    s_last = -1; tap_text("LIBRARY"); OK(posted(TD_EVT_UI_DECK));
    ui_show_deck_anim(); run(600); OK(sees("FILTER"));
    return done("store");
}
