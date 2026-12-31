/* Recording from a phone: the list that comes up from the player, its + for a new phone */
#include "pages.h"
#include "ui/ui_find.h"
#include "ui/ui_taping.h"
#include <unistd.h>

static bool pairs(td_pair_t how) { const bool y = s_last == TD_EVT_UI_PAIR && *WITH(uint8_t) == how; s_last = -1; return y; }
static void menu(void) { const int32_t h = lv_display_get_vertical_resolution(NULL); tap(300, h - 26); run(400); NEED(sees("Internal Speaker") || sees("This device")); }

static void songs(void) { for (int i = 0; i < 20; i++) { run(50); usleep(3000); } }     /* they are looked up by a real thread */
static lv_area_t at(const char *t) { lv_refr_now(NULL); lv_obj_t *o = seen(t, 0, true); if (!o) { printf("FAIL: \"%s\" is not there\n", t); shot("fail"); } NEED(o); lv_area_t a; lv_obj_get_coords(o, &a); return a; }

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    start();
    ui_show_find(); songs();
    s_cfg.rec_source = REC_SRC_PHONE; s_cfg.output = OUT_BOARD;

    /* a phone is known: the row calls it. Nothing else is asked for meanwhile */
    s_known[0] = (known_t){ .bda = { 1 }, .kind = KNOWN_PHONE, .name = "My phone" }; s_nknown = 1;
    menu(); shot("phone_menu"); OK(sees("My phone"));
    tap_text("My phone"); OK(s_last == TD_EVT_KEY); s_last = -1; s_state = DECK_REC_STANDBY; run(800); OK(quiet() && ui_taping_shown() && !ui_taping_waits() && sees("Calling your phone")); shot("phone_calling");
    ui_set_source("My phone"); run(600); OK(quiet() && sees("My phone is connected") && !ui_taping_waits()); shot("phone_connected"); ui_taping_show(NULL); run(300);

    /* the +, although it is connected: the deck hangs up on it, and says what to do */
    menu(); { const lv_area_t a = at("My phone"); tap(164 + 300 - 34, (a.y1 + a.y2) / 2); } OK(pairs(PAIR_NEW) && ui_taping_waits() && sees("Pair a new phone") && sees("choose \"Tape Deck")); shot("phone_pairing");
    ui_set_source(NULL); ui_set_pairing(true); run(9000); OK(quiet() && ui_taping_waits() && sees("Pair a new phone"));
    ui_set_pairing(false); run(700); OK(pairs(PAIR_OPEN)); ui_set_pairing(true);         /* two minutes are over, and it still waits */
    ui_set_source("New phone"); ui_set_pairing(false); run(900); OK(quiet() && !ui_taping_waits() && sees("New phone is connected"));
    ui_set_source(NULL); run(3500); OK(pairs(PAIR_OPEN) && sees("Waiting for a phone")); ui_set_pairing(true); run(4000); OK(quiet());      /* it leaves */
    ui_set_pairing(false); ui_taping_show(NULL); s_state = DECK_STOPPED; run(300);

    /* the one that was called doesn't answer: any phone may, once the deck listens */
    menu(); tap_text("My phone"); s_state = DECK_REC_STANDBY; s_last = -1; run(7000); OK(quiet()); run(2000); OK(pairs(PAIR_OPEN) && sees("Waiting for a phone") && sees("choose \"Tape Deck")); shot("phone_waiting");
    ui_taping_show(NULL); s_state = DECK_STOPPED; run(300);
    return done("phone");
}
