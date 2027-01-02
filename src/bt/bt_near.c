/*
 * A board in the air over Bluetooth LE, for the apps of its group: net/near.h. One service with three values: its state, what is wanted
 * of it, and the code of a group, which is taken only while the user waits for one. All of it is sealed (net/wake), so the link itself
 * needs no pairing: no digits to type, and nothing for either side to remember.
 *
 * Its address is by chance, and changes when the board has something new: iOS wakes an app that isn't in front only once for each address,
 * so that is how the app hears of it. At no other time, or it would be woken for nothing.
 *
 * While the network stays by itself (found_anyway) the group finds it there, so then it isn't in the air at all, and Bluetooth, with its
 * 73 KB, is up only for music on a speaker, a phone that is recorded, or somebody who pairs.
 *
 * It also listens for the group's other boards, while its own Wi-Fi is off: otherwise it finds them there.
 */
#ifndef TD_APP
#include "app/psram.h"
#include "net/near.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "bt/bt_core.h"
#include "net/group.h"
#include "app/power.h"
#include "net/net_wifi.h"
#include "ui/ui.h"
#include "esp_gap_ble_api.h"
#include "esp_gatts_api.h"
#include "esp_gatt_common_api.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "near";
#define SET      0
/* How often it is in the air, in 0.625 ms: 546.25 and 152.5 ms, two of the intervals that Apple recommends because iPhones find them soonest.
 * It hardly costs anything: the deck is awake whenever it is in the air */
#define SLOW     874
#define FAST     244                         /* somebody waits for it */

/* WAKE_SERVICE and so on, the last byte first */
#define UUID(n) { 0x31, 0x6B, 0x65, 0x64, 0x6E, 0x7A, 0x5C, 0x9C, 0x7B, 0x4B, 0x1E, 0x5A, n, 0x00, 0x0C, 0x7D }
static const uint8_t U_SERVICE[16] = UUID(1), U_STATE[16] = UUID(2), U_ASK[16] = UUID(3), U_JOIN[16] = UUID(4);
static const uint16_t U16_SERVICE = ESP_GATT_UUID_PRI_SERVICE, U16_CHAR = ESP_GATT_UUID_CHAR_DECLARE;
static const uint8_t READS = ESP_GATT_CHAR_PROP_BIT_READ, WRITES = ESP_GATT_CHAR_PROP_BIT_WRITE;
enum { A_SERVICE, A_STATE_C, A_STATE, A_ASK_C, A_ASK, A_JOIN_C, A_JOIN, A_ALL };
#define DECLARE(what) { { ESP_GATT_AUTO_RSP }, { ESP_UUID_LEN_16, (uint8_t *)&U16_CHAR, ESP_GATT_PERM_READ, 1, 1, (uint8_t *)&what } }
#define VALUE(uuid, perm, most) { { ESP_GATT_RSP_BY_APP }, { ESP_UUID_LEN_128, (uint8_t *)uuid, perm, most, 0, NULL } }
static const esp_gatts_attr_db_t k_all[A_ALL] = {
    [A_SERVICE] = { { ESP_GATT_AUTO_RSP }, { ESP_UUID_LEN_16, (uint8_t *)&U16_SERVICE, ESP_GATT_PERM_READ, 16, 16, (uint8_t *)U_SERVICE } },
    [A_STATE_C] = DECLARE(READS),  [A_STATE] = VALUE(U_STATE, ESP_GATT_PERM_READ, WAKE_SAYS),
    [A_ASK_C]   = DECLARE(WRITES), [A_ASK]   = VALUE(U_ASK, ESP_GATT_PERM_WRITE, WAKE_ASKS),
    [A_JOIN_C]  = DECLARE(WRITES), [A_JOIN]  = VALUE(U_JOIN, ESP_GATT_PERM_WRITE, WAKE_GIVES),
};

#define LONG_US 20000000ll                   /* whoever stays connected longer wants nothing of it, and keeps it out of the air */
static _Atomic bool     s_on, s_ready;       /* wanted; the service is there */
static _Atomic int64_t  s_until;             /* us: wants to join a group */
static char s_code[SHARE_CODE];              /* the QR code; the page writes it before s_until */
/* Bluetooth's task alone, but for the first look */
static uint16_t      s_at[A_ALL];
static esp_gatt_if_t s_if = ESP_GATT_IF_NONE;
static _Atomic int   s_conn = -1;            /* one at a time: it isn't in the air meanwhile */
static esp_bd_addr_t s_peer;
static _Atomic int64_t s_since;              /* us: that one is connected */
static wake_board_t  s_wake;
static esp_bd_addr_t s_me;                   /* its address */
static uint8_t       s_had;                  /* what it had when it got this address (group_has) */
static uint8_t       s_says[WAKE_SAYS];
static _Atomic bool  s_other_code;           /* than the one in the air */
static _Atomic int   s_shown = -1;           /* what is in the air (says()); -1: nothing */
/* Listening: 30 ms of every 200. A board says something every 546 ms, so within some 4 s one is heard, and the radio has time for the rest */
#define EVERY    320
#define LISTENS  48
#define HEARD    8
#define GONE_US  40000000ll
static _Atomic bool  s_listens;              /* it was told to */
static portMUX_TYPE  s_mux = portMUX_INITIALIZER_UNLOCKED;
static struct { uint8_t air[WAKE_AIR]; int64_t at; } s_heard[HEARD];         /* with s_mux. at: 0: none */

static bool too_long(void) { return s_conn >= 0 && esp_timer_get_time() - s_since > LONG_US; }
static bool pairing(void) { return near_pair_s() > 0; }
static bool records_phone(void)
{
    const deck_state_t st = app_state_get();
    return app_settings()->rec_source == REC_SRC_BT && (st == DECK_RECORDING || st == DECK_REC_PAUSED || st == DECK_REC_STANDBY);
}
static uint8_t flags(void)
{
    bool own;
    const bool on = net_is_on(&own);
    return (uint8_t)((on ? WAKE_ONLINE : 0) | (own ? WAKE_OWN : 0) | (records_phone() ? WAKE_BUSY : 0) | (pairing() ? WAKE_PAIR : 0));
}
static int says(void) { return flags() | group_has() << 8; }

/* ---- in the air ---- parameters, address, data, start: each when the one before is done */
static void show(void)
{
    if (!s_on || !s_ready || s_conn >= 0) return;
    const esp_ble_gap_ext_adv_params_t p = {
        .type = ESP_BLE_GAP_SET_EXT_ADV_PROP_LEGACY_IND, .interval_min = pairing() ? FAST : SLOW, .interval_max = pairing() ? FAST : SLOW,
        .channel_map = ADV_CHNL_ALL, .own_addr_type = BLE_ADDR_TYPE_RANDOM, .filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY,
        .tx_power = EXT_ADV_TX_PWR_NO_PREFERENCE, .primary_phy = ESP_BLE_GAP_PHY_1M, .secondary_phy = ESP_BLE_GAP_PHY_1M, .sid = SET,
    };
    esp_ble_gap_ext_adv_set_params(SET, &p);
}
static void show_data(void)
{
    uint8_t d[31] = { 2, ESP_BLE_AD_TYPE_FLAG, ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT, 17, ESP_BLE_AD_TYPE_128SRV_CMPL }, key[SEAL_KEY];
    char me[40] = "", tidy[SHARE_CODE];
    bool in = group_key(key, me);
    const int say = says();
    const uint8_t f = (uint8_t)say;
    if (f & WAKE_PAIR) in = share_code_read(s_code, key, tidy);
    memcpy(d + 5, U_SERVICE, 16);
    d[21] = 1 + WAKE_AIR;
    d[22] = ESP_BLE_AD_MANUFACTURER_SPECIFIC_TYPE;
    wake_air(d + 23, in ? key : NULL, me, (uint8_t)(say >> 8), f);
    s_shown = say;
    s_other_code = false;
    esp_ble_gap_config_ext_adv_data_raw(SET, sizeof d, d);
}
static void heard(const esp_ble_gap_ext_adv_report_t *r)
{
    const uint8_t *d = r->adv_data;
    if (r->adv_data_len != 31 || d[4] != ESP_BLE_AD_TYPE_128SRV_CMPL || memcmp(d + 5, U_SERVICE, 16)) return;
    const uint8_t *air = d + 23;
    int at = 0;
    const int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < HEARD; i++) {
        if (s_heard[i].at && !memcmp(s_heard[i].air, air, 6)) { at = i; break; }       /* that board, whatever it says now */
        if (s_heard[i].at < s_heard[at].at) at = i;
    }
    memcpy(s_heard[at].air, air, WAKE_AIR);
    s_heard[at].at = now;
    portEXIT_CRITICAL(&s_mux);
}
static void on_gap(esp_gap_ble_cb_event_t e, esp_ble_gap_cb_param_t *p)
{
    switch (e) {
    case ESP_GAP_BLE_EXT_ADV_SET_PARAMS_COMPLETE_EVT: {
        if (p->ext_adv_set_params.status != ESP_BT_STATUS_SUCCESS) { ESP_LOGW(TAG, "not in the air: %d", p->ext_adv_set_params.status); break; }
        const uint8_t has = group_has();
        if (!s_me[0] || has != s_had) {
            esp_fill_random(s_me, sizeof s_me);
            s_me[0] |= 0xC0;                 /* the first two bits: one by chance, that stays for a while */
        }
        s_had = has;
        esp_ble_gap_ext_adv_set_rand_addr(SET, s_me);
        break;
    }
    case ESP_GAP_BLE_EXT_ADV_SET_RAND_ADDR_COMPLETE_EVT:   show_data(); break;
    case ESP_GAP_BLE_EXT_ADV_DATA_SET_COMPLETE_EVT:        if (s_on && s_conn < 0) esp_ble_gap_ext_adv_start(1, &(esp_ble_gap_ext_adv_t){ .instance = SET }); break;
    case ESP_GAP_BLE_EXT_ADV_START_COMPLETE_EVT:           if (p->ext_adv_start.status != ESP_BT_STATUS_SUCCESS) { s_shown = -1; ESP_LOGW(TAG, "not in the air: %d", p->ext_adv_start.status); } break;
    case ESP_GAP_BLE_SEC_REQ_EVT:                          esp_ble_gap_security_rsp(p->ble_security.ble_req.bd_addr, true); break;
    case ESP_GAP_BLE_EXT_ADV_STOP_COMPLETE_EVT:            s_shown = -1; show(); break;             /* with other data, or no longer */
    case ESP_GAP_BLE_SET_EXT_SCAN_PARAMS_COMPLETE_EVT:     if (s_listens) esp_ble_gap_start_ext_scan(0, 0); break;
    case ESP_GAP_BLE_EXT_SCAN_START_COMPLETE_EVT:          if (p->ext_scan_start.status != ESP_BT_STATUS_SUCCESS) { s_listens = false; ESP_LOGW(TAG, "can't listen: %d", p->ext_scan_start.status); } break;
    case ESP_GAP_BLE_EXT_ADV_REPORT_EVT:                   heard(&p->ext_adv_report.params); break;
    default: break;
    }
}

/* ---- the service ---- */
static void answer(const esp_ble_gatts_cb_param_t *p)                          /* its state: new each time, so a long one is kept until all of it is read */
{
    static esp_gatt_rsp_t r IN_PSRAM;                 /* this task's; large */
    uint8_t key[SEAL_KEY], no[WAKE_NO];
    char me[40];
    memset(&r, 0, sizeof r);
    esp_gatt_status_t st = ESP_GATT_OK;
    if (p->read.handle != s_at[A_STATE] || !group_key(key, me)) st = ESP_GATT_READ_NOT_PERMIT;
    else if (p->read.offset > sizeof s_says) st = ESP_GATT_INVALID_OFFSET;
    else {
        if (!p->read.offset) { esp_fill_random(no, sizeof no); wake_says(&s_wake, key, flags(), no, s_says); }
        r.attr_value.handle = p->read.handle;
        r.attr_value.offset = p->read.offset;
        r.attr_value.len = (uint16_t)(sizeof s_says - p->read.offset);
        memcpy(r.attr_value.value, s_says + p->read.offset, r.attr_value.len);
    }
    esp_ble_gatts_send_response(s_if, p->read.conn_id, p->read.trans_id, st, st == ESP_GATT_OK ? &r : NULL);
}
static esp_gatt_status_t written(const esp_ble_gatts_cb_param_t *p)
{
    uint8_t key[SEAL_KEY], minutes;
    char code[WAKE_CODE + 1], tidy[SHARE_CODE], me[40];
    if (p->write.is_prep || p->write.offset || p->write.len > WAKE_GIVES) return ESP_GATT_INVALID_ATTR_LEN;
    if (p->write.handle == s_at[A_ASK]) {
        wake_ask_t what;
        if (!group_key(key, me) || !wake_asked(&s_wake, key, p->write.value, p->write.len, &what, &minutes)) return ESP_GATT_WRITE_NOT_PERMIT;
        if (records_phone()) return ESP_GATT_BUSY;
        ESP_LOGI(TAG, "woken for %u minutes%s", minutes, what == WAKE_MAKE ? ", as a network" : "");
        if (what == WAKE_MAKE) net_own(true, false);
        group_awake(minutes * 60u);
        return ESP_GATT_OK;
    }
    if (p->write.handle != s_at[A_JOIN] || !pairing()) return ESP_GATT_WRITE_NOT_PERMIT;
    if (!share_code_read(s_code, key, tidy) || !wake_given(key, p->write.value, p->write.len, code) || !share_code_read(code, key, tidy)) return ESP_GATT_WRITE_NOT_PERMIT;
    s_until = 0;                             /* the link stays until the app ends it */
    td_post(TD_EVT_UI_GROUP, tidy, strlen(tidy) + 1);
    return ESP_GATT_OK;
}
static void on_gatts(esp_gatts_cb_event_t e, esp_gatt_if_t itf, esp_ble_gatts_cb_param_t *p)
{
    switch (e) {
    case ESP_GATTS_REG_EVT:
        if (p->reg.status == ESP_GATT_OK) esp_ble_gatts_create_attr_tab(k_all, s_if = itf, A_ALL, 0);
        else ESP_LOGE(TAG, "no service: %d", p->reg.status);
        break;
    case ESP_GATTS_CREAT_ATTR_TAB_EVT:
        if (p->add_attr_tab.status != ESP_GATT_OK || p->add_attr_tab.num_handle != A_ALL) { ESP_LOGE(TAG, "no service: %d", p->add_attr_tab.status); break; }
        memcpy(s_at, p->add_attr_tab.handles, sizeof s_at);
        esp_ble_gatts_start_service(s_at[A_SERVICE]);
        break;
    case ESP_GATTS_START_EVT:
        s_ready = true;
        show();
        break;
    case ESP_GATTS_CONNECT_EVT:
        s_since = esp_timer_get_time();
        s_conn = p->connect.conn_id;
        s_shown = -1;
        s_wake.good = false;
        memcpy(s_peer, p->connect.remote_bda, sizeof s_peer);
        break;
    case ESP_GATTS_DISCONNECT_EVT:
        s_conn = -1;
        show();
        break;
    case ESP_GATTS_READ_EVT:
        if (p->read.need_rsp) answer(p);
        break;
    case ESP_GATTS_WRITE_EVT: {
        const esp_gatt_status_t st = written(p);
        if (p->write.need_rsp) esp_ble_gatts_send_response(itf, p->write.conn_id, p->write.trans_id, st, NULL);
        break;
    }
    default: break;
    }
}

/* ---- from the outside ---- */
static bool start(void)
{
    esp_ble_gatt_set_local_mtu(128);         /* what is said takes more than the 20 bytes of the smallest */
    /* Nothing here needs the system's pairing. Should a phone begin one all the same: without questions, and forgotten afterwards */
    static const uint8_t no_bond = ESP_LE_AUTH_NO_BOND, no_digits = ESP_IO_CAP_NONE;
    esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, (void *)&no_bond, 1);
    esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE, (void *)&no_digits, 1);
    return esp_ble_gap_register_callback(on_gap) == ESP_OK && esp_ble_gatts_register_callback(on_gatts) == ESP_OK && esp_ble_gatts_app_register(0) == ESP_OK;
}

#define ALONE_S  60                          /* it should be on a network and isn't, for so long: it isn't just joining one. Also at the start */
/* The network stays without anybody asking for it over Bluetooth: by the cable, or because the deck itself needs it (one without a screen
 * always does). Not when it is there only as long as another device has asked for: that one may want to ask for more */
static bool found_anyway(void)
{
    static _Atomic uint32_t last;            /* s: when it was on one */
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000000);
    bool own;
    if (!net_wired() && !group_net_stays()) return false;
    if (net_is_on(&own) && !own) { last = now; return true; }
    return now - last < ALONE_S;
}
/* Where the Wi-Fi is prohibited nobody can ask for it. Asleep it can't be there: on battery only while the screen is lit */
static bool to_be_there(void)
{
    uint8_t key[SEAL_KEY];
    char me[40];
    return pairing() || (net_on() && !found_anyway() && group_key(key, me) && (power_plugged() || !ui_is_dark()));
}
static bool to_listen(void)
{
    uint8_t key[SEAL_KEY];
    char me[40];
    bool own;
    return s_on && s_ready && s_conn < 0 && !pairing() && !records_phone() && !net_is_on(&own) && group_key(key, me);
}
static void listen(void)
{
    const bool on = to_listen();
    if (on == s_listens) return;
    s_listens = on;
    if (!on) { esp_ble_gap_stop_ext_scan(); return; }
    const esp_ble_ext_scan_params_t p = {
        .own_addr_type = BLE_ADDR_TYPE_PUBLIC, .filter_policy = BLE_SCAN_FILTER_ALLOW_ALL, .scan_duplicate = BLE_SCAN_DUPLICATE_DISABLE,
        .cfg_mask = ESP_BLE_GAP_EXT_SCAN_CFG_UNCODE_MASK, .uncoded_cfg = { .scan_type = BLE_SCAN_TYPE_PASSIVE, .scan_interval = EVERY, .scan_window = LISTENS },
    };
    esp_ble_gap_set_ext_scan_params(&p);
}
bool near_wanted(void) { return to_be_there() || s_conn >= 0; }       /* whoever is connected is let finish: Bluetooth isn't switched off under a link */
bool near_due(void)
{
    if (!to_be_there()) return (s_shown >= 0 || s_listens || too_long()) && bt_core_up();
    return !bt_core_up() || too_long() || s_listens != to_listen() || (s_conn < 0 && (s_shown != says() || s_other_code));
}
void near_keep(void)
{
    bool on = to_be_there();
    static uint32_t begun;                   /* which of Bluetooth's starts the service is of */
    if (on && bt_core_init() != ESP_OK) on = false;
    s_on = on && bt_core_up();
    if (!bt_core_up()) { s_shown = s_conn = -1; s_listens = false; return; }     /* it was switched off, and everything here with it */
    if (begun == bt_core_starts()) listen();
    if (!s_on) {
        if (begun != bt_core_starts()) { s_shown = s_conn = -1; s_listens = false; return; }       /* somebody else had it started anew */
        if (too_long()) esp_ble_gap_disconnect(s_peer);
        if (s_shown >= 0) esp_ble_gap_ext_adv_stop(1, &(uint8_t){ SET });
        return;
    }
    if (begun != bt_core_starts()) {         /* its services go with it */
        begun = bt_core_starts();
        s_ready = false;
        s_conn = s_shown = -1;
        s_listens = false;
        if (!start()) ESP_LOGE(TAG, "no Bluetooth LE");
    } else if (too_long()) esp_ble_gap_disconnect(s_peer);
    else if (s_shown < 0) show();
    else if (s_shown != says() || s_other_code) esp_ble_gap_ext_adv_stop(1, &(uint8_t){ SET });       /* and again, with the new ones */
}

bool near_board(void) { return true; }
void near_pair(bool on)
{
    if (on) { share_code_new(s_code, esp_fill_random); s_other_code = true; }
    s_until = on ? esp_timer_get_time() + NEAR_PAIR_S * 1000000ll : 0;
    if (!on && s_conn >= 0) esp_ble_gap_disconnect(s_peer);
    td_post(TD_EVT_NEAR, NULL, 0);
}
int near_pair_s(void)
{
    const int64_t left = s_until - esp_timer_get_time();
    return s_until && left > 0 ? (int)(left / 1000000) + 1 : 0;
}
void near_pair_code(char out[SHARE_CODE]) { snprintf(out, SHARE_CODE, "%s", s_code); }

int near_boards(void)
{
    int all = 0;
    for (int i = 0; i < HEARD; i++) {
        uint8_t air[WAKE_AIR];
        portENTER_CRITICAL(&s_mux);
        const bool lately = s_heard[i].at && esp_timer_get_time() - s_heard[i].at < GONE_US;
        memcpy(air, s_heard[i].air, sizeof air);
        portEXIT_CRITICAL(&s_mux);
        const int is = lately ? group_air(air, sizeof air) : -1;
        if (is > 0 && is & GROUP_AIR_WANTS) all |= NEAR_WANTS;               /* that one hears this one too */
    }
    return all;
}

/* the apps' half */
void near_look(bool on) { (void)on; }
near_state_t near_state(void) { return NEAR_OFF; }
void near_add(const char *code) { (void)code; }
void near_ask(wake_ask_t what, uint8_t minutes, bool only, void (*then)(bool)) { (void)what; (void)minutes; (void)only; if (then) then(false); }
bool near_there(const char *name) { (void)name; return false; }
bool near_wake(const char *name, wake_ask_t what, uint8_t minutes, bool (*go_on)(void *), void *arg) { (void)name; (void)what; (void)minutes; (void)go_on; (void)arg; return false; }
#endif
