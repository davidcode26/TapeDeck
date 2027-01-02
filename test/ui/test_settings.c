/* The settings, the devices the deck knows, and Wi-Fi with its passwords. */
#include "pages.h"
#include "ui/ui_width.h"
#include "ui/ui_about.h"

static const td_wifi_req_t *wifi(void) { return WITH(td_wifi_req_t); }

/* brings a row of the settings to where a finger can get at it */
static bool row(const char *text)
{
    lv_obj_t *list = lv_obj_get_child(lv_screen_active(), 1);
    for (int y = 0; y < 3000; y += 80) {
        lv_obj_scroll_to_y(list, y, LV_ANIM_OFF); run(50);
        if (!sees(text)) continue;
        lv_obj_scroll_to_y(list, y + 80, LV_ANIM_OFF); run(50);        /* its second line may still be below the edge: whether it is depends on the screen's size */
        if (!sees(text)) { lv_obj_scroll_to_y(list, y, LV_ANIM_OFF); run(50); }
        return true;
    }
    return false;
}

static void settings(void)
{
    const td_setting_change_t *c = WITH(td_setting_change_t);
    ui_show_settings(); run(400); shot("set_top");
    s_last = -1;
    tap_text("WORKBENCH"); OK(posted(TD_EVT_UI_WORKBENCH));
    OK(!sees("Deck sounds"));

    OK(row("Keep the server songs I play")); shot("set_keep");
    s_last = -1;
    tap_text("Keep the server songs I play"); OK(posted(TD_EVT_UI_SETTING) && c->which == TD_SET_KEEP_SERVED && c->value == 1);

    OK(row("Only my group can play my songs")); s_last = -1;                 /* it is at first, so a tap turns it off */
    tap_text("Only my group can play my songs"); OK(posted(TD_EVT_UI_SETTING) && c->which == TD_SET_GROUP_ONLY && c->value == 0);

    /* the history isn't gone by one tap */
    ui_settings_info("1204 songs in the library\nThe music takes 5.8 GB\n58.0 GB free of 64.0 GB", "Tape Deck 0.1 on the Waveshare board\nMade with ESP-IDF 6.1.1"); OK(row("REBUILD")); shot("set_end");
    OK(row("Erase")); shot("set_history");
    s_last = -1;
    tap_text("Erase"); OK(quiet()); shot("set_erase");
    tap_text("KEEP IT"); OK(quiet());
    tap_text("Erase"); tap_text("ERASE"); OK(posted(TD_EVT_UI_CLEAR_HISTORY));
}

static void zone(void)
{
    const char *id = (const char *)WITH(char);
    s_picked = NULL; s_greenwich = false; ui_settings_changed(); OK(row("Time zone") && sees("Pick one"));
    tap_text("Time zone"); run(300); OK(sees("American Samoa") && sees("UTC -11") && sees("None")); shot("zone_first");
    s_last = -1; tap_text("BACK"); run(300); OK(quiet() && !sees("Hawaii"));
    s_greenwich = true; s_picked = zone_find("America/Chicago"); ui_settings_changed(); run(100); OK(sees("US Central")); shot("zone_row");
    OK(lv_obj_get_height(seen("Wed Nov 25 2026", 0, true)) < 45);        /* the longest date on one line */
    tap_text("Time zone"); run(300); OK(sees("Chicago, Dallas") && sees("10:26 PM") && sees("11:26 PM")); shot("zone");
    s_last = -1; tap_text("New York"); run(300); OK(posted(TD_EVT_UI_ZONE) && !strcmp(id, "America/New_York") && !sees("Mexico City"));
    tap_text("Time zone"); run(300); lv_obj_scroll_to_y(lv_obj_get_child(lv_obj_get_child(lv_screen_active(), -1), 2), 0, LV_ANIM_OFF); run(100); s_last = -1; tap_text("Daylight saving is set by hand"); run(300); OK(posted(TD_EVT_UI_ZONE) && !id[0]);
}

static void firmware(void)
{
    ui_settings_info(NULL, "Tape Deck 2026-12-22 20:15 f36dfe3\nESP-IDF 6.1.1, built Dec 22 2026 20:19:01\nOpen-source codecs: Espressif esp_audio_codec, LVGL. Record off the radio.");
    OK(row("CHECK FOR UPDATE")); lv_obj_scroll_to_y(lv_obj_get_child(lv_screen_active(), 1), 3000, LV_ANIM_OFF); run(200); shot("up_idle");
    s_last = -1; s_net_saved = false;
    tap_text("CHECK FOR UPDATE"); run(300); OK(quiet() && sees("WI-FI")); tap_text("BACK"); run(300); s_net_saved = true;                  /* no network yet: there first */
    s_net = (net_info_t){ .state = NET_IDLE, .mode = NET_ALLOW, .n = 1, .net = { { "Juniper", -48, NET_LOCKED, 1, true, true } } };
    tap_text("CHECK FOR UPDATE"); OK(posted(TD_EVT_UI_UPDATE) && !*WITH(bool));
    s_up.state = UP_CHECKING; ui_update_changed(NULL); run(200); OK(sees("CHECKING")); s_last = -1; tap_text("CHECKING"); OK(quiet());
    s_up.state = UP_NEWEST; ui_update_changed(NULL); run(200); OK(sees("This is the newest")); shot("up_newest");
    s_up.state = UP_FAILED; s_up.trouble = UP_FLASH; ui_update_changed(NULL); run(200); OK(sees("Couldn't store it")); shot("up_failed");
    s_up = (up_info_t){ .state = UP_THERE, .version = "2026-12-24 09:30 ab12cd3" }; ui_update_changed(NULL); run(200); shot("up_there");
    OK(sees("2026-12-24 09:30") && sees("2026-12-22 20:15")); s_last = -1; tap_text("NOT NOW"); OK(quiet() && !sees("INSTALL"));
    s_up.again = true; ui_update_changed(NULL); run(200); OK(sees("didn't start last time")); s_last = -1; tap_text("INSTALL"); OK(posted(TD_EVT_UI_UPDATE) && *WITH(bool));
    ui_update_changed("Stop the deck first, then try again"); run(200); OK(sees("Stop the deck first") && !sees("INSTALL")); shot("up_busy");
    s_up.state = UP_INSTALLING; s_up.permille = 437; ui_update_changed(NULL); run(200); OK(sees("Installing: 43 %") && !sees("INSTALL") && !sees("NOT NOW")); shot("up_installing");
    s_last = -1; tap(60, 24); OK(quiet());                          /* there is no way out of it */
    s_up.state = UP_READY; ui_update_changed(NULL); run(200); OK(sees("Restarting"));
    s_up = (up_info_t){ 0 }; ui_update_changed(NULL); run(200); OK(!sees("Restarting")); s_net = (net_info_t){ 0 }; s_net_saved = false;
}

static void devices(void)
{
    s_known[0] = (known_t){ { 1 }, KNOWN_PHONE, "Living room phone" };
    s_known[1] = (known_t){ { 2 }, KNOWN_SPEAKER, "Kitchen Speaker" };
    s_known[2] = (known_t){ { 3 }, KNOWN_SPEAKER, "" };
    s_nknown = 3;
    OK(row("Phones and speakers"));
    tap_text("Phones and speakers"); run(300); shot("dev_list");
    OK(sees("Living room phone") && sees("Kitchen Speaker") && sees("A speaker"));
    s_last = -1;
    tap_nth("FORGET", 0); OK(quiet() && sees("SURE?"));
    tap_text("SURE?"); OK(posted(TD_EVT_UI_FORGET) && s_with[0] == 1);
    s_nknown = 0; ui_devices_changed(); run(200); shot("dev_none");
    OK(sees("None yet"));
    tap_text("BACK");
}

/* what it says about the network it is on, and the Wi-Fi's switch */
static void network(void)
{
    const int was = s_group.state;
    s_group.state = GROUP_BUSY;
    s_net = (net_info_t){ .state = NET_IDLE, .mode = NET_ALLOW }; ui_net_changed(); OK(row("NETWORK") && row("ALWAYS")); OK(sees("Inactive")); shot("set_net_none");
    s_net = (net_info_t){ .state = NET_ONLINE, .mode = NET_ALLOW, .ssid = "Juniper", .ip = "192.168.1.42" }; ui_net_changed(); run(200); shot("set_net_wifi");
    OK(sees("WiFi: Juniper") && sees("192.168.1.42") && sees("deck-3f2a.local") && !sees("Inactive"));
    s_net = (net_info_t){ .state = NET_ONLINE, .mode = NET_ALWAYS, .own = true, .ssid = "Tape Deck", .ip = "192.168.4.1" }; ui_net_changed(); run(200); OK(sees("WiFi AP: Tape Deck") && sees("192.168.4.1"));
    s_net = (net_info_t){ .state = NET_ONLINE, .mode = NET_ALWAYS, .wired = true, .ip = "192.168.1.77" }; ui_net_changed(); run(200); OK(sees("Ethernet") && sees("192.168.1.77")); shot("set_net_cable");
    s_net.state = NET_LOOKING; s_net.ip[0] = 0; ui_net_changed(); run(200); OK(sees("Inactive: the cable gives no address yet"));
    s_last = -1; tap_text("PROHIBIT"); OK(posted(TD_EVT_UI_WIFI) && wifi()->what == TD_WIFI_PROHIBIT);
    s_last = -1; tap_text("ALWAYS"); OK(posted(TD_EVT_UI_WIFI) && wifi()->what == TD_WIFI_ALWAYS);
    s_group.state = GROUP_NONE; ui_net_changed(); s_net = (net_info_t){ .state = NET_ONLINE, .mode = NET_ALLOW, .ssid = "Juniper", .ip = "192.168.1.42" }; ui_net_changed(); run(200); OK(sees("No Bonjour name"));
    s_group.state = was; s_net = (net_info_t){ 0 }; ui_net_changed(); run(100);
}

static void networks(void)
{
    static const net_t k[] = {
        { "Juniper", -48, NET_LOCKED, 1, true, true }, { "Phone", -66, NET_LOCKED, 6, true, true }, { "Library guests", -55, NET_OPEN, 6, false, true },
        { "A very long network name, 32 let", -63, NET_LOCKED, 11, false, true }, { "Company", -70, NET_CANT, 11, false, true },
        { "Björk 5", -80, NET_LOCKED, 6, false, true }, { "Upstairs", -85, NET_LOCKED, 13, false, true }, { "Cabin", -127, NET_LOCKED, 0, true, false } };
    OK(!net_wanted().need && !net_wanted().look);
    network();
    OK(row("Wi-Fi"));
    tap_text("Wi-Fi"); run(300);
    shot("wifi_off");
    NEED(net_wanted().look);
    s_last = -1;
    tap_text("ALWAYS"); OK(posted(TD_EVT_UI_WIFI) && wifi()->what == TD_WIFI_ALWAYS); s_last = -1; tap_text("PROHIBIT"); OK(posted(TD_EVT_UI_WIFI) && wifi()->what == TD_WIFI_PROHIBIT);
    s_last = -1; tap_text("ALLOW"); OK(posted(TD_EVT_UI_WIFI) && wifi()->what == TD_WIFI_ALLOW);
    s_net = (net_info_t){ .state = NET_LOOKING, .mode = NET_ALLOW }; ui_net_changed(); run(200); OK(sees("Looking for networks"));
    s_net.state = NET_IDLE; memcpy(s_net.net, k, sizeof k); s_net.n = 8; ui_net_changed(); run(200); shot("wifi_list");
    tap_text("Juniper"); OK(posted(TD_EVT_UI_WIFI) && wifi()->what == TD_WIFI_JOIN && !strcmp(wifi()->ssid, "Juniper") && !wifi()->pass[0]);
    s_net.state = NET_JOINING; strcpy(s_net.ssid, "Juniper"); ui_net_changed(); run(200); OK(sees("Joining Juniper"));
    s_zone = true; s_net.state = NET_ONLINE; strcpy(s_net.ip, "192.168.1.42"); ui_net_changed(); run(200); shot("wifi_online");
    OK(sees("Connected to Juniper") && sees("192.168.1.42"));
    {                                                               /* a network cable goes in: no list, no dial; and out again */
        const net_info_t before = s_net;
        s_net.wired = true; s_net.ssid[0] = 0; s_net.ip[0] = 0; s_net.state = NET_LOOKING; ui_net_changed(); run(200); OK(sees("The network cable is in") && sees("no address there yet") && !sees("Juniper"));
        s_net.state = NET_ONLINE; strcpy(s_net.ip, "192.168.1.77"); ui_net_changed(); run(200); shot("wifi_cable"); OK(sees("Connected by cable") && sees("192.168.1.77") && !sees("Juniper"));
        s_net = before; ui_net_changed(); run(200); OK(sees("Connected to Juniper") && sees("Company"));
        s_net.mode = NET_ALWAYS; ui_net_changed(); run(200); shot("wifi_always"); OK(sees("It stays connected"));
        s_net.own = true; strcpy(s_net.ssid, "Tape Deck"); strcpy(s_net.ip, "192.168.4.1"); ui_net_changed(); run(200); shot("wifi_own"); OK(sees("makes the network itself"));
        s_net = before; ui_net_changed(); run(200);
    }
    s_last = -1;
    tap_text("Company"); OK(quiet() && !ui_name_open());             /* we can't use that one */
    run(1300); OK(net_wanted().look);                                /* online, but nobody had picked it: the page stays */
}

/* the one the user picked is joined: the page closes by itself, and lets go of the network */
static void picked(void)
{
    s_net.state = NET_JOINING; s_net.asked = true; ui_net_changed(); run(600);
    s_net.state = NET_ONLINE; s_net.asked = false; ui_net_changed(); run(600); shot("wifi_joined");
    OK(net_wanted().look);
    run(1200); OK(!net_wanted().need);
    ui_wifi_open(lv_screen_active(), false); run(300); OK(net_wanted().look);
}

static void passwords(void)
{
    s_last = -1;
    tap_nth("FORGET", 1); OK(quiet());
    tap_text("SURE?"); OK(posted(TD_EVT_UI_WIFI) && wifi()->what == TD_WIFI_FORGET && !strcmp(wifi()->ssid, "Phone"));

    tap_text("A very long network name"); run(200); shot("pass_empty");
    OK(ui_name_open());
    s_last = -1;
    tap_text("JOIN"); OK(quiet() && ui_name_open() && sees("8 characters or more"));
    const int y = UI_UP_H - UI_UP_KEYS;
    for (int i = 0; i < 8; i++) tap(70 + 42 * i, y + 80);        /* letters of the second row */
    tap_text("SHOW"); shot("pass_shown");
    tap(24, y + 30); run(300); shot("pass_signs");                      /* the other half of the keyboard */
    tap(448, y + 92); tap(454, y + 148); tap(24, y + 210); tap(66, y + 210); run(200); shot("pass_all_signs");
    tap_text("JOIN");
    OK(posted(TD_EVT_UI_WIFI) && wifi()->what == TD_WIFI_JOIN && !strcmp(wifi()->ssid, "A very long network name, 32 let") && !wifi()->hidden);
    const char *p = wifi()->pass;
    OK(strlen(p) == 11 && strchr(p, '^') && strchr(p, '~') && strchr(p, '`') && strchr(p, '|'));

    s_net.state = NET_IDLE; s_net.trouble = NET_WRONG_PASSWORD; strcpy(s_net.trouble_with, "Upstairs"); ui_net_changed(); run(200); shot("wifi_wrong");
    for (int i = 0; i < 2; i++) { down(240, UI_UP_H - 30); drag(240, 230, 400); up(); run(700); }
    shot("wifi_end");
    tap_text("Another network"); run(300); shot("pass_hidden");
    OK(ui_name_open() && sees("ANOTHER NETWORK"));
    tap_text("CANCEL");
    ui_name_song(library_find_song("The Dial Tones", "Midnight Static")); run(300);      /* the same keyboard, for a name again */
    if (ui_name_open()) { OK(sees("NAME THIS RECORDING")); tap_text("CANCEL"); }
    tap_text("BACK"); OK(!net_wanted().need && !net_wanted().look);
}

/* the apps' own page: the boards have no button for it */
static int s_opened;
static void opened(void) { s_opened++; }
static int s_guided;
static void guided(void) { s_guided++; }
static void about(void)
{
    OK(!sees("ABOUT"));
    for (int i = 0; i < 2; i++) ui_about_open(lv_screen_active(), opened, guided);         /* asked for twice, there once */
    run(300); shot("about");
    OK(sees("cassette deck does") && sees("open source") && !sees("tests the firmware"));
    tap_text("HOW TO USE IT"); OK(s_guided == 1 && !s_opened);
    tap_text(ABOUT_PAGE); OK(s_opened == 1);
    lv_obj_t *page = lv_obj_get_parent(seen(ABOUT_PAGE, 0, false));                 /* the licenses, further down */
    while (!lv_obj_is_scrollable(page)) page = lv_obj_get_parent(page);
    bool lvgl = false, qr = false, font = false, ofl = false, whole = false, end = false, board = false;
    for (int i = 0; i < 80 && lv_obj_get_scroll_bottom(page) > 0; i++) {
        down(240, UI_UP_H - 60); drag(240, UI_UP_H - 460, 300); run(200); up(); run(50);           /* with a finger */
        if (i == 1) shot("licenses");
        lvgl |= sees("LVGL Kft"); qr |= sees("Nayuki"); font |= sees("Montserrat Project Authors"); ofl |= sees("SIL OPEN FONT LICENSE"); board |= sees("Bluedroid");
        whole |= sees("to do so, subject to the following conditions:"); end |= sees("OTHER DEALINGS IN THE FONT SOFTWARE");
    }
    OK(lvgl && qr && font && ofl && whole && end && !board && lv_obj_get_scroll_bottom(page) <= 0); run(1000); shot("licenses_end");
    tap_text("BACK"); run(300); OK(!sees("open source"));
    ui_about_open(lv_screen_active(), opened, NULL); run(300); OK(sees("open source") && !sees("HOW TO USE IT")); tap_text("BACK"); run(300); OK(!sees("open source"));
}

/* the Tape Deck group: none, alone in one, with others */
static void group(void)
{
    const char *said = (const char *)WITH(char);
    ui_settings_changed(); OK(row("Tape Deck group") && sees("Off"));
    tap_text("Tape Deck group"); run(300); shot("group_none"); OK(sees("START A GROUP") && !sees("SYNC NOW"));
    s_last = -1; tap_text("START A GROUP"); OK(posted(TD_EVT_UI_GROUP) && !said[0]);
    tap_text("SCAN ITS QR CODE"); OK(s_scanned);
    tap_text("JOIN WITH A CODE"); run(300); shot("group_join"); OK(sees("JOIN A GROUP")); tap_text("CANCEL"); run(300);
    s_group = (group_info_t){ .state = GROUP_ALONE, .code = "K7QM-2XFP-9DTR-HW4C", .me = "mac-07de", .ago_s = UINT32_MAX };
    ui_group_news(); run(200); shot("group_alone"); OK(sees("K7QM-2XFP-9DTR-HW4C") && !sees("START A GROUP") && sees("None of the others"));
    s_group.state = GROUP_FINE; s_group.n = 2; s_group.ago_s = 20; strcpy(s_group.name[0], "iphone-91bc"); strcpy(s_group.name[1], "mac-1111");
    s_group.music = 4540; s_net = (net_info_t){ .state = NET_ONLINE, .mode = NET_ALLOW, .ip = "192.168.1.23" };
    ui_group_news(); run(200); shot("group"); OK(sees("Only this group can play its songs") && !sees("password"));
    strcpy(s_group.pass, "abcdefgh23456789"); ui_group_news(); run(200); shot("group_open"); OK(sees("http://192.168.1.23:4540, user tapedeck, password abcdefgh23456789") && sees("iPhone (91bc), Mac (1111)") && sees("Up to date"));
    s_group.waits = 1; snprintf(s_group.waits_name, sizeof s_group.waits_name, "deck-3f2a"); ui_group_news(); run(200); shot("group_unsent"); OK(sees("Tape Deck (3f2a) doesn't have the newest yet")); s_group.waits = 0;
    /* an app: adds a board, and has one make a Wi-Fi */
    tap_text("ADD A BOARD"); run(300); shot("group_add"); OK(s_near_look && sees("PAIR WITH A QR CODE. Then")); s_scanned = false; tap_text("SCAN ITS QR CODE"); OK(s_scanned);
    s_add = NEAR_JOINING; ui_group_news(); run(200); OK(sees("Giving the board") && !sees("SCAN ITS QR CODE"));
    s_add = NEAR_FAILED; ui_group_news(); run(200); shot("group_add_failed"); OK(sees("That didn't work"));
    s_add = NEAR_JOINED; ui_group_news(); run(200); OK(sees("Done: the board"));
    tap_text("USE A BOARD'S OWN WI-FI"); OK(s_near_ask == WAKE_MAKE && sees("Asking a board"));
    s_near_then(false); ui_group_news(); run(200); OK(sees("No board of the group is near"));
    tap_text("USE A BOARD'S OWN WI-FI"); s_near_then(true); ui_group_news(); run(200); shot("group_add_wifi"); OK(sees("Password abcd-efgh-ijkm"));
    tap_text("BACK"); run(300); OK(!s_near_look && sees("SYNC NOW")); s_add = NEAR_OFF;
    /* a board: its page is made anew */
    tap_text("BACK"); run(300); s_board = true; tap_text("Tape Deck group"); run(300); shot("group_board"); OK(!sees("ADD A BOARD"));
    s_naps = true; s_group.state = GROUP_NO_WIFI; ui_group_news(); run(200); shot("group_naps"); OK(sees("to save the battery")); s_naps = false; s_group.state = GROUP_FINE;
    tap_text("WI-FI"); run(300); shot("group_wifi_none"); OK(sees("Not on a Wi-Fi") && !sees("SHOW ITS QR CODE"));
    s_qr = true; ui_group_news(); run(200); OK(sees("On Juniper")); tap_text("SHOW ITS QR CODE"); run(200); shot("group_wifi_qr");
    tap_text("MAKE ITS OWN WI-FI"); run(200); shot("group_wifi_own"); OK(s_own && sees("Password abcd-efgh-ijkm") && !sees("SHOW ITS QR CODE"));
    tap_text("TURN ITS WI-FI OFF"); OK(!s_own); s_qr = false; tap_text("BACK"); run(300);
    s_group.state = GROUP_NONE; ui_group_news(); run(200); tap_text("PAIR WITH A QR CODE"); run(300); shot("group_pair"); OK(s_pair_s == 118 && sees("1:58 left"));
    s_pair_s = 0; ui_group_news(); run(200); OK(sees("Nobody has added this one")); tap_text("TRY AGAIN"); OK(s_pair_s == 118);
    s_group.state = GROUP_FINE; ui_group_news(); run(200); OK(sees("Done: this one"));
    tap_text("BACK"); run(300); OK(!s_pair_s); tap_text("BACK"); run(300); s_board = false; tap_text("Tape Deck group"); run(300);
    s_last = -1; tap_text("SYNC NOW"); OK(posted(TD_EVT_UI_GROUP) && !strcmp(said, "!"));
    s_last = -1; tap_text("LEAVE THE GROUP"); run(100); OK(quiet() && sees("REALLY LEAVE?"));
    tap_text("REALLY LEAVE?"); OK(posted(TD_EVT_UI_GROUP) && !strcmp(said, "-"));
    s_group = (group_info_t){ 0 }; s_net = (net_info_t){ 0 };
    ui_group_news(); run(100); OK(sees("START A GROUP")); tap_text("BACK"); run(300); OK(!sees("START A GROUP"));
}

int main(void)
{
    start();
    settings();
    group();
    zone();
    firmware();
    devices();
    networks();
    picked();
    passwords();
    about();
    return done("settings");
}
