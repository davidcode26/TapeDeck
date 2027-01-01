/* The deck with the other pages behind it: its keys, microphones, phones, what plays next, an interface's inputs, the screen going dark. */
#include "pages.h"
#include "ui/ui_width.h"

/* the middle of each key, and where they are (ui.c) */
enum { REC = 32, PAUSE = 84, REW = 140, PLAY = 206, FF = 272, REPEAT = 394 };
#define EXTRA (UI_UP_H - 800)
#define WIN  (110 + 298 + EXTRA / 2 + 6)
#define VU   (WIN + 270 + EXTRA / 3 + 6)
#define KEYS (VU + 36)
#define SOURCE 80, 82
#define SPEAKER 400, 82

static const td_setting_change_t *setting(void) { return WITH(td_setting_change_t); }

static void keys(void)
{
    shot("deck_stopped");
    OK(sees("798 h of blank tape") && !sees("SD "));
    s_last = -1;
    tap(358, 28); OK(posted(TD_EVT_UI_HISTORY));
    tap(410, 28); OK(posted(TD_EVT_UI_SETTINGS));
    tap_nth(LV_SYMBOL_PLAY, 0); OK(posted(TD_EVT_KEY) && WITH(td_key_event_t)->key == TD_KEY_PLAY);
    tap_text(LV_SYMBOL_EJECT); OK(posted(TD_EVT_KEY) && WITH(td_key_event_t)->key == TD_KEY_STOP);
    tap(REC, KEYS + 40); OK(posted(TD_EVT_KEY) && WITH(td_key_event_t)->key == TD_KEY_REC);
    s_last = -1; tap(REC, KEYS + 7); OK(posted(TD_EVT_KEY) && WITH(td_key_event_t)->key == TD_KEY_REC);        /* on its light */
    s_last = -1; tap(PLAY, KEYS - 5); OK(posted(TD_EVT_KEY) && WITH(td_key_event_t)->key == TD_KEY_PLAY);      /* a finger just above it */
    OK(!sees("F.FWD") && !sees("PAUSE") && !sees("EJECT") && !sees("SPLIT") && sees(LV_SYMBOL_SHUFFLE));       /* SPLIT only while recording */
    ui_set_speaker("Kitchen Speaker", true); run(200);
    tap_text("RADIO"); OK(posted(TD_EVT_UI_RADIO));
}

/* the song that is on in the room: its name stays, under what passes by, until it is over */
static void heard(void)
{
    ui_heard("Heard nearby: Paper Lanterns by Juniper Heights"); run(7000); OK(sees("Paper Lanterns")); shot("deck_heard");
    ui_flash("VOLUME 50%"); run(300); OK(sees("VOLUME 50%") && !sees("Paper Lanterns")); run(6000); OK(sees("Paper Lanterns"));
    ui_heard(NULL); run(300); OK(!sees("Paper Lanterns"));
    ui_heard("Heard nearby: Paper Lanterns by Juniper Heights"); run(300);
    state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED); ui_show_find(); run(400); ui_show_deck_anim(); run(400); OK(sees("Heard nearby: Paper Lanterns"));      /* to the library and back */
    state(DECK_PLAYING, TD_PLAY_PLAYING); run(300); OK(!sees("Paper Lanterns")); state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); OK(!sees("Paper Lanterns"));
}

/* another speaker, without leaving the deck */
static void speaker(void)
{
    s_cfg.output = OUT_BT; ui_set_speaker("Kitchen Speaker with a long name", true); state(DECK_PLAYING, TD_PLAY_PLAYING); run(5500); s_last = -1;
    shot("speaker_button");
    tap(SPEAKER); OK(posted(TD_EVT_UI_SPEAKERS));
    td_peer_t p[10] = { { .name = "This device" }, { .bda = { 0, 0, 0, 0, 0, 1 }, .name = "USB Audio" }, { .bda = { 1 }, .name = "Kitchen Speaker with a long name" }, { .bda = { 2 }, .name = "Boombox" } };
    ui_pick_speaker(p, 4); run(200); shot("speaker_list");
    tap(100, 500); run(200); OK(quiet() && !sees("Boombox"));            /* beside it: away, and nothing below was touched */
    ui_pick_speaker(p, 4); run(200); tap_text("Boombox"); run(200);
    OK(posted(TD_EVT_UI_CONNECT_SPEAKER) && WITH(td_peer_t)->bda[0] == 2 && !sees("FIND ANOTHER"));
    ui_set_speaker("Boombox", false); run(200); OK(sees("Boombox..."));
    ui_pick_speaker(p, 4); run(200); tap_text("FIND ANOTHER"); OK(posted(TD_EVT_UI_FIND_SPEAKER)); run(200);
    for (int i = 4; i < 10; i++) { p[i] = (td_peer_t){ .bda = { (uint8_t)i } }; snprintf(p[i].name, sizeof p->name, "Speaker %d", i); }
    ui_pick_speaker(p, 10); run(200); shot("speaker_list_long");
    state(DECK_RECORDING, TD_PLAY_STOPPED); run(200); OK(!sees("FIND ANOTHER"));       /* not while it records */
    ui_pick_speaker(p, 4); run(200); OK(!sees("FIND ANOTHER"));
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(200);
}

static void source(void)
{
    s_cfg.rec_source = REC_SRC_PHONE; s_cfg.output = OUT_BT;
    state(DECK_STOPPED, TD_PLAY_STOPPED); ui_settings_changed(); run(300); s_last = -1; shot("top_bar");
    OK(sees("M4A") && sees("Boombox"));                       /* where PLAY will go, already when stopped */
    tap(SPEAKER); OK(posted(TD_EVT_UI_SPEAKERS));
    /* a headset is offered by its name, and only once there is one */
    ui_last_headset(""); tap(SOURCE); run(200); OK(quiet() && sees("USB microphone") && !sees("Trail Buds")); shot("source_list_none");
    ui_last_headset("Trail Buds"); run(200); OK(sees("Trail Buds")); tap(440, 640); run(200); OK(!sees("Trail Buds"));
    tap(SOURCE); run(200); shot("source_list"); OK(quiet() && sees("Trail Buds") && !sees("OPUS"));
    tap_text("USB microphone"); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_REC_SOURCE && setting()->value == REC_SRC_USB);
    OK(sees("Trail Buds") && !sees("FLAC"));           /* still open, and once it is taken, how to record it */
    s_cfg.rec_source = REC_SRC_BT; s_cfg.voice[REC_SRC_BT] = true; ui_settings_changed(); run(200); shot("source_list_mic"); OK(sees("FLAC"));
    tap_text("VOICE MODE"); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_MIC_VOICE && setting()->value == 0 && sees("FLAC"));
    s_cfg.voice[REC_SRC_BT] = false; ui_settings_changed(); run(200);
    tap_text("VOICE MODE"); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_MIC_VOICE && setting()->value == 1);
    tap_text("Wait for Bluetooth"); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_REC_SOURCE && setting()->value == REC_SRC_PHONE);
    run(200); OK(!sees("Trail Buds"));                 /* nothing to choose for a phone: it closes */
    s_cfg.rec_source = REC_SRC_MIC; ui_settings_changed(); run(200); OK(!sees("Trail Buds"));
    tap(SOURCE); run(200); tap_text("FLAC"); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_MIC_WAV && setting()->value == MIC_TO_FLAC); run(200);
    /* the hours follow each choice, in the list and on the cassette, and the list stays until one taps beside it */
    OK(sees("160 kbps") && sees("1277 h of blank tape")); tap_text("256"); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_OPUS_KBPS && setting()->value == 256);
    s_cfg.opus_bitrate_kbps = 256; ui_settings_changed(); run(200); OK(sees("256 kbps") && sees("798 h of blank tape")); shot("source_list_kbps");
    s_cfg.voice[REC_SRC_MIC] = true; ui_settings_changed(); run(200); OK(sees("32 kbps") && sees("6388 h of blank tape") && !sees("192"));
    s_cfg.voice[REC_SRC_MIC] = false; s_cfg.opus_bitrate_kbps = 160;
    s_cfg.mic_to = MIC_TO_WAV; ui_settings_changed(); run(200); OK(sees("133 h of blank tape") && !sees("kbps"));
    s_cfg.rec_source = REC_SRC_USB; ui_settings_changed(); run(200); OK(sees("88 h of blank tape"));
    tap_text("192 kHz"); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_USB_KHZ && setting()->value == 192);
    s_raw = (wav_fmt_t){ .rate = 48000, .channels = 2, .bits = 24 };                         /* what the last recording was says nothing now */
    s_cfg.usb_khz = 192; ui_settings_changed(); run(200); OK(sees("22 h of blank tape")); shot("source_list_khz");
    s_usb = (usb_inputs_t){ .channels = 32, .picked = 0xFFFFFFFF }; ui_settings_changed(); run(200); OK(sees("1 h of blank tape"));
    s_usb = (usb_inputs_t){ 0 }; s_raw = (wav_fmt_t){ 0 }; s_cfg.usb_khz = 48; s_cfg.mic_to = MIC_TO_OPUS; s_cfg.rec_source = REC_SRC_MIC; ui_settings_changed(); run(200);
    tap(440, 640); run(200); OK(!sees("Trail Buds"));
    state(DECK_RECORDING, TD_PLAY_STOPPED); s_last = -1; tap(SOURCE); run(200); OK(quiet() && !sees("Trail Buds") && sees("Stop recording"));
    run(6000);
    /* a phone that sends no AAC is recorded to Opus: then the hours are those of its bitrate */
    s_cfg.rec_source = REC_SRC_PHONE; state(DECK_STOPPED, TD_PLAY_STOPPED); ui_settings_changed(); run(200); OK(sees("798 h of blank tape"));
    const td_codec_info_t sbc = { .codec = TD_CODEC_SBC, .sample_rate = 44100, .channels = 2, .bitrate_kbps = 328 };
    state(DECK_REC_STANDBY, TD_PLAY_STOPPED); ui_set_codec(&sbc); run(11000); OK(sees("1277 h of blank tape") && sees("BLUETOOTH") && sees("OPUS") && sees("TYPE II")); shot("top_bar_opus");
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(200);
}

/* the lights in the keys; which: x of the key's middle */
static lv_color_t light(int x) { return pixel(x, KEYS + 7); }
static bool red(int x) { const lv_color_t c = light(x); return c.red > 220 && c.green < 100; }
static bool green(int x) { const lv_color_t c = light(x); return c.green > 200 && c.red < 100; }
static bool amber(int x) { const lv_color_t c = light(x); return c.red > 220 && c.green > 150; }
static bool blue(int x) { const lv_color_t c = light(x); return c.blue > 220 && c.red < 100; }
static bool dark_all(void) { return !red(REC) && !blue(REC) && !green(PLAY) && !amber(REW) && !amber(FF) && !amber(PAUSE); }
/* seen on and off within a second */
static bool blinks(bool (*f)(int), int x) { int on = 0; for (int i = 0; i < 8; i++) { run(125); on += f(x); } return on > 1 && on < 7; }
static bool steady(bool (*f)(int), int x) { int on = 0; for (int i = 0; i < 8; i++) { run(125); on += f(x); } return on == 8; }

static void key_lights(void)
{
    s_cfg.rec_source = REC_SRC_PHONE; ui_settings_changed();
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(600); OK(dark_all());
    state(DECK_REC_STANDBY, TD_PLAY_STOPPED); OK(blinks(blue, REC) && !red(REC) && !green(PLAY) && !amber(PAUSE));      /* no phone is connected yet */
    state(DECK_RECORDING, TD_PLAY_STOPPED); OK(steady(red, REC) && !green(PLAY) && !amber(PAUSE)); shot("keys_recording"); OK(sees("SPLIT") && !sees(LV_SYMBOL_SHUFFLE));
    ui_phone_rests(true); OK(blinks(red, REC) && !blue(REC) && !amber(PAUSE)); ui_phone_rests(false); run(300); OK(steady(red, REC));      /* the phone is paused, and goes on */
    ui_phone_rests(true); s_cfg.rec_source = REC_SRC_MIC; run(300); OK(steady(red, REC)); s_cfg.rec_source = REC_SRC_PHONE;
    /* it is paused, and then it goes away: blue; it is there again: red, and steady once it plays */
    ui_set_source("My phone"); state(DECK_RECORDING, TD_PLAY_STOPPED); ui_phone_rests(true); run(300); OK(blinks(red, REC) && sees("REC PAUSED")); ui_phone_rests(false); run(300); OK(!sees("REC PAUSED") && sees("RECORDING")); ui_phone_rests(true); ui_set_source(NULL); state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(300); OK(blinks(blue, REC) && !red(REC));
    ui_set_source("My phone"); run(300); OK(blinks(red, REC) && !blue(REC)); state(DECK_RECORDING, TD_PLAY_STOPPED); run(300); OK(steady(red, REC)); ui_set_source(NULL);
    state(DECK_REC_PAUSED, TD_PLAY_STOPPED); OK(steady(red, REC) && steady(amber, PAUSE) && !green(PLAY)); shot("keys_rec_paused"); OK(sees("SPLIT") && !sees(LV_SYMBOL_SHUFFLE));
    state(DECK_PLAYING, TD_PLAY_PLAYING); OK(steady(green, PLAY) && !red(REC) && !amber(PAUSE));
    ui_skipped(1); run(60); OK(amber(FF) && !amber(REW) && green(PLAY)); shot("keys_skip"); run(400); OK(!amber(FF));
    ui_skipped(1); run(60); ui_skipped(-1); run(60); OK(amber(REW) && !amber(FF)); run(400); OK(!amber(REW));
    for (int i = 0; i < 5; i++) { ui_skipped(-1); run(100); } OK(amber(REW)); run(400); OK(!amber(REW));
    state(DECK_PAUSED, TD_PLAY_PAUSED); OK(steady(amber, PAUSE) && steady(green, PLAY)); shot("keys_paused");
    state(DECK_PAUSED, TD_PLAY_WAITING); OK(blinks(green, PLAY) && !amber(PAUSE));
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(600); OK(dark_all());
}

/* off, all, one: a light, and a 1 beside the arrows. The library's button and the settings show on it, too */
static void repeat_key(void)
{
    s_cfg.repeat = REPEAT_OFF; ui_set_modes(false, REPEAT_OFF); run(100); OK(!green(REPEAT));
    for (int i = 0; i < 3; i++) {
        const uint8_t want = (uint8_t)((i + 1) % 3);
        s_last = -1; tap(REPEAT, KEYS + 40); OK(posted(TD_EVT_UI_REPEAT) && s_with[0] == want);
        s_cfg.repeat = want; ui_set_modes(false, want); run(100);
        OK(green(REPEAT) == (want != REPEAT_OFF) && sees(LV_SYMBOL_LOOP " 1") == (want == REPEAT_ONE));
        shot(want == REPEAT_ALL ? "keys_repeat" : want ? "keys_repeat_one" : "keys_repeat_off");
    }
    s_cfg.repeat = REPEAT_ALL; run(400); OK(green(REPEAT));            /* changed in the settings */
    s_cfg.repeat = REPEAT_OFF; run(400); OK(!green(REPEAT));
}

/* How far the first hub that turns gets in 60 ms, in tenths of a degree; it looks the same after 1200. Anticlockwise: less than 0 */
static lv_obj_t *s_seen[400]; static intptr_t s_was[400]; static int s_objs;
static void collect(lv_obj_t *o)
{
    if (s_objs < 400) { s_seen[s_objs] = o; s_was[s_objs++] = (intptr_t)lv_obj_get_user_data(o); }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) collect(lv_obj_get_child(o, (int32_t)i));
}
static int turns(void)
{
    s_objs = 0; collect(lv_screen_active()); run(60);
    for (int i = 0; i < s_objs; i++) {
        const intptr_t now = (intptr_t)lv_obj_get_user_data(s_seen[i]);
        if (now != s_was[i] && now >= 0 && now < 1200 && s_was[i] >= 0 && s_was[i] < 1200) return ((int)(now - s_was[i]) + 1800) % 1200 - 600;
    }
    return 0;
}

/* the light of a key that is down */
static bool held(int x) { const lv_color_t c = pixel(x, KEYS + 10); return c.red > 200 && c.green > 130; }

/* a short press skips as it is let go, a long one winds until it is, and doesn't skip as well */
static void holding(void)
{
    const td_key_event_t *k = WITH(td_key_event_t);
    static const struct { int x, dir; td_key_t key; } side[] = { { REW, -1, TD_KEY_REW }, { FF, 1, TD_KEY_FF } };
    state(DECK_PLAYING, TD_PLAY_PLAYING); run(300);
    const int plays = turns(); OK(plays < 0);
    for (int i = 0; i < 2; i++) {
        s_last = -1;
        down(side[i].x, KEYS + 30); run(100); OK(quiet());
        up(); OK(posted(TD_EVT_KEY) && k->key == side[i].key);
        s_last = -1;
        down(side[i].x, KEYS + 30); run(450); OK(posted(TD_EVT_WIND) && (int8_t)s_with[0] == side[i].dir);
        s_wind = side[i].dir; run(300);
        OK(steady(held, side[i].x) && green(PLAY)); shot(i ? "keys_wind" : "keys_wind_back");
        const int t = turns(); OK(i ? t < plays - 20 : t > 20 - plays);
        s_last = -1; run(1000); OK(quiet());
        up(); OK(posted(TD_EVT_WIND) && !s_with[0]);
        s_wind = 0; run(200); OK(!amber(side[i].x) && turns() < 0);
        /* a finger that slides off still holds it, until it is lifted */
        down(side[i].x, KEYS + 30); run(450); s_last = -1; drag(side[i].x, 300, 100); OK(quiet()); up(); OK(posted(TD_EVT_WIND) && !s_with[0]);
        /* on a source that can't wind nothing is to be seen: the light is the player's doing, not the finger's */
        down(side[i].x, KEYS + 30); run(700); OK(!held(side[i].x)); up(); s_last = -1;
    }
}

/* the long meter, from -36 to 0 dBFS */
enum { SEGS = 28, LED = 8 + 1 + 9 + 6 };
static int lit(void)
{
    int n = 0;
    for (int i = 0; i < SEGS; i++) { const lv_color_t c = pixel(LED + i * 16, VU + 14); if (c.red > 220) { OK(n == i); n++; } }       /* no gaps */
    return n;
}
static bool goes_green(void) { const lv_color_t c = pixel(LED, VU + 14); return c.green > 200 && c.red < 100; }
static bool goes_yellow(void) { const lv_color_t c = pixel(LED, VU + 14); return c.green > 200 && c.red > 220 && c.blue < 100; }
static void meter(void)
{
    /* green for what plays, yellow for what goes onto a tape, also when it does both */
    s_level = -180;
    state(DECK_PLAYING, TD_PLAY_PLAYING); run(1000); OK(goes_green()); shot("meter_play");
    s_level = 0; run(1000); lv_color_t c = pixel(LED + (SEGS * 24 / 28 - 1) * 16, VU + 14), t = pixel(LED + (SEGS - 1) * 16, VU + 14); shot("meter_play_full");
    OK(goes_green() && c.red < 100 && t.red > 220 && t.green > 200);                         /* green up to there, then yellow */
    s_level = -180; run(2500);
    state(DECK_REC_PAUSED, TD_PLAY_STOPPED); run(300); OK(goes_yellow());
    state(DECK_PLAYING, TD_PLAY_PLAYING); run(300); OK(goes_green()); ui_set_taping(true, false); run(300); OK(goes_yellow()); ui_set_taping(false, false); run(300); OK(goes_green());
    state(DECK_RECORDING, TD_PLAY_STOPPED);
    s_level = -180; run(2500); OK(lit() >= SEGS / 2 - 1 && lit() <= SEGS / 2 + 1);
    s_level = 0; run(1000); OK(lit() == SEGS); shot("meter_full"); t = pixel(LED + (SEGS - 1) * 16, VU + 14); OK(t.red > 220 && t.green < 100);      /* red */
    s_level = -600; run(100); const int falls = lit(); OK(falls < SEGS && falls > 5);
    run(3000); OK(lit() == 0);
    s_level = -60; run(1000); OK(lit() >= SEGS * 5 / 6 - 1 && lit() <= SEGS * 5 / 6 + 1);
}

/* what STOP asks before it opens the library */
static void eject(void)
{
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); OK(ui_deck_visible());
    ui_show_find(); run(500); OK(!ui_deck_visible());
    ui_show_settings(); run(500); OK(!ui_deck_visible());
    ui_show_deck_anim(); run(500); OK(ui_deck_visible());
}

static void microphones(void)
{
    ui_set_speaker(NULL, false);
    s_cfg.rec_source = REC_SRC_MIC; s_cfg.mic_auto = true; s_cfg.mic_level = 5;
    ui_settings_changed();
    state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(5500); shot("mic_auto");
    OK(!sees("AUTO") && sees("MONITOR") && sees("The last 5 s will be on it") && sees("Press PAUSE to start the tape") && steady(red, REC) && steady(amber, PAUSE) && !green(PLAY));
    s_last = -1; tap_text("MONITOR"); OK(posted(TD_EVT_UI_MONITOR));
    /* its volume is beside it; the keys below stay what they are */
    ui_set_monitor(MON_USB); run(300); shot("mic_monitor");
    OK(sees("MONITOR: USB") && sees(LV_SYMBOL_MINUS) && sees(LV_SYMBOL_PLUS) && sees(LV_SYMBOL_PREV) && sees(LV_SYMBOL_NEXT) && !sees("VOL"));
    s_last = -1; tap_text(LV_SYMBOL_PLUS); OK(posted(TD_EVT_KEY) && WITH(td_key_event_t)->key == TD_KEY_VOL_UP);
    ui_set_monitor(MON_OFF); s_last = -1;
    /* its level is set from the top bar only */
    s_last = -1; tap_text("LEVELS"); OK(posted(TD_EVT_UI_LEVELS)); ui_show_levels(); run(300); shot("mic_levels");
    tap(135, 139); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_MIC_AUTO && !setting()->value);
    tap(340, 139); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_MIC_LEVEL && setting()->value > 6);
    tap(300, 500); run(200); OK(quiet()); tap(135, 139); OK(quiet());                          /* beside it: gone */
    s_cfg.mic_auto = false; ui_settings_changed(); s_loud = true; run(400); shot("mic_too_loud");
    OK(sees("TOO LOUD: turn it down") && !sees("The last 5 s"));         /* there is room for one of them */
    run(2000); OK(!sees("TOO LOUD") && sees("The last 5 s"));
    state(DECK_RECORDING, TD_PLAY_STOPPED); run(800); shot("mic_recording");
    OK(sees("RECORDING"));
}

/* a line on the label that is too long rests, then crawls, and the next one starts at its beginning; one that fits stays put */
static uint32_t ink(int y, int h)
{
    uint32_t sum = 0;
    (void)pixel(0, 0);
    for (int j = y; j < y + h; j++) for (int i = 104; i < 360; i++) sum = sum * 31 + s_px[j * s_w + i];
    return sum;
}
static void crawling(void)
{
    td_now_playing_t np = { .title = "A title that goes on and on until nobody can read the end of it any more", .artist = "Band", .id = 7 };
    state(DECK_PLAYING, TD_PLAY_PLAYING);
    ui_set_now_playing(&np); run(500);
    const uint32_t title = ink(138 + EXTRA / 4, 26), artist = ink(174 + EXTRA / 4, 18);
    run(1000); OK(ink(138 + EXTRA / 4, 26) == title);
    run(4000); shot("label_crawls"); OK(ink(138 + EXTRA / 4, 26) != title && ink(174 + EXTRA / 4, 18) == artist);
    np.id = 8; snprintf(np.artist, sizeof np.artist, "A band with so many members that they had to name every one of them");
    snprintf(np.title, sizeof np.title, "Short"); ui_set_now_playing(&np); run(500);
    const uint32_t fits = ink(138 + EXTRA / 4, 26), names = ink(174 + EXTRA / 4, 18);
    run(5000); OK(ink(138 + EXTRA / 4, 26) == fits && ink(174 + EXTRA / 4, 18) != names);
    np.id = 7; snprintf(np.artist, sizeof np.artist, "Band");
    snprintf(np.title, sizeof np.title, "A title that goes on and on until nobody can read the end of it any more"); ui_set_now_playing(&np); run(500);
    OK(ink(138 + EXTRA / 4, 26) == title && ink(174 + EXTRA / 4, 18) == artist);
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(300);
}

/* a tap anywhere on the cassette opens the library, but not while it records */
static void to_library(void)
{
    static const lv_point_t at[] = { { 40, 290 }, { 220, 146 }, { 220, 180 }, { 56, 152 }, { 60, 232 }, { 150, 260 }, { 240, 260 }, { 330, 260 }, { 240, 300 }, { 60, 270 } };
    for (unsigned i = 0; i < sizeof at / sizeof *at; i++) {
        state(DECK_STOPPED, TD_PLAY_STOPPED); run(200); s_last = -1;
        tap(at[i].x, at[i].y + EXTRA / 4);
        OK(posted(TD_EVT_UI_FIND));
    }
    state(DECK_RECORDING, TD_PLAY_STOPPED); run(200); s_last = -1;
    tap(220, 105); OK(quiet());
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(200);
}

/* plugged in it stays on while recording; on battery it goes dark after the set time, and a touch wakes it and does nothing else */
static void dark(void)
{
    td_now_playing_t np = { .title = "One", .artist = "Band", .id = 1 };
    /* as the player tells it for the first song: what it is comes before the state has left SPEAKER_PICK */
    state(DECK_STOPPED, TD_PLAY_STOPPED); state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED);
    ui_set_now_playing(&np); state(DECK_PAUSED, TD_PLAY_WAITING); state(DECK_PLAYING, TD_PLAY_PLAYING); run(500); shot("first_song"); OK(sees("One") && sees("Band") && !sees("Waiting"));
    ui_set_now_playing(&np);
    run(70000); OK(!ui_is_dark());                           /* plugged in and playing: it stays on */
    s_on_battery = true; run(20000); OK(!ui_is_dark());
    run(60000); OK(ui_is_dark());
    /* each new song is seen for 10 s, and only a new one */
    ui_set_now_playing(&np); run(500); OK(ui_is_dark());
    snprintf(np.title, sizeof np.title, "Two"); ui_set_now_playing(&np); run(300); OK(!ui_is_dark() && sees("Two")); shot("dark_new_song");
    run(8500); OK(!ui_is_dark()); run(2500); OK(ui_is_dark());
    snprintf(np.title, sizeof np.title, "Three"); ui_set_now_playing(&np); run(3000); OK(!ui_is_dark());
    tap(600, 200); run(30000); OK(!ui_is_dark()); run(35000); OK(ui_is_dark());      /* touched meanwhile: a minute */
    s_last = -1;
    tap(410, 28); run(300); OK(!ui_is_dark() && quiet());
    s_on_battery = false;
    run(20000);
}

static void sources(void)
{
    s_cfg.voice[s_cfg.rec_source] = true; ui_settings_changed(); state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(300);
    OK(sees("OPUS 32") && !sees("Voice filter")); s_cfg.voice[s_cfg.rec_source] = false;
    s_cfg.rec_source = REC_SRC_BT; ui_settings_changed(); state(DECK_RECORDING, TD_PLAY_STOPPED); run(600); shot("mic_headset");
    OK(!sees("BT mic"));              /* the title bar says it */
    s_cfg.rec_source = REC_SRC_USB; s_cfg.mic_to = MIC_TO_FLAC; s_raw = (wav_fmt_t){ .rate = 96000, .channels = 8, .bits = 24 };
    s_usb = (usb_inputs_t){ .name = "Mono Mic", .channels = 1, .picked = 1 };
    s_cfg.mic_to = MIC_TO_OPUS; s_cfg.output = OUT_BOARD; ui_settings_changed(); state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); shot("top_bar_usb"); OK(sees("OPUS 160"));
    s_cfg.output = OUT_BT; ui_last_speaker("OpenRun Pro 2 by Shokz"); ui_settings_changed(); run(300); shot("top_bar_two_lines");
    { lv_obj_t *l = seen("OpenRun Pro 2 by Shokz", 0, true); OK(l && (lv_obj_get_height(l) > 25 || W > 800) && !strstr(lv_label_get_text(l), "...")); }       /* on two lines, whole */
    OK(lv_obj_get_width(lv_obj_get_parent(seen("OPUS 160", 0, true))) == lv_obj_get_width(lv_obj_get_parent(seen("OpenRun", 0, true))));
    ui_last_speaker("The big old speaker in the garden shed"); ui_settings_changed(); run(300); shot("top_bar_too_long"); OK(sees("...") || W > 800);
    s_cfg.mic_to = MIC_TO_FLAC; s_cfg.output = OUT_BT;
    ui_settings_changed(); state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(5500); shot("mic_usb_flac");
    OK(sees("FLAC") && !sees("24 bit"));
}

static void phones(void)
{
    const td_peer_t p = { .bda = { 1 }, .name = "Somebody's phone with a long name" };
    s_cfg.rec_source = REC_SRC_PHONE; s_cfg.mic_to = MIC_TO_OPUS; ui_settings_changed();
    ui_set_source("My phone"); ui_set_monitor(MON_OFF);
    state(DECK_RECORDING, TD_PLAY_STOPPED); run(5500); shot("phone_recording");
    s_last = -1;
    tap_text("MONITOR"); OK(posted(TD_EVT_UI_MONITOR));
    ui_set_monitor(MON_USB); run(300); OK(sees("MONITOR: USB"));
    ui_set_source(NULL); state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(5500); shot("phone_waiting");
    s_last = -1;
    tap_text("PAIR A NEW PHONE"); OK(posted(TD_EVT_UI_PAIR));
    ui_set_pairing(true); run(300); OK(sees("PAIRING: TAP TO STOP"));

    /* a new one wants in: nothing else can be pressed until that is answered */
    ui_set_pairing(false); ui_ask_phone(&p); run(300); shot("phone_ask");
    s_last = -1;
    tap(410, 28); OK(quiet());
    tap_text("ALLOW"); OK(posted(TD_EVT_UI_PHONE) && WITH(td_answer_t)->yes && WITH(td_answer_t)->bda[0] == 1);
    ui_ask_phone(&p); run(200);
    s_last = -1;
    tap_text("NO"); OK(posted(TD_EVT_UI_PHONE) && !WITH(td_answer_t)->yes);
    ui_ask_phone(&p); run(200); ui_ask_phone(NULL); run(200); OK(!sees("ALLOW"));
}

static void next(void)
{
    uint32_t n = library_count(), *ids = malloc(n * sizeof *ids);
    n = library_queue(ids, n, false, 0, LIB_NONE);
    NEED(n == 8);
    const uint32_t third = ids[3], fourth = ids[4];
    queue_set(ids, n, LIB_NONE);
    td_now_playing_t np = { .title = "Low Tide Radio", .artist = "Seafoam Sister", .album = "Saltwater Tapes", .duration_ms = 180000, .route = "AAC passthrough", .queue_len = n };
    ui_set_speaker("Kitchen Speaker", true);
    state(DECK_PLAYING, TD_PLAY_PLAYING); ui_set_now_playing(&np); run(6000); shot("next_deck");
    OK(sees("NEXT"));
    const uint8_t from = app_settings()->rec_source;
    app_settings()->rec_source = REC_SRC_MIC; ui_set_now_playing(&np); run(400); OK(sees("TYPE II") && sees("TAPE") && sees("PLAYING"));       /* the song's, not what REC would take */
    state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(400); OK(!sees("TYPE II") && sees("MICROPHONES") && sees("REC PAUSED")); shot("type_mic");
    app_settings()->rec_source = from; state(DECK_PLAYING, TD_PLAY_PLAYING); ui_set_now_playing(&np); run(400);
    tap_text("NEXT"); run(400); shot("next_list");
    OK(sees("THIS TAPE"));
    tap_text(library_title(third, LIB_ROOM)); run(400);
    OK(s_jump_at == 3 && s_jump_id == third);
    queue_go(4); run(400); shot("next_middle"); OK(!sees("to come"));                 /* not how many: nobody counts the tape */
    s_jump_at = 99; tap_text(library_title(fourth, LIB_ROOM)); run(200); OK(s_jump_at == 99);        /* the one that plays */
    tap_text(library_title(third, LIB_ROOM)); run(200); OK(s_jump_at == 3 && s_jump_id == third);     /* back to one before it */
    ui_flash("The workbench has finished a job"); run(300); shot("next_flash");
    OK(sees("The workbench has finished a job"));
    run(6000);
    queue_go(n - 1); run(400); shot("next_last");
    OK(sees("The last song") && sees(library_title(third, LIB_ROOM)));            /* those before it are there too */
    tap_text(LV_SYMBOL_CLOSE); run(300);
    OK(!sees("THIS TAPE") && sees("End of the tape") && sees("8 / 8"));
    tap_text("End of the tape"); run(300); OK(sees("THIS TAPE"));
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); OK(!sees("THIS TAPE"));
}

static void inputs(void)
{
    const td_input_change_t *c = WITH(td_input_change_t);
    s_cfg.rec_source = REC_SRC_USB; s_cfg.mic_auto = true;
    s_usb = (usb_inputs_t){ .name = "Scarlett 18i8 USB", .vid = 1, .pid = 2, .channels = 12, .picked = 0x15, .own = 0x0F, .gain = { 12, 24, -6, 0, 0, 50, -20 } };
    ui_settings_changed(); state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(5500); shot("in_deck");
    s_last = -1; OK(!sees("INPUTS")); tap_text("LEVELS"); OK(posted(TD_EVT_UI_LEVELS));
    ui_show_inputs(); run(900); shot("in_opus");
    OK(sees("3 of 12 to Opus in mono"));
    s_cfg.mic_to = MIC_TO_FLAC; s_cfg.usb_khz = 96; s_raw.rate = 96000; ui_inputs_changed(); run(200);
    OK(sees("3 of 12 to FLAC, up to 96 kHz"));
    s_last = -1;
    tap_nth("96 kHz", 1); OK(posted(TD_EVT_UI_SETTING) && setting()->which == TD_SET_USB_KHZ);
    tap(48, 134 + ((UI_UP_H - 136) / 8 - 6) / 2); OK(posted(TD_EVT_UI_INPUT) && c->what == TD_INPUT_PICK && c->value == 0x14);
    tap_text("1-8"); run(600); shot("in_page2"); OK(sees("9-12"));

    /* four that belong together, and the tape runs: which are recorded can't change now, the gain can */
    s_usb = (usb_inputs_t){ .name = "Tetra Mic", .vid = 1, .pid = 2, .channels = 4, .picked = 15, .own = 15, .gain = { 18, 18, 18, 18 }, .linked = true };
    state(DECK_RECORDING, TD_PLAY_STOPPED); ui_inputs_changed(); run(900); shot("in_linked");
    s_last = -1;
    tap(48, 134 + ((UI_UP_H - 136) / 8 - 6) / 2); OK(quiet());
    tap_text("LINK"); OK(posted(TD_EVT_UI_INPUT) && c->what == TD_INPUT_LINK && !c->value);
    tap_text("DECK"); OK(posted(TD_EVT_UI_DECK));
}

/* with the radio on, REC would tape the station: the hours are at its bitrate */
static void station_hours(void)
{
    s_cfg.rec_source = REC_SRC_PHONE; s_cfg.output = OUT_BOARD; s_station.kbps = 320;
    td_now_playing_t np = { .title = "News", .radio = true, .id = LIB_NONE };
    ui_set_now_playing(&np); state(DECK_PLAYING, TD_PLAY_PLAYING); run(300); OK(sees("638 h of blank tape") && sees("This device")); shot("radio_hours");
    /* and the station is the one source there is */
    OK(sees("RADIO") && sees("320 kbps") && !sees("BLUETOOTH")); tap(SOURCE); run(200); shot("radio_source");
    OK(quiet() && sees("Record radio • 320 kbps") && !sees("Microphones") && !sees("Wait for Bluetooth"));
    s_station.kbps = 0; ui_set_now_playing(&np); run(200); OK(sees("Record radio") && !sees("kbps"));       /* another one, that doesn't say */
    tap_text("Record radio"); OK(quiet() && !sees("Record radio"));
    np = (td_now_playing_t){ .title = "One", .id = 1 };
    ui_set_now_playing(&np); state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); OK(!sees("638 h") && sees("BLUETOOTH"));
}

/* a stopped deck keeps the tape that is in it; REC takes a new one */
static void stays_in(void)
{
    lib_track_t t; NEED(library_at(0, &t) && !strcmp(t.title, "Hopp\xC3\xADpolla"));
    s_cfg.rec_source = REC_SRC_PHONE; s_cfg.output = OUT_BOARD; ui_settings_changed();
    ui_set_speaker("", true);
    state(DECK_REC_STANDBY, TD_PLAY_STOPPED); state(DECK_STOPPED, TD_PLAY_STOPPED); run(200); OK(sees("Side A") && sees("PLAY  to a speaker"));
    ui_set_last(t.id, 78000); run(1200); shot("last_after_start");
    OK(sees("Hoppipolla") && !sees("Side A") && sees("PLAY  from 1:18"));
    ui_set_source(NULL); run(200); OK(sees("Hoppipolla"));                          /* a phone that goes doesn't take it out */
    td_now_playing_t np = { .id = t.id, .duration_ms = 200000, .queue_pos = 1, .queue_len = 7 };
    snprintf(np.title, sizeof np.title, "%s", t.title);
    state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED); ui_set_now_playing(&np); state(DECK_PLAYING, TD_PLAY_PLAYING);
    ui_set_play_pos(65000); run(300); OK(sees("1:05 / 3:20") && !sees("PLAY  from"));
    np.duration_ms = 49u * 86400000u; ui_set_now_playing(&np); ui_set_play_pos(np.duration_ms - 1000); run(300); OK(sees("48d 23:59:59\n/ 49d 0:00:00")); shot("deck_49_days");
    np.duration_ms = 200000; ui_set_now_playing(&np); ui_set_play_pos(65000); run(300);
    state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED); run(600); shot("last_after_stop"); OK(sees("Hoppipolla") && sees("PLAY  from 1:05") && sees("2 / 7") && sees("STOPPED"));
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(600); OK(sees("Hoppipolla") && sees("PLAY  from 1:05"));
    ui_set_play_pos(0); run(200); OK(sees("Hoppipolla") && !sees("PLAY  from"));       /* the end of the tape */
    state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(300); OK(!sees("Hoppipolla"));
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); OK(!sees("Hoppipolla") && sees("Side A"));
    /* the radio: the station stays, not its song */
    td_now_playing_t on = { .id = LIB_NONE, .queue_len = 1, .radio = true, .title = "Roads", .artist = "Portishead", .album = "Radio Paradise" };
    state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED); ui_set_now_playing(&on); state(DECK_PLAYING, TD_PLAY_PLAYING); run(300); OK(sees("Roads") && sees("PLAYING"));
    state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED); run(300); OK(sees("Radio Paradise") && !sees("Roads") && sees("PLAY  the radio") && sees("STOPPED"));
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); shot("last_station"); OK(sees("Radio Paradise") && sees("PLAY  the radio"));
    ui_library_changed(); run(200); OK(sees("Radio Paradise"));
    state(DECK_REC_STANDBY, TD_PLAY_STOPPED); run(300); state(DECK_STOPPED, TD_PLAY_STOPPED); run(300); OK(!sees("Radio Paradise") && sees("Side A"));
    ui_set_last_station("KFJC", 897); run(300); OK(sees("KFJC") && sees("89.7 FM") && sees("PLAY  the radio"));
    ui_set_last(t.id, 78000); run(300); OK(sees("Hoppipolla") && !sees("KFJC") && sees("PLAY  from 1:18"));
    ui_set_last(LIB_NONE - 5, 78000); run(300); OK(sees("Side A") && !sees("PLAY  from"));      /* a song that is gone */
}

/* a stopped deck shows the song that is on in the room as its tape, and its words in time with it; then the tape that is in again */
static void in_the_room(void)
{
    lib_track_t t, n; NEED(library_at(0, &t) && library_at(1, &n));
    ui_set_last(t.id, 78000); run(300); OK(sees("Hoppipolla") && !sees("LYRICS") && sees("PLAY  from 1:18"));
    ui_heard("Heard nearby: that"); ui_set_nearby(n.title, n.artist, n.id); run(300); shot("near_tape");
    OK(sees(n.title) && !sees("Hoppipolla") && sees("NEARBY") && !sees("PLAY  from") && !sees("LYRICS"));
    /* its words, once it is known where in it: at 9 s, and 3 s later the next line */
    lyrics_t l; NEED(lyrics_parse(strdup("[00:01.00]The first line\n[00:11.00]The second line\n[00:30.00]The third line\n"), &l));
    ui_set_heard_words(&l, FIND_CANT, 9000); run(300); OK(sees("LYRICS") && sees("RADIO") && !sees("The first line")); shot("near_button");
    tap_text("LYRICS"); run(500); OK(sees("The first line")); shot("near_words");
    run(3000); shot("near_words_later");
    /* in a window by themselves, over the library: nothing under it changes, and it goes with its X or when the song is over */
    ui_show_find(); run(700); lv_obj_t *const under = lv_screen_active();
    for (int i = 0; i < 2; i++) {
        lyrics_t r; NEED(lyrics_parse(strdup("[00:01.00]One in the room\n[00:11.00]Two in the room\n[00:20.00]Three in the room\n"), &r));
        ui_pop_words(&r, "Paper Lanterns", "Juniper Heights", 9000, true); run(300); OK(sees("One in the room") && sees("Paper Lanterns") && sees("Juniper Heights") && lv_screen_active() == under); shot("near_window"); run(2500); shot("near_window_later");
        { extern int s_ear; s_ear = 1; if (i) ui_pop_words_over(); else tap(UI_UP_W - 30, s_h - 52 - 224 + 17); run(300); OK(s_ear == i); s_ear = 0; }       /* by hand: the ear stops, too */
        OK(!sees("in the room") && !sees("Paper Lanterns") && lv_screen_active() == under && sees("FILTER"));
    }
    { lyrics_t r; NEED(lyrics_parse(strdup("[00:01.00]One in the room\n"), &r)); ui_pop_words(&r, "Paper Lanterns", "", 9000, false); run(300); OK(!sees("in the room")); }      /* closed by hand it stays closed */
    ui_show_deck_anim(); run(700);
    /* another song at once: not with the words of the one before */
    ui_set_nearby(t.title, t.artist, t.id); run(300); OK(sees("Hoppipolla") && !sees("The second line") && !sees("LYRICS"));
    ui_set_heard_words(NULL, FIND_CAN, 1000); run(200); OK(sees("FIND LYRICS")); s_last = -1; tap_text("FIND LYRICS"); OK(posted(TD_EVT_UI_FIND_WORDS) && *WITH(uint32_t) == t.id);
    ui_set_find(FIND_BUSY); run(200); OK(sees("SEARCHING"));
    /* its cover, with and without the lyrics beside it */
    ui_set_find_art(FIND_CAN); ui_set_find(FIND_CAN); run(200); shot("near_both"); OK(sees("FIND ART") && sees("FIND LYRICS") && sees("RADIO"));
    s_last = -1; tap_text("FIND ART"); OK(posted(TD_EVT_UI_FIND_ART) && *WITH(uint32_t) == t.id);
    ui_set_find_art(FIND_BUSY); run(200); OK(sees("LOOKING")); ui_set_find_art(FIND_CANT); run(200); OK(!sees("FIND ART") && sees("RADIO"));
    ui_set_nearby(n.title, n.artist, n.id); ui_set_find_art(FIND_CAN); run(200); shot("near_art"); OK(sees("FIND ART") && sees("RADIO") && !sees("LYRICS"));
    ui_heard(NULL); ui_set_nearby(NULL, "", LIB_NONE); run(300); shot("near_over"); OK(sees("Hoppipolla") && !sees("NEARBY") && !sees("LYRICS") && sees("PLAY  from 1:18"));
    /* the stopped tape's own song: the same two searches, beside RADIO; with neither RADIO has the row again */
    OK(sees("RADIO") && !sees("FIND ART") && !sees("FIND LYRICS"));
    ui_set_find(FIND_CAN); ui_set_find_art(FIND_CAN); run(200); shot("rest_both"); OK(sees("FIND ART") && sees("FIND LYRICS") && sees("RADIO") && sees("PLAY  from 1:18"));
    s_last = -1; tap_text("FIND ART"); OK(posted(TD_EVT_UI_FIND_ART) && *WITH(uint32_t) == t.id);
    s_last = -1; tap_text("FIND LYRICS"); OK(posted(TD_EVT_UI_FIND_WORDS) && *WITH(uint32_t) == t.id);
    ui_set_find(FIND_BUSY); ui_set_find_art(FIND_BUSY); run(200); OK(sees("SEARCHING") && sees("LOOKING"));
    ui_set_find_art(FIND_CANT); ui_set_find(FIND_CAN); run(200); shot("rest_words"); OK(!sees("FIND ART") && sees("FIND LYRICS") && sees("RADIO"));
    /* plain words are there already: none are shown, timed ones are looked for */
    { lyrics_t p; NEED(lyrics_parse(strdup("Plain words\n"), &p)); ui_set_lyrics(&p, FIND_CAN); ui_show_lyrics(); run(200); }
    OK(!sees("Plain words") && sees("FIND LYRICS")); s_last = -1; tap_text("FIND LYRICS"); OK(posted(TD_EVT_UI_FIND_WORDS));
    ui_set_lyrics(NULL, FIND_CANT); run(200); OK(sees("RADIO") && !sees("FIND LYRICS"));
    /* a station comes back, too. PLAY goes on with the tape that is in, REC takes a new one */
    ui_set_last_station("KFJC", 897); ui_set_nearby(n.title, n.artist, n.id); run(200); OK(!sees("KFJC") && sees(n.title));
    ui_set_nearby(NULL, "", LIB_NONE); run(200); OK(sees("KFJC") && sees("89.7 FM"));
    ui_set_last(t.id, 78000); ui_set_nearby(n.title, n.artist, n.id); ui_heard(NULL); run(300); OK(sees(n.title) && sees("PLAY  from 1:18"));
    td_now_playing_t np = { .id = t.id, .duration_ms = 200000 }; snprintf(np.title, sizeof np.title, "%s", t.title);
    state(DECK_SPEAKER_PICK, TD_PLAY_STOPPED); state(DECK_PLAYING, TD_PLAY_PLAYING); run(200); OK(sees("Hoppipolla") && !sees(n.title) && !sees("NEARBY"));
    ui_set_now_playing(&np); ui_set_nearby(NULL, "", LIB_NONE); run(200); OK(sees("Hoppipolla"));
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(200); OK(sees("Hoppipolla") && !sees("KFJC"));
    ui_set_last(t.id, 0); ui_set_nearby(n.title, n.artist, n.id); run(100); state(DECK_REC_STANDBY, TD_PLAY_STOPPED); ui_set_nearby(NULL, "", LIB_NONE); run(200); OK(!sees(n.title) && !sees("Hoppipolla"));
    state(DECK_STOPPED, TD_PLAY_STOPPED); run(200); OK(sees("Side A"));
}

/* two pictures for the README */
static void picture(void)
{
    lib_track_t n; NEED(library_at(1, &n));
    char p[600], msg[300];
    snprintf(p, sizeof p, "%s/sunset.jpg", getenv("COVERS"));
    FILE *f = fopen(p, "rb"); NEED(f); fseek(f, 0, SEEK_END); const size_t len = (size_t)ftell(f); rewind(f);
    uint8_t *jpeg = malloc(len); NEED(fread(jpeg, 1, len, f) == len); fclose(f);
    snprintf(msg, sizeof msg, "Heard nearby: %s by %s", n.title, n.artist);
    ui_heard(msg); ui_set_nearby(n.title, n.artist, n.id); ui_set_art(jpeg, len);
    lyrics_t l; NEED(lyrics_parse(strdup("[00:52.00]Headlights on the water\n[00:58.00]Somebody left the dial between two towns\n[01:04.00]And the static sings along\n[01:10.00]Turn it up, turn it up\n[01:16.00]We are almost home\n"), &l));
    ui_set_heard_words(&l, FIND_CANT, 64500); ui_show_lyrics(); tap_text("LYRICS"); run(1500); shot("readme_nearby");
    tap_text("LYRICS"); run(1500); shot("readme_nearby_words");
    tap_text("LYRICS"); ui_heard(NULL); ui_set_nearby(NULL, "", LIB_NONE); run(300); OK(!sees("NEARBY"));
}

/* The screens lie around the deck, and each change slides by that: the new one comes in from its side. Halfway through,
 * where it is says where it came from: sx, sy are -1, 0, 1 for left or above, in place, right or below */
static bool from_side(int sx, int sy)
{
    run(100);
    const lv_obj_t *n = lv_screen_active();
    const int32_t x = lv_obj_get_x(n), y = lv_obj_get_y(n);
    const bool ok = (sx < 0 ? x < 0 : sx > 0 ? x > 0 : !x) && (sy < 0 ? y < 0 : sy > 0 ? y > 0 : !y);
    run(500);
    return ok && !lv_obj_get_x(lv_screen_active()) && !lv_obj_get_y(lv_screen_active());
}
static void the_map(void)
{
    state(DECK_STOPPED, TD_PLAY_STOPPED);
    ui_show_deck_anim(); run(500);
    ui_show_find();      OK(from_side(0, 1));       /* the search: below */
    ui_show_history();   OK(from_side(1, -1));      /* history, right of the deck: across the corner */
    ui_show_find();      OK(from_side(-1, 1));      /* and back the same way */
    ui_show_deck_anim(); OK(from_side(0, -1));
    ui_show_history();   OK(from_side(1, 0));
    ui_show_deck_anim(); OK(from_side(-1, 0));
    ui_show_settings();  OK(from_side(-1, 0));      /* settings: left */
    ui_show_history();   OK(from_side(1, 0));       /* past the deck */
    ui_show_settings();  OK(from_side(-1, 0));
    ui_show_workbench(); OK(from_side(-1, 0));      /* the workbench: left of settings */
    ui_show_deck_anim(); OK(from_side(1, 0));
    ui_show_inputs();    OK(from_side(-1, -1) && s_w == UI_UP_W);          /* the levels: above and left */
    ui_show_find();      OK(from_side(1, 1));
    ui_show_deck_anim(); OK(from_side(0, -1));
}

int main(void)
{
    start();
    keys();
    heard();
    speaker();
    source();
    key_lights(); repeat_key();
    holding();
    meter();
    eject();
    microphones();
    to_library();
    crawling();
    dark();
    sources();
    phones();
    next();
    inputs();
    station_hours();
    stays_in();
    in_the_room();
    picture();
    the_map();
    return done("deck");
}
