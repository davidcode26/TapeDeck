/* work/hearing.h on Android: when the model may run. songparts/net.h runs it, on the phone's processor. It stays in the app's package, uncompressed */
#ifdef TD_HEARING
#define _GNU_SOURCE                                          /* for the cores */
#include "work/hearing.h"
#include "android.h"
#include "at_once.h"
#include "chip.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "songparts/net.h"
#include "soundcategories/tags.h"
#include "work/listener.h"
#include "work/twins.h"
#include "work/slicer.h"
#include <android/asset_manager_jni.h>
#include <sched.h>
#include <stdatomic.h>
#include <unistd.h>

static const char *TAG = "hearing";
static _Atomic bool s_plugged, s_fine;
static AAssetManager *s_assets;
#ifdef TD_HEAR_AGAIN
static void hearing_again(void);
#endif

/* may: not hot, not saving power. Told at the start and with each change */
JNIEXPORT void JNICALL Java_tapedeck_Deck_power(JNIEnv *e, jclass c, jboolean plugged, jboolean may) { (void)e; (void)c; s_plugged = plugged; s_fine = may; }
JNIEXPORT void JNICALL Java_tapedeck_Deck_assets(JNIEnv *e, jclass c, jobject a)
{
    (void)c;
    if (!s_assets) s_assets = AAssetManager_fromJava(e, (*e)->NewGlobalRef(e, a));
#ifdef TD_HEAR_AGAIN
    hearing_again();
#endif
}

#ifndef TD_HEAR_AGAIN
bool hearing_there(void) { return s_assets != NULL; }
bool hearing_may(void) { return s_assets && s_fine; }
bool hearing_ready(void) { return s_plugged && hearing_may(); }
#else                                                        /* test/again.c listens instead */
bool hearing_there(void) { return false; }
bool hearing_may(void) { return false; }
bool hearing_ready(void) { return false; }
#endif

/* ---- how many songs at once, and where (at_once.h) ---- */
#define HEAT_MS 10000                                        /* Android wants to be asked no more often */
static _Atomic uint32_t s_heard;                             /* stretches */
static uint64_t s_cores;
static const songparts_model_t *s_open;
static at_once_t s_once;
static uint64_t cores(void)
{
    int size[64] = { 0 }, n = (int)sysconf(_SC_NPROCESSORS_CONF);
    if (n > 64) n = 64;
    for (int i = 0; i < n; i++) {
        char p[64];
        snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%d/cpu_capacity", i);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        if (fscanf(f, "%d", &size[i]) != 1) size[i] = 0;
        fclose(f);
    }
    return cores_to_use(size, n, s_once.unit);
}
/* A thread of the listener's, before each stretch: Android gives it all cores again when the phone is locked or the app comes back. Where there are
 * none of its cores now it stays as it is */
static void move(void)
{
    static _Atomic bool told;
    cpu_set_t set, has;
    CPU_ZERO(&set);
    for (int i = 0; i < 64; i++) if (s_cores >> i & 1) CPU_SET(i, &set);
    if (!sched_getaffinity(0, sizeof has, &has) && CPU_EQUAL(&set, &has)) return;
    if (sched_setaffinity(0, sizeof set, &set) && !atomic_exchange(&told, true)) ESP_LOGW(TAG, "the cores stay as they are");
}
int hearing_at_once(void)                                    /* the workbench's task, whose cores nobody has chosen */
{
    static int64_t asked;
    static float heat = NAN;
    static bool light;
    static int was;
    const int64_t now = esp_timer_get_time() / 1000;
    if (!s_open) return 1;                                   /* the first one opens it; what it can use is known then */
    if (!asked || now - asked >= HEAT_MS) { asked = now; heat = and_heat(&light); }
    cpu_set_t set;
    int n = 0;
    if (!sched_getaffinity(0, sizeof set, &set)) for (int i = 0; i < 64; i++) n += CPU_ISSET(i, &set) && s_cores >> i & 1;
    const int k = at_once(&s_once, now, n, heat, light, s_heard);
    if (k != was) ESP_LOGI(TAG, "%d at once from now on: %d cores, heat %.2f%s, %.1f stretches a second by two", k, n, (double)heat, light ? ", slowed down a little" : "", (double)s_once.two);
    was = k;
    return k;
}

static int part(const char *name, off_t *from, off_t *size)
{
    AAsset *a = AAssetManager_open(s_assets, name, AASSET_MODE_RANDOM);
    if (!a) return -1;
    const int fd = AAsset_openFileDescriptor(a, from, size);
    AAsset_close(a);
    return fd;
}
static bool hear(void *arg, const float *spectrum, float *vector)
{
    move();
    const bool ok = ((const songparts_model_t *)arg)->hear(((const songparts_model_t *)arg)->arg, spectrum, vector);
#ifdef TD_HEAR_ALL
    if (s_heard % 100 == 0) ESP_LOGI(TAG, "%u stretches, on core %d", (unsigned)s_heard, sched_getcpu());
#endif
    s_heard++;
    return ok;
}
static songparts_model_t s_mine;
const songparts_model_t *hearing_open(void)
{
    if (s_open) return s_open;
    const int64_t t = esp_timer_get_time();
    off_t at = 0, size = 0, ear_at = 0, ear_size = 0;
    char why[100] = "it isn't in the app";
    const int a = part("ear8.net", &at, &size), b = part("ear.bin", &ear_at, &ear_size);
    if (a >= 0 && b >= 0) s_open = songparts_net_open_at(a, at, (size_t)size, b, ear_at, (size_t)ear_size, TAG_MODEL, why, sizeof why);
    if (a >= 0) close(a);
    if (b >= 0) close(b);
    s_once.unit = !strcmp(songparts_net_uses(), "SME2");
    s_cores = cores();                                       /* before anybody hears: each thread moves only once */
    if (s_open) ESP_LOGI(TAG, "the model is there after %d ms: %s, cores %llx", (int)((esp_timer_get_time() - t) / 1000), songparts_net_uses(), (unsigned long long)s_cores);
    else ESP_LOGE(TAG, "the model doesn't open: %s", why);
#ifndef TD_HEAR_AGAIN                                        /* that one chooses for itself */
    if (s_open) { s_mine = *s_open; s_mine.arg = (void *)(uintptr_t)s_open; s_mine.hear = hear; s_open = &s_mine; }
#endif
    return s_open;
}

/* ---- while the app isn't on the screen (Hear.java) ---- */
static bool counts(uint32_t *done, uint32_t *all, bool *prints)          /* the prints come first. false: nothing is left */
{
    *prints = slicer_count(done, all) && *done < *all;
    if (*prints || (listener_count(done, all) && *done < *all)) return true;
    return *prints = twins_count(done, all) && *done < *all;
}
JNIEXPORT jint JNICALL Java_tapedeck_Hear_left(JNIEnv *e, jclass c)
{
    (void)e; (void)c;
    uint32_t done, all;
    bool prints;
    if (counts(&done, &all, &prints)) return s_plugged ? 2 : 1;          /* hot, it waits until it isn't */
    return s_plugged && (!slicer_count(&done, &all) || !twins_count(&done, &all) || !listener_count(&done, &all)) ? 3 : 0;
}
JNIEXPORT jbyteArray JNICALL Java_tapedeck_Hear_says(JNIEnv *e, jclass c)
{
    (void)c;
    uint32_t done = 0, all = 0;
    bool prints = false;
    char s[80] = "Looking at your library";
    if (counts(&done, &all, &prints)) snprintf(s, sizeof s, "%s%u of %u songs", prints ? "AudioPrints of " : "", (unsigned)done, (unsigned)all);
    const jsize n = (jsize)strlen(s);
    jbyteArray a = (*e)->NewByteArray(e, n);
    if (a) (*e)->SetByteArrayRegion(e, a, 0, n, (const jbyte *)s);
    return a;
}
#ifndef TD_HEAR_AGAIN
void hearing_close(void) { s_open = NULL; songparts_net_close(); }
#else
void hearing_close(void) { }                                 /* the listener doesn't know who hears */
#include "test/again.c"
#endif
#endif
