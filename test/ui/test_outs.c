/* The list that comes up from the player on a board with an amplifier for external speakers: internal, external, Bluetooth, and recording */
#include "pages.h"
#include "ui/ui_find.h"
#include <unistd.h>

static bool s_ext, s_gone;
bool amp_external(void); bool amp_external(void) { return s_ext; }
bool amp_missing(void); bool amp_missing(void) { return s_gone; }
static void menu(void) { const int32_t h = lv_display_get_vertical_resolution(NULL); tap(300, h - 26); run(400); NEED(sees("Internal Speaker")); }
static void away(void) { tap(20, 20); run(400); NEED(!sees("Internal Speaker")); s_last = -1; }

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    start();
    ui_show_find();
    for (int i = 0; i < 20; i++) { run(50); usleep(3000); }
    s_cfg.output = OUT_BOARD;
    menu(); shot("outs_internal"); OK(sees("External Speakers") && sees("Bluetooth speaker") && sees("Record from")); s_last = -1;
    tap_text("External Speakers"); OK(s_last == TD_EVT_UI_CONNECT_SPEAKER && WITH(td_peer_t)->bda[5] == 2); s_last = -1; run(400);
    s_ext = true; menu(); shot("outs_external"); s_last = -1;
    tap_text("Internal Speaker"); OK(s_last == TD_EVT_UI_CONNECT_SPEAKER && !WITH(td_peer_t)->bda[5]); s_last = -1; run(400);
    menu(); s_last = -1; tap_text("Bluetooth speaker"); OK(s_last == TD_EVT_UI_BT_SPEAKER); run(400);
    s_gone = true; menu(); shot("outs_no_answer"); OK(sees("External Speakers: no answer")); away();
    return done("outs");
}
