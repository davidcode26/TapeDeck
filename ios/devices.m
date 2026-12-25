/* The phone's microphone, speaker and headphones. To the deck they are the board's: "This device" and its microphones. iOS itself
 * decides where the sound goes; its own list of speakers is where the deck's BLUETOOTH SETTINGS are on the Mac. */
#import <AVFoundation/AVFoundation.h>
#import <UIKit/UIKit.h>
#include "ios.h"
#include "chip.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/volume.h"
#include "audio/mic.h"
#include "audio/spk_out.h"
#include "ui/ui.h"
#include "ui/ui_text.h"

static const char *TAG = "sound";
_Atomic uint32_t mac_out_picked, mac_in_picked;         /* goes up when the sound has to be started anew. The microphone changes by itself: iOS moves it */

/* ---- iOS lends the sound ----
 * With the microphone only while something listens to it: Bluetooth headphones sound like a telephone as long as it is on. */
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static int s_mics;
static void ask_for_mic(void)
{
    if (AVAudioApplication.sharedInstance.recordPermission != AVAudioApplicationRecordPermissionUndetermined) return;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [AVAudioApplication requestRecordPermissionWithCompletionHandler:^(BOOL yes) { dispatch_semaphore_signal(done); }];
    dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC));
}
void ios_session(bool in, bool on);
void ios_session(bool in, bool on)
{
    if (in && on) ask_for_mic();
    pthread_mutex_lock(&s_m);
    if (in) s_mics += on ? 1 : -1;
    AVAudioSession *a = AVAudioSession.sharedInstance;
    NSError *e = nil;
    NSString *want = s_mics ? AVAudioSessionCategoryPlayAndRecord : AVAudioSessionCategoryPlayback;
    AVAudioSessionCategoryOptions o = s_mics ? AVAudioSessionCategoryOptionDefaultToSpeaker | AVAudioSessionCategoryOptionAllowBluetoothA2DP | AVAudioSessionCategoryOptionAllowBluetoothHFP : 0;
    /* Only the ear (audio/ear.h): beside other apps' music. An app that has the sound to itself is what iOS shows its buttons for, with a
     * pause button, as something runs: but nothing plays */
    if (s_mics && mic_ear_on()) o |= AVAudioSessionCategoryOptionMixWithOthers;
    if ((on || in) && (![a.category isEqualToString:want] || a.categoryOptions != o)) [a setCategory:want mode:AVAudioSessionModeDefault options:o error:&e];
    if (on && !e) [a setActive:YES error:&e];
    static int io = -1;                                 /* TD_IO=93: iOS asks for so many ms at once, as it does with the screen locked */
    if (io < 0) io = getenv("TD_IO") ? atoi(getenv("TD_IO")) : 0;
    if (io) [a setPreferredIOBufferDuration:io / 1000.0 error:nil];
    if (on) ESP_LOGI(TAG, "iOS takes %.0f ms at once", a.IOBufferDuration * 1000);
    pthread_mutex_unlock(&s_m);
    if (e) ESP_LOGW(TAG, "iOS: %s", e.localizedDescription.UTF8String);
}

/* Written down, because it tells whether a gap in the sound is iOS's doing: how often it holds the whole app up. */
static void *held(void *arg)
{
    pthread_setname_np("held");
    for (int64_t was = esp_timer_get_time();;) {
        usleep(200000);
        const int64_t now = esp_timer_get_time();
        if (now - was > 600000) ESP_LOGW(TAG, "iOS held the app up for %d ms", (int)((now - was) / 1000) - 200);
        was = now;
    }
    return arg;
}

static void pause_deck(void) { if (app_state_get() == DECK_PLAYING) td_key(TD_KEY_PAUSE, false); }
void ios_devices_start(void)
{
    NSNotificationCenter *c = NSNotificationCenter.defaultCenter;
    [c addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:nil usingBlock:^(NSNotification *n) {      /* a call */
        const bool begins = [n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue] == AVAudioSessionInterruptionTypeBegan;
        ESP_LOGI(TAG, "iOS %s", begins ? "takes the sound away" : "gives it back");
        if (begins) pause_deck(); else mac_out_picked++;
    }];
    [c addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:nil usingBlock:^(NSNotification *n) {       /* pulled out: not on to the loudspeaker */
        if ([n.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue] == AVAudioSessionRouteChangeReasonOldDeviceUnavailable) pause_deck();
    }];
    for (NSNotificationName n in @[UIApplicationDidEnterBackgroundNotification, UIApplicationWillEnterForegroundNotification, AVAudioSessionMediaServicesWereLostNotification,
                                   AVAudioSessionRouteChangeNotification, UIApplicationProtectedDataWillBecomeUnavailable, NSProcessInfoPowerStateDidChangeNotification])
        [c addObserverForName:n object:nil queue:nil usingBlock:^(NSNotification *x) {
            ESP_LOGI(TAG, "%s %d", x.name.UTF8String, [x.userInfo[AVAudioSessionRouteChangeReasonKey] intValue]);
        }];
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_set_qos_class_np(&at, QOS_CLASS_USER_INTERACTIVE, 0);
    pthread_t id;
    pthread_create(&id, &at, held, NULL);
    pthread_attr_destroy(&at);
    [c addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil queue:nil usingBlock:^(NSNotification *n) { mac_out_picked++; }];
}

/* ---- which ---- */
static mac_link_t kind(AVAudioSessionPortDescription *p)
{
    NSString *t = p.portType;
    if ([t isEqualToString:AVAudioSessionPortBluetoothA2DP] || [t isEqualToString:AVAudioSessionPortBluetoothHFP] || [t isEqualToString:AVAudioSessionPortBluetoothLE]) return MAC_BLUETOOTH;
    return [t isEqualToString:AVAudioSessionPortUSBAudio] ? MAC_USB : MAC_BUILT_IN;
}
static AVAudioSessionPortDescription *output(void) { return AVAudioSession.sharedInstance.currentRoute.outputs.firstObject; }
bool mac_device(bool in, char uid[128]) { (void)in; uid[0] = 0; return false; }      /* always the one iOS has */
void mac_device_dead(bool in) { (void)in; }

static NSArray<AVAudioSessionPortDescription *> *s_in;  /* as listed last */
int mac_inputs(const char *name[MAC_INPUTS], int *in_use)                            /* the display is locked */
{
    static char text[MAC_INPUTS][64];
    AVAudioSession *a = AVAudioSession.sharedInstance;
    s_in = a.availableInputs;                           /* none while nothing listens: then the phone's */
    NSString *now = a.preferredInput.UID ?: a.currentRoute.inputs.firstObject.UID;
    *in_use = 0;
    name[0] = "iPhone Microphone";
    for (int i = 0; i < (int)s_in.count && i < MAC_INPUTS; i++) {
        strlcpy(text[i], s_in[(NSUInteger)i].portName.UTF8String, sizeof text[i]);
        name[i] = text[i];
        if ([s_in[(NSUInteger)i].UID isEqualToString:now]) *in_use = i;
    }
    return s_in.count ? (int)MIN(s_in.count, MAC_INPUTS) : 1;
}
void mac_input_pick(int i)
{
    if (i < 0 || i >= (int)s_in.count) return;
    NSError *e = nil;
    if (![AVAudioSession.sharedInstance setPreferredInput:s_in[(NSUInteger)i] error:&e]) ESP_LOGW(TAG, "input: %s", e.localizedDescription.UTF8String);
}
mac_link_t mac_link(bool in, int i) { return !in ? kind(output()) : i >= 0 && i < (int)s_in.count ? kind(s_in[(NSUInteger)i]) : MAC_BUILT_IN; }
void mac_bluetooth_settings(void) { ios_route_picker(); }

/* build.sh leads these calls of the deck's here, as in the Mac app */
void mac_pick_speaker(const td_peer_t *p, int n);
void mac_pick_speaker(const td_peer_t *p, int n) { ui_pick_speaker(p, n); }
esp_err_t mac_td_post(td_event_id_t id, const void *data, size_t len);
esp_err_t mac_td_post(td_event_id_t id, const void *data, size_t len)
{
    if (id == TD_EVT_UI_FIND_SPEAKER) { ios_route_picker(); return ESP_OK; }
    return td_post(id, data, len);
}
void mac_ui_label(lv_obj_t *l, const char *s);
void mac_ui_label(lv_obj_t *l, const char *s)
{
    if (strcmp(s, "This device")) { ui_label(l, s); return; }
    @autoreleasepool {
        AVAudioSessionPortDescription *p = output();
        ui_label(l, !p || [p.portType isEqualToString:AVAudioSessionPortBuiltInSpeaker] ? "iPhone Speaker" : p.portName.UTF8String);
    }
}

/* ---- how late it is heard, and how loud ---- */
uint32_t mac_out_delay_ms(void);
uint32_t mac_out_delay_ms(void)
{
    static _Atomic uint32_t ms = SND_KEEP_MS + SND_AHEAD_MS + 30;
    static _Atomic int64_t at = -1000000;
    const int64_t t = esp_timer_get_time();
    if (t - at < 500000) return ms;                     /* asked for every bit of sound */
    at = t;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{      /* iOS may take its time to answer, and the song must go on */
        AVAudioSession *a = AVAudioSession.sharedInstance;
        const double sum = SND_KEEP_MS + SND_AHEAD_MS + (a.outputLatency + a.IOBufferDuration) * 1000;
        ms = sum > 600 ? 600 : (uint32_t)sum;
    });
    return ms;
}
uint8_t mac_volume_get(const vol_of_t *of);
uint8_t mac_volume_get(const vol_of_t *of) { return of->kind == VOL_BOARD ? (uint8_t)lroundf(AVAudioSession.sharedInstance.outputVolume * 127) : volume_get(of); }
void mac_spk_volume(uint8_t v);
void mac_spk_volume(uint8_t v)                          /* the phone's own, as its buttons set it */
{
    spk_out_volume(127);
    if ((uint8_t)lroundf(AVAudioSession.sharedInstance.outputVolume * 127) != v) ios_volume((float)v / 127);
}
