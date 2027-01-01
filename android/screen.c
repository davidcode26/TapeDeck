/* Tape Deck for Android: the display, the finger, the keyboard, and the start. The deck runs in threads of its own, app_main() as on the
 * board. As on the iPhone (ios/main.m) its pages use what the phone's screen is longer than the board's. */
#include "lib/names.h"
#include "android.h"
#include "chip.h"
#include "mac.h"
#include "app/app_state.h"
#include "audio/ear.h"
#include "board/board.h"
#include "net/group.h"
#include "ui/ui.h"
#include "ui/ui_about.h"
#include "ui/ui_find.h"
#include "lvgl.h"
#include "src/indev/lv_indev_private.h"
#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <math.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/stat.h>

int ui_width = 800, ui_tall = 800, ui_own_keys = 320;
_Atomic bool mac_ready;
void app_main(void);

/* ---- calls into Java ---- each goes on to the main thread there (Deck.java) */
static JavaVM *s_vm;
static jclass s_java;
static pthread_key_t s_leaves;
static void leaves(void *vm) { (*(JavaVM *)vm)->DetachCurrentThread(vm); }
JNIEnv *and_java(void)
{
    JNIEnv *e = NULL;
    if ((*s_vm)->GetEnv(s_vm, (void **)&e, JNI_VERSION_1_6) == JNI_OK) return e;
    if ((*s_vm)->AttachCurrentThread(s_vm, &e, NULL) != JNI_OK) return NULL;
    pthread_setspecific(s_leaves, s_vm);                /* Android stops an app whose thread ends without leaving */
    return e;
}
JNIEXPORT void JNICALL Java_tapedeck_Deck_micMay(JNIEnv *e, jclass c, jboolean yes) { (void)e; (void)c; and_mic_may(yes); }
void and_call(const char *name, int v)
{
    JNIEnv *e = and_java();
    if (!e) return;
    (*e)->CallStaticVoidMethod(e, s_java, (*e)->GetStaticMethodID(e, s_java, name, "(I)V"), (jint)v);
    if ((*e)->ExceptionCheck(e)) { (*e)->ExceptionDescribe(e); (*e)->ExceptionClear(e); }
}
float and_heat(bool *light)
{
    JNIEnv *e = and_java();
    *light = false;
    if (!e) return NAN;
    const float h = (*e)->CallStaticFloatMethod(e, s_java, (*e)->GetStaticMethodID(e, s_java, "heat", "()F"));
    if ((*e)->ExceptionCheck(e)) { (*e)->ExceptionDescribe(e); (*e)->ExceptionClear(e); return NAN; }
    *light = h == -2 || h >= 10;                        /* as Deck.java packs it */
    return h == -1 || h == -2 ? NAN : h >= 10 ? h - 10 : h;
}
static char s_called[64];                               /* said before the deck starts */
JNIEXPORT void JNICALL Java_tapedeck_Deck_called(JNIEnv *e, jclass c, jbyteArray name)
{
    (void)c;
    const jsize n = (*e)->GetArrayLength(e, name);
    (*e)->GetByteArrayRegion(e, name, 0, n < (jsize)sizeof s_called ? n : (jsize)sizeof s_called - 1, (jbyte *)s_called);
}
void app_device_called(char *out, size_t cap) { snprintf(out, cap, "%s", s_called); }
JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *x)
{
    (void)x;
    s_vm = vm;
    pthread_key_create(&s_leaves, leaves);
    JNIEnv *e;
    if ((*vm)->GetEnv(vm, (void **)&e, JNI_VERSION_1_6) == JNI_OK) { and_remote_load(e); and_take_load(e); and_tls_load(e); }
    return JNI_VERSION_1_6;
}

/* ---- where the deck is in the window ----
 * It is as large as fits beside the camera and the bars. Beyond it, its outermost pixels go on to the edge, and above and below the
 * upright one it is the color of the corner. The window's buffer has the deck's own points, and the phone's display hardware makes it larger. */
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;     /* for all of these */
static struct { int w, h, l, t, r, b, keys; bool big; } s_in;      /* the window; what is taken at its edges; the keyboard, from below */
static ANativeWindow *s_win;
static SemaphoreHandle_t s_draw;
static _Atomic bool s_away = true;

typedef struct { bool fits; float k, x, y; int w, h, ox, oy; } place_t;       /* a deck's point is k of the window's; w, h: the buffer */
static place_t place(void)                              /* s_m held */
{
    place_t p = { 0 };
    if (s_in.w <= 0 || s_in.h <= 0) return p;
    const int side = s_in.l > s_in.r ? s_in.l : s_in.r, room_w = s_in.w - 2 * side, room_h = s_in.h - s_in.t - s_in.b;
    const float kx = (float)room_w / LCD_W, ky = (float)room_h / LCD_H;
    p.k = kx < ky ? kx : ky;
    if (p.k <= 0) return p;
    p.x = side + (room_w - LCD_W * p.k) / 2;
    p.y = s_in.t + (room_h - LCD_H * p.k) / 2;
    p.w = (int)lrintf(s_in.w / p.k);
    p.h = (int)lrintf(s_in.h / p.k);
    p.ox = (int)lrintf(p.x / p.k);
    p.oy = (int)lrintf(p.y / p.k);
    p.fits = s_in.big || (s_in.w <= s_in.h) == mac_up;      /* else Android is turning it just now */
    return p;
}

static inline uint32_t rgba(uint32_t v) { return (v & 0xFF00FF00u) | (v >> 16 & 255) | (v & 255) << 16; }
static void draw(void)
{
    pthread_mutex_lock(&s_m);
    const place_t p = place();
    ANativeWindow_Buffer b;
    if (s_win && p.w && !s_away && !ANativeWindow_setBuffersGeometry(s_win, p.w, p.h, AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM) && !ANativeWindow_lock(s_win, &b, NULL)) {
        const int w = LCD_W, h = LCD_H;
        const bool on = mac_lit && p.fits;
        const uint32_t corner[2] = { rgba(mac_screen[0]), rgba(mac_screen[(size_t)(h - 1) * (size_t)w]) };
        for (int y = 0; y < b.height; y++) {
            uint32_t *to = (uint32_t *)b.bits + (size_t)y * (size_t)b.stride;
            const int at = y - p.oy;
            if (!on || at < 0 || at >= h) {
                const uint32_t c = on ? corner[at >= 0] : 0xFF000000u;
                for (int x = 0; x < b.width; x++) to[x] = c;
                continue;
            }
            const uint32_t *from = mac_screen + (size_t)at * (size_t)w;
            const uint32_t left = rgba(from[0]), right = rgba(from[w - 1]);
            int x = 0;
            for (; x < p.ox && x < b.width; x++) to[x] = left;
            const int skip = x - p.ox, n = w - skip < b.width - x ? w - skip : b.width - x;
            for (int i = 0; i < n; i++) to[x + i] = rgba(from[skip + i]);
            for (x += n; x < b.width; x++) to[x] = right;
        }
        ANativeWindow_unlockAndPost(s_win);
    }
    pthread_mutex_unlock(&s_m);
}
static void draw_task(void *arg) { (void)arg; for (;;) { xSemaphoreTake(s_draw, portMAX_DELAY); draw(); } }
void mac_redraw(void) { if (s_draw && !s_away) xSemaphoreGive(s_draw); }
void mac_turned(void) { and_call("turn", mac_up); }

/* ---- the finger ---- */
static void touch(bool down, float x, float y)
{
    pthread_mutex_lock(&s_m);
    const place_t p = place();
    pthread_mutex_unlock(&s_m);
    if (p.fits) mac_touch(down, (int)((x - p.x) / p.k), (int)((y - p.y) / p.k));
}

/* ---- Android's keyboard ---- */
static _Atomic int s_keys;                              /* OWN_...: what the deck wants */
void ios_keys(int want) { s_keys = want; and_call("keys", want); }
static void keys_high(void)                             /* the upright page ends where it begins. Lying, there is as much room as for the deck's own */
{
    if (!mac_up || !s_keys || !mac_ready) return;
    pthread_mutex_lock(&s_m);
    const place_t p = place();
    const int high = p.fits && s_in.keys ? (int)((p.y + LCD_H * p.k - (float)(s_in.h - s_in.keys)) / p.k) : 0;
    pthread_mutex_unlock(&s_m);
    if (high < 40 || high > 600 || high == ui_own_keys) return;
    nvs_handle_t n;
    if (nvs_open("app", NVS_READWRITE, &n) == ESP_OK) { nvs_set_i32(n, "keys", high); nvs_commit(n); nvs_close(n); }
    board_display_lock(0);
    ui_own_keys = high;
    ui_find_keys();
    board_display_unlock();
}

static bool on_field(float x, float y)                  /* the finger is on what is typed into */
{
    if (!mac_ready || !s_keys) return false;
    pthread_mutex_lock(&s_m);
    const place_t p = place();
    pthread_mutex_unlock(&s_m);
    if (!p.fits) return false;
    lv_point_t at = { (int32_t)((x - p.x) / p.k), (int32_t)((y - p.y) / p.k) };
    board_display_lock(0);
    lv_obj_t *o = lv_indev_search_obj(lv_layer_top(), &at);
    if (!o) o = lv_indev_search_obj(lv_screen_active(), &at);
    while (o && !lv_obj_check_type(o, &lv_textarea_class)) o = lv_obj_get_parent(o);
    board_display_unlock();
    return o != NULL;
}

/* ---- Android's Back ----
 * It is the page's own button for that: the topmost one that says so. Nothing on the library's list says so, and there it leaves the app. */
static bool says_back(const char *s)
{
    static const char *const all[] = { "BACK", "CLOSE", "CANCEL", "KEEP IT", "NOT NOW", "NO", "LIBRARY" };
    if (!strncmp(s, LV_SYMBOL_LEFT "  ", strlen(LV_SYMBOL_LEFT) + 2)) return true;
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) if (!strcmp(s, all[i])) return true;
    return false;
}
static lv_obj_t *back_button(lv_obj_t *o)
{
    if (lv_obj_is_hidden(o)) return NULL;
    if (lv_obj_check_type(o, &lv_label_class)) {
        if (!says_back(lv_label_get_text(o))) return NULL;
        while (o && !lv_obj_is_clickable(o)) o = lv_obj_get_parent(o);
        return o;
    }
    for (int32_t i = (int32_t)lv_obj_get_child_count(o) - 1; i >= 0; i--) {
        lv_obj_t *b = back_button(lv_obj_get_child(o, i));
        if (b) return b;
    }
    return NULL;
}
static bool back(void)
{
    if (!mac_ready) return false;
    if (s_keys) { mac_key(KEY_ESC); return true; }
    board_display_lock(0);
    lv_obj_t *b = back_button(lv_layer_top());
    if (!b) b = back_button(lv_screen_active());
    if (b) lv_obj_send_event(b, LV_EVENT_CLICKED, NULL);
    board_display_unlock();
    return b != NULL;
}

/* ---- what the deck asks of the app ---- */
void mac_says(bool asleep, bool on);
void mac_says(bool asleep, bool on) { if (!asleep) and_call("air", on); }      /* net.c: the deck uses the network, or no longer */
void esp_restart(void) { fprintf(stderr, "restart\n"); exit(0); }
void mac_project_page(void) { and_call("page", 0); }
void mac_guide_page(void) { and_call("page", 1); }
/* No sign of the battery: Android shows it itself. To the deck the phone is plugged in: Android decides when it sleeps */
bool board_battery_read(board_battery_t *o) { (void)o; return false; }

/* ---- start ---- */
static bool s_new, s_started;                           /* the main thread's */
static void about_task(void *arg)                       /* the first time, what this is */
{
    (void)arg;
    while (!mac_ready) vTaskDelay(100);
    vTaskDelay(500);
    board_display_lock(0);
    ui_about_open(lv_screen_active(), mac_project_page, mac_guide_page);
    board_display_unlock();
    vTaskDelete(NULL);
}
static _Atomic bool s_keeps;                            /* it listens to the songs meanwhile (Hear.java) */
JNIEXPORT void JNICALL Java_tapedeck_Hear_keeps(JNIEnv *e, jclass c, jboolean on) { (void)e; (void)c; s_keeps = on; }
static _Atomic bool s_car;                              /* Android Auto or the assistant is connected (Car.java) */
JNIEXPORT void JNICALL Java_tapedeck_Car_with(JNIEnv *e, jclass c, jboolean on) { (void)e; (void)c; s_car = on; }
/* Out of sight and with nothing playing, Android soon stops the whole app, and the others of the group would wait for it: it says goodbye in time */
static void rest_task(void *arg)
{
    (void)arg;
    bool rests = false;
    for (int quiet = 0;; vTaskDelay(1000)) {
        if (!mac_ready) continue;
        quiet = !s_away || app_state_get() == DECK_PLAYING || and_importing() || s_keeps || s_car ? 0 : quiet + 1;
        if (rests == (quiet >= 5)) continue;
        rests = !rests;
        group_rest(rests);
        and_call("rests", rests);
    }
}
static void away_task(void *arg) { (void)arg; while (!mac_ready) vTaskDelay(100); ui_away(s_away); vTaskDelete(NULL); }
/* The deck runs once for as long as the app's process, however often its window comes and goes */
static void start(void)
{
    ui_find_follows = true;
    /* The first window is upright. How wide the deck will be when it lies follows from it: all of the phone but the camera's end, on both sides */
    const int l = s_in.w > s_in.h ? s_in.w : s_in.h, b = s_in.w > s_in.h ? s_in.h : s_in.w;
    const int up = 480 * (l - s_in.t - s_in.b) / b & ~1, wide = 480 * (l - 2 * s_in.t) / b & ~1;
    ui_tall = up < 800 ? 800 : up > LCD_MOST ? LCD_MOST : up;
    ui_width = s_in.big || wide < 800 ? 800 : wide > LCD_MOST ? LCD_MOST : wide;
    fprintf(stderr, "screen: %d x %d, %d above and %d below; the deck is %d wide, and %d high when it is upright\n", s_in.w, s_in.h, s_in.t, s_in.b, ui_width, ui_tall);
    nvs_handle_t n;
    int32_t high;
    if (nvs_open("app", NVS_READONLY, &n) == ESP_OK) { if (nvs_get_i32(n, "keys", &high) == ESP_OK && high >= 40 && high <= 600) ui_own_keys = (int)high; nvs_close(n); }
    s_draw = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(draw_task, "draw", 0, NULL, 5, NULL, 0);
    pthread_t id;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 1 << 20);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_create(&id, &a, (void *(*)(void *))(void *)app_main, NULL);
    pthread_attr_destroy(&a);
    and_remote_start();
    xTaskCreatePinnedToCore(rest_task, "rest", 0, NULL, 2, NULL, 0);
    if (s_new) xTaskCreatePinnedToCore(about_task, "about", 0, NULL, 3, NULL, 0);
}

#define JAVA(ret, name) JNIEXPORT ret JNICALL Java_tapedeck_Deck_##name
static void zone_of(JNIEnv *e, jstring name, jintArray min, void (*f)(const char *, const int *, int64_t), int64_t t)
{
    int m[ZONE_DAYS];
    (*e)->GetIntArrayRegion(e, min, 0, ZONE_DAYS, m);
    const char *n = (*e)->GetStringUTFChars(e, name, NULL);
    f(n, m, t);
    (*e)->ReleaseStringUTFChars(e, name, n);
}
JAVA(void, open)(JNIEnv *e, jclass c, jstring home, jstring docs, jboolean fresh, jstring zone, jintArray min, jlong t)
{
    s_java = (*e)->NewGlobalRef(e, c);
    const char *h = (*e)->GetStringUTFChars(e, home, NULL), *d = (*e)->GetStringUTFChars(e, docs, NULL);
    snprintf(and_docs, sizeof and_docs, "%s", d);
    if (chdir(h)) __android_log_print(ANDROID_LOG_ERROR, "TapeDeck", "no folder: %s", h);
    (*e)->ReleaseStringUTFChars(e, home, h);
    (*e)->ReleaseStringUTFChars(e, docs, d);
    s_new = fresh;
    freopen("log.txt", "w", stderr);
    setvbuf(stderr, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    nvs_flash_init();
    zone_of(e, zone, min, and_zone_start, t);
}
JAVA(void, zone)(JNIEnv *e, jclass c, jstring zone, jintArray min, jlong t) { (void)c; if (mac_ready) zone_of(e, zone, min, and_zone_look, t); }
JAVA(void, size)(JNIEnv *e, jclass c, jint w, jint h, jint l, jint t, jint r, jint b, jint keys, jboolean big)
{
    (void)e; (void)c;
    pthread_mutex_lock(&s_m);
    s_in.w = w; s_in.h = h; s_in.l = l; s_in.t = t; s_in.r = r; s_in.b = b; s_in.keys = keys; s_in.big = big;
    pthread_mutex_unlock(&s_m);
    if (!s_started) { s_started = true; start(); }
    keys_high();
    mac_redraw();
}
JAVA(void, surface)(JNIEnv *e, jclass c, jobject s)
{
    (void)c;
    ANativeWindow *w = s ? ANativeWindow_fromSurface(e, s) : NULL;
    pthread_mutex_lock(&s_m);                           /* once this has returned Android may take the old one away: nobody draws there any more */
    if (s_win) ANativeWindow_release(s_win);
    s_win = w;
    pthread_mutex_unlock(&s_m);
    mac_redraw();
}
JAVA(void, frame)(JNIEnv *e, jclass c) { (void)e; (void)c; mac_frame(); }
JAVA(void, touch)(JNIEnv *e, jclass c, jint what, jfloat x, jfloat y) { (void)e; (void)c; if (what < 0) mac_touch_lost(); else touch(what, x, y); }
JAVA(jboolean, field)(JNIEnv *e, jclass c, jfloat x, jfloat y) { (void)e; (void)c; return on_field(x, y); }
JAVA(void, key)(JNIEnv *e, jclass c, jint k) { (void)e; (void)c; mac_key((uint32_t)k); }
JAVA(jboolean, back)(JNIEnv *e, jclass c) { (void)e; (void)c; return back(); }
JAVA(void, away)(JNIEnv *e, jclass c, jboolean away)
{
    (void)e; (void)c;
    s_away = away;
    if (away) ear_ask(false);                            /* Android would only give it silence now */
    if (mac_ready) { ui_away(away); if (!away) ui_wake(); } else if (s_started) xTaskCreatePinnedToCore(away_task, "away", 0, NULL, 3, NULL, 0);
    mac_redraw();
}
