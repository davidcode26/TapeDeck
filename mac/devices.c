/* The Mac's own inputs and outputs in the deck's lists, and its volume on the VOL keys. To the deck they are all the board's
 * speaker, "This device", and the board's microphones; build.sh leads a few of its calls here. */
#include "chip.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/volume.h"
#include "app/zones.h"
#include "audio/spk_out.h"
#include "ui/ui.h"
#include "ui/ui_text.h"
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <math.h>

#define MOST 32
typedef struct { AudioObjectID id; char uid[128], name[64]; } dev_t_;
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static struct { char uid[128]; bool read; } s_want[2];          /* picked here, by input or not; "": what the Mac uses */
_Atomic uint32_t mac_out_picked;

static bool get(AudioObjectID o, UInt32 what, UInt32 scope, void *p, UInt32 n)
{
    const AudioObjectPropertyAddress a = { what, scope, kAudioObjectPropertyElementMain };
    return !AudioObjectGetPropertyData(o, &a, 0, NULL, &n, p);
}
static void text(AudioObjectID o, UInt32 what, char *out, size_t cap)
{
    CFStringRef s = NULL;
    out[0] = 0;
    if (!get(o, what, kAudioObjectPropertyScopeGlobal, &s, sizeof s) || !s) return;
    if (!CFStringGetCString(s, out, (CFIndex)cap, kCFStringEncodingUTF8)) out[0] = 0;
    CFRelease(s);
}
static bool has(AudioObjectID o, bool in)
{
    const AudioObjectPropertyAddress a = { kAudioDevicePropertyStreams, in ? kAudioDevicePropertyScopeInput : kAudioDevicePropertyScopeOutput, 0 };
    UInt32 n = 0;
    return !AudioObjectGetPropertyDataSize(o, &a, 0, NULL, &n) && n;
}
static AudioObjectID usual(bool in)
{
    AudioObjectID o = 0;
    get(kAudioObjectSystemObject, in ? kAudioHardwarePropertyDefaultInputDevice : kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, &o, sizeof o);
    return o;
}

static int list(bool in, dev_t_ *d, int most)
{
    AudioObjectID id[64];
    UInt32 n = sizeof id;
    const AudioObjectPropertyAddress a = { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, 0 };
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &n, id)) return 0;
    int k = 0;
    for (UInt32 i = 0; i < n / sizeof *id && k < most; i++) {
        UInt32 hidden = 0;
        get(id[i], kAudioDevicePropertyIsHidden, kAudioObjectPropertyScopeGlobal, &hidden, sizeof hidden);
        if (hidden || !has(id[i], in)) continue;
        d[k].id = id[i];
        text(id[i], kAudioDevicePropertyDeviceUID, d[k].uid, sizeof d->uid);
        text(id[i], kAudioObjectPropertyName, d[k].name, sizeof d->name);
        if (d[k].uid[0] && d[k].name[0] && strncmp(d[k].uid, "CADefaultDevice", 15)) k++;      /* that one CoreAudio makes for itself */
    }
    return k;
}

static void wanted(bool in, char uid[128])
{
    pthread_mutex_lock(&s_m);
    nvs_handle_t h;
    if (!s_want[in].read && nvs_open("mac", NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof s_want[in].uid;
        if (nvs_get_str(h, in ? "input" : "output", s_want[in].uid, &n) != ESP_OK) s_want[in].uid[0] = 0;
        nvs_close(h);
    }
    s_want[in].read = true;
    memcpy(uid, s_want[in].uid, 128);
    pthread_mutex_unlock(&s_m);
}
/* the one in use: the one picked, if it is there, else the Mac's */
static AudioObjectID now(bool in, bool *picked)
{
    char uid[128];
    wanted(in, uid);
    if (picked) *picked = false;
    if (uid[0]) {
        dev_t_ d[MOST];
        for (int i = 0, n = list(in, d, MOST); i < n; i++) if (!strcmp(d[i].uid, uid)) { if (picked) *picked = true; return d[i].id; }
    }
    return usual(in);
}
bool mac_device(bool in, char uid[128])
{
    bool picked;
    const AudioObjectID o = now(in, &picked);
    if (picked) text(o, kAudioDevicePropertyDeviceUID, uid, 128);
    return picked && uid[0];
}
static void pick(bool in, const dev_t_ *d)
{
    pthread_mutex_lock(&s_m);
    snprintf(s_want[in].uid, sizeof s_want[in].uid, "%s", d->id == usual(in) ? "" : d->uid);
    s_want[in].read = true;
    nvs_handle_t h;
    if (nvs_open("mac", NVS_READWRITE, &h) == ESP_OK) { nvs_set_str(h, in ? "input" : "output", s_want[in].uid); nvs_commit(h); nvs_close(h); }
    pthread_mutex_unlock(&s_m);
    chip_log('I', "mac", "%s: %s", in ? "input" : "output", d->name);
    if (!in) mac_out_picked++;                                   /* what plays goes over to it */
}

void mac_device_dead(bool in)
{
    char name[64], say[100];
    text(now(in, NULL), kAudioObjectPropertyName, name, sizeof name);
    pthread_mutex_lock(&s_m);
    s_want[in].uid[0] = 0;
    nvs_handle_t h;
    if (nvs_open("mac", NVS_READWRITE, &h) == ESP_OK) { nvs_set_str(h, in ? "input" : "output", ""); nvs_commit(h); nvs_close(h); }
    pthread_mutex_unlock(&s_m);
    chip_log('W', "mac", "%s doesn't start", name);
    snprintf(say, sizeof say, "%s doesn't answer", name);
    ui_flash(say);
}

/* ---- outputs ---- */
static dev_t_ s_out[MOST];                                       /* as listed last */
static int s_n_out;
void mac_pick_speaker(const td_peer_t *p, int n);
void mac_pick_speaker(const td_peer_t *p, int n)                 /* for ui_pick_speaker, of the controller */
{
    static const uint8_t here[6];
    static td_peer_t q[MOST];
    int k = 0;
    s_n_out = list(false, s_out, MOST);
    const AudioObjectID o = now(false, NULL);
    for (int i = 0; i < n && k < MOST; i++) {
        if (memcmp(p[i].bda, here, 6) || !s_n_out) { q[k++] = p[i]; continue; }
        for (int j = 0; j < s_n_out && k < MOST; j++) {
            q[k] = p[i];
            q[k].rssi = (int8_t)j;
            if (s_out[j].id != o) snprintf(q[k].name, sizeof q->name, "%s", s_out[j].name);      /* the one in use stays "This device" to the deck */
            k++;
        }
    }
    ui_pick_speaker(q, k);
}
esp_err_t mac_td_post(td_event_id_t id, const void *data, size_t len);
esp_err_t mac_td_post(td_event_id_t id, const void *data, size_t len)       /* of ui_devices.c */
{
    static const uint8_t here[6];
    const td_peer_t *p = data;
    if (id == TD_EVT_UI_FIND_SPEAKER) { mac_bluetooth_settings(); return ESP_OK; }
    if (id == TD_EVT_UI_CONNECT_SPEAKER && !memcmp(p->bda, here, 6) && p->rssi >= 0 && p->rssi < s_n_out) pick(false, &s_out[p->rssi]);
    return td_post(id, data, len);
}
void mac_ui_label(lv_obj_t *l, const char *s);
void mac_ui_label(lv_obj_t *l, const char *s)                    /* the screens say which one it is */
{
    static char name[64];                                        /* the display is locked */
    static int64_t at;
    if (!strcmp(s, "This device")) {
        if (!at || esp_timer_get_time() - at > 500000) { text(now(false, NULL), kAudioObjectPropertyName, name, sizeof name); at = esp_timer_get_time(); }
        if (name[0]) s = name;
    }
    ui_label(l, s);
}

/* ---- how long until one hears what was sent: what waits in sound.c, and the device: some 30 ms
 * for the Mac's own speakers, 200 for a Bluetooth headset ---- */
uint32_t mac_out_delay_ms(void);
uint32_t mac_out_delay_ms(void)
{
    static _Atomic uint32_t ms = SND_QUEUE_MS + SND_AHEAD_MS + 30;
    static _Atomic int64_t at = -1000000;
    const int64_t t = esp_timer_get_time();
    if (t - at < 500000) return ms;                              /* asked for every bit of sound */
    at = t;
    const AudioObjectID o = now(false, NULL);
    const AudioObjectPropertyScope out = kAudioDevicePropertyScopeOutput, all = kAudioObjectPropertyScopeGlobal;
    AudioObjectID stream[8] = { 0 };
    UInt32 n = sizeof stream, device = 0, more = 0, safety = 0, buffer = 0;
    Float64 rate = 0;
    const AudioObjectPropertyAddress a = { kAudioDevicePropertyStreams, out, 0 };
    if (AudioObjectGetPropertyData(o, &a, 0, NULL, &n, stream)) stream[0] = 0;
    get(o, kAudioDevicePropertyLatency, out, &device, sizeof device);
    get(o, kAudioDevicePropertySafetyOffset, out, &safety, sizeof safety);
    get(o, kAudioDevicePropertyBufferFrameSize, all, &buffer, sizeof buffer);
    get(o, kAudioDevicePropertyNominalSampleRate, all, &rate, sizeof rate);
    if (stream[0]) get(stream[0], kAudioStreamPropertyLatency, all, &more, sizeof more);
    if (rate < 8000) return ms;
    const double sum = SND_QUEUE_MS + SND_AHEAD_MS + ((double)device + more + safety + buffer) * 1000 / rate;
    ms = sum > 600 ? 600 : (uint32_t)sum;                        /* the meter can't wait for ever */
    return ms;
}

/* ---- the volume: the Mac's, where that output has one ---- */
static const AudioObjectPropertyAddress k_vol = { kAudioHardwareServiceDeviceProperty_VirtualMainVolume, kAudioDevicePropertyScopeOutput, 0 };
static bool level(AudioObjectID o, int *v)
{
    Float32 f;
    Boolean can = false;
    if (!AudioObjectHasProperty(o, &k_vol) || AudioObjectIsPropertySettable(o, &k_vol, &can) || !can || !get(o, k_vol.mSelector, k_vol.mScope, &f, sizeof f)) return false;
    *v = (int)lroundf(f * 127);
    return true;
}
uint8_t mac_volume_get(const vol_of_t *of);
uint8_t mac_volume_get(const vol_of_t *of)
{
    int v;
    return of->kind == VOL_BOARD && level(now(false, NULL), &v) ? (uint8_t)v : volume_get(of);
}
void mac_spk_volume(uint8_t v);
void mac_spk_volume(uint8_t v)
{
    const AudioObjectID o = now(false, NULL);
    int was;
    if (!level(o, &was)) { spk_out_volume(v); return; }
    spk_out_volume(127);
    if (was == v) return;                                        /* only said again */
    const Float32 f = (float)v / 127;
    AudioObjectSetPropertyData(o, &k_vol, 0, NULL, sizeof f, &f);
    const AudioObjectPropertyAddress mute = { kAudioDevicePropertyMute, kAudioDevicePropertyScopeOutput, 0 };
    const UInt32 off = 0;
    if (v > was && AudioObjectHasProperty(o, &mute)) AudioObjectSetPropertyData(o, &mute, 0, NULL, sizeof off, &off);
}

/* ---- inputs ---- */
void mac_state_init(void);
void mac_state_init(void)                                        /* for app_state_init, of main.c: no phone can play to the Mac app */
{
    app_state_init();
    app_settings()->rec_source = REC_SRC_MIC;
    char id[40];
    size_t n = sizeof id;
    nvs_handle_t h;
    if (nvs_open("deck", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_get_str(h, "tz", id, &n) != ESP_OK && mac_zone_id(id)) {       /* none was picked: the Mac's */
        nvs_set_str(h, "tz", id);
        nvs_set_i32(h, "zone", zone_offset(zone_find(id), clock_gettime_nsec_np(CLOCK_REALTIME) / 1000000000));
        nvs_commit(h);
    }
    nvs_close(h);
}
long mac_deck_zone(long otherwise)                               /* what the deck has set its clock chip to, s east of Greenwich */
{
    nvs_handle_t h;
    int32_t min;
    if (nvs_open("deck", NVS_READONLY, &h) != ESP_OK) return otherwise;
    if (nvs_get_i32(h, "zone", &min) == ESP_OK) otherwise = min * 60;
    nvs_close(h);
    return otherwise;
}

static dev_t_ s_in[MOST];
static int s_n_in;
int mac_inputs(const char *name[MAC_INPUTS], int *in_use)        /* the display is locked */
{
    s_n_in = list(true, s_in, MAC_INPUTS);
    const AudioObjectID o = now(true, NULL);
    *in_use = -1;
    for (int i = 0; i < s_n_in; i++) { name[i] = s_in[i].name; if (s_in[i].id == o) *in_use = i; }
    return s_n_in;
}
mac_link_t mac_link(bool in, int i)                              /* of the ones listed last */
{
    UInt32 t = 0;
    if (i < 0 || i >= (in ? s_n_in : s_n_out)) return MAC_BUILT_IN;
    get((in ? s_in : s_out)[i].id, kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal, &t, sizeof t);
    return t == kAudioDeviceTransportTypeBluetooth || t == kAudioDeviceTransportTypeBluetoothLE ? MAC_BLUETOOTH : t == kAudioDeviceTransportTypeUSB ? MAC_USB : MAC_BUILT_IN;
}
void mac_input_pick(int i) { if (i >= 0 && i < s_n_in) pick(true, &s_in[i]); }
