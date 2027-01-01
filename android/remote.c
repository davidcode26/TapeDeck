/* What plays, for Android's notification and lock screen (java/tapedeck/Player.java), and their buttons and those of headphones: to the deck they
 * are a speaker's, as in the Apple apps (mac/remote.m). And the phone's own volume. */
#include "android.h"
#include "chip.h"
#include "mac.h"
#include "app/app_events.h"
#include "app/app_state.h"
#include "app/volume.h"
#include "audio/spk_out.h"
#include "bt/bt_avrc_play.h"
#include "play/player.h"

static jclass s_player;
static jmethodID s_track, s_state, s_pos, s_art, s_loud, s_louder;

static bool failed(JNIEnv *e) { if (!(*e)->ExceptionCheck(e)) return false; (*e)->ExceptionDescribe(e); (*e)->ExceptionClear(e); return true; }
static jbyteArray bytes(JNIEnv *e, const void *p, size_t n)     /* text, too: Java's own way from C knows no letters beyond 16 bits */
{
    jbyteArray a = (*e)->NewByteArray(e, (jsize)n);
    if (a) (*e)->SetByteArrayRegion(e, a, 0, (jsize)n, p);
    return a;
}
static void heard(void *arg, esp_event_base_t b, int32_t id, void *data)
{
    (void)arg; (void)b;
    JNIEnv *e = id == TD_EVT_PLAYBACK_TRACK || id == TD_EVT_PLAYBACK_STATE || id == TD_EVT_PLAYBACK_POS ? and_java() : NULL;
    if (!e) return;
    if (id == TD_EVT_PLAYBACK_TRACK) {
        const td_now_playing_t *n = data;
        const char *name = n->title[0] ? n->title : n->album;
        jbyteArray t = bytes(e, name, strlen(name)), a = bytes(e, n->artist, strlen(n->artist)), l = bytes(e, n->album, strlen(n->album));
        (*e)->CallStaticVoidMethod(e, s_player, s_track, (jint)n->id, t, a, l, (jint)(n->radio ? -1 : (int)n->duration_ms));
        (*e)->DeleteLocalRef(e, t); (*e)->DeleteLocalRef(e, a); (*e)->DeleteLocalRef(e, l);
    } else if (id == TD_EVT_PLAYBACK_STATE) (*e)->CallStaticVoidMethod(e, s_player, s_state, (jint)*(const td_play_state_t *)data, (jint)player_position_ms());
    else (*e)->CallStaticVoidMethod(e, s_player, s_pos, (jint)*(const uint32_t *)data);
    failed(e);
}
void bt_avrc_play_set_art(const uint8_t *img, size_t len, uint32_t id)       /* the player has found the cover */
{
    JNIEnv *e = s_player ? and_java() : NULL;
    if (!e) return;
    jbyteArray a = img ? bytes(e, img, len) : NULL;
    (*e)->CallStaticVoidMethod(e, s_player, s_art, (jint)id, a);
    failed(e);
    if (a) (*e)->DeleteLocalRef(e, a);
}

/* From Android: a button, a call, headphones pulled out */
JNIEXPORT void JNICALL Java_tapedeck_Player_press(JNIEnv *env, jclass c, jint what)
{
    (void)env; (void)c;
    static const td_key_t keys[] = { TD_KEY_PLAY, TD_KEY_PAUSE, TD_KEY_FF, TD_KEY_REW };      /* Player.java: PLAY ... */
    if (!mac_ready || what < 0 || what >= (int)(sizeof keys / sizeof *keys)) return;
    const td_key_t k = keys[what];
    if (k == TD_KEY_PLAY && app_state_get() == DECK_STOPPED) { td_key(k, false); return; }
    const td_key_event_t e = { .key = k };
    td_post(TD_EVT_SPEAKER_REMOTE, &e, sizeof e);
}

/* ---- how loud ---- "This device" is as loud as the phone is, and what the deck sets is the phone's. 0..127 */
uint8_t mac_volume_get(const vol_of_t *of);
uint8_t mac_volume_get(const vol_of_t *of)
{
    JNIEnv *e = of->kind == VOL_BOARD ? and_java() : NULL;
    if (!e) return volume_get(of);
    const jint v = (*e)->CallStaticIntMethod(e, s_player, s_loud);
    return failed(e) ? volume_get(of) : (uint8_t)v;
}
void mac_spk_volume(uint8_t v);
void mac_spk_volume(uint8_t v)
{
    spk_out_volume(127);
    JNIEnv *e = and_java();
    if (e) { (*e)->CallStaticVoidMethod(e, s_player, s_louder, (jint)v); failed(e); }
}

void and_remote_load(JNIEnv *e)
{
    jclass c = (*e)->FindClass(e, "tapedeck/Player");
    s_track = (*e)->GetStaticMethodID(e, c, "track", "(I[B[B[BI)V");
    s_state = (*e)->GetStaticMethodID(e, c, "state", "(II)V");
    s_pos = (*e)->GetStaticMethodID(e, c, "at", "(I)V");
    s_art = (*e)->GetStaticMethodID(e, c, "art", "(I[B)V");
    s_loud = (*e)->GetStaticMethodID(e, c, "loud", "()I");
    s_louder = (*e)->GetStaticMethodID(e, c, "louder", "(I)V");
    s_player = (*e)->NewGlobalRef(e, c);
}
static void *listen(void *arg)
{
    while (!mac_ready) usleep(50000);
    td_subscribe(ESP_EVENT_ANY_ID, heard, NULL);
    return arg;
}
void and_remote_start(void) { pthread_t id; if (!pthread_create(&id, NULL, listen, NULL)) pthread_detach(id); }
