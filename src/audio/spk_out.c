#include "audio/spk_out.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include "audio/voice_mix.h"
#include "board/board.h"
#include "audiofiles/chan_mix.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <string.h>
#include "esp_timer.h"

static const char *TAG = "speaker";

#define STEP   VM_STEP                      /* 10 ms */
#define BYTES  (STEP * 4)
#ifndef SPK_QUEUE_MS                        /* the iPhone app has more, see ios/lib.sh */
#define SPK_QUEUE_MS 100
#endif
#define QUEUE  (SPK_QUEUE_MS / 10 * BYTES)  /* of music */
#define FIRST  (4 * BYTES)                  /* 40 ms */
#define PREAMP 21.5f                        /* dB, the board's microphones for singing close to them */

static SemaphoreHandle_t s_lock;            /* start, stop, select: player and controller */
static SemaphoreHandle_t s_done;
static SemaphoreHandle_t s_turn;            /* whoever takes music out of the queue */
static vm_t *s_vm;                          /* these once and for all: nothing to run out of later */
static int16_t *s_in, *s_out, *s_one;
#if defined(ESP_PLATFORM) && configGENERATE_RUN_TIME_STATS
/* The stutter hunt: when a write to the codec took far too long, who had the processors meanwhile, how long the I2S went
 * without an interrupt, and how much memory was asked for. Only in a build with FreeRTOS' run-time statistics */
#include "app/psram.h"
#include "esp_memory_utils.h"
#define WHO_MAX 48
typedef struct { TaskHandle_t h; uint32_t ran; } ran_t;
static ran_t s_ran[2][WHO_MAX] IN_PSRAM;        /* the two looks before this one */
static TaskStatus_t s_look[WHO_MAX] IN_PSRAM;
static uint32_t s_rans[2];
static int64_t s_ran_at[2];
static _Atomic uint32_t s_allocs[2], s_frees;   /* inside the chip, in PSRAM */
static bool s_stalled;
static int64_t s_said;
__attribute__((weak)) uint32_t board_i2s_gap_ms(void) { return 0; }
void esp_heap_trace_alloc_hook(void *p, size_t size, uint32_t caps) { (void)size; (void)caps; s_allocs[!esp_ptr_internal(p)]++; }
void esp_heap_trace_free_hook(void *p) { (void)p; s_frees++; }
/* Every 5 ms while a write is going on, from the timer task, which outranks all of ours: is the speaker's task waiting for
 * something (blocked) or only for the processor (ready), and at what priority does the drawing task run just then */
static TaskHandle_t s_me, s_draws;
static _Atomic bool s_writing;
static _Atomic uint32_t s_seen_ready, s_seen_blocked, s_seen_other, s_draw_prio;
static uint32_t s_was[4];                       /* of the write that stalled: ready, blocked, other, the drawing task's highest priority */
static void peek(void *arg)
{
    (void)arg;
    if (!s_writing || !s_me) return;
    const eTaskState st = eTaskGetState(s_me);
    if (st == eReady || st == eRunning) s_seen_ready++; else if (st == eBlocked) s_seen_blocked++; else s_seen_other++;
    if (!s_draws) s_draws = xTaskGetHandle("taskLVGL");
    const uint32_t pr = s_draws ? (uint32_t)uxTaskPriorityGet(s_draws) : 0;
    if (pr > s_draw_prio) s_draw_prio = pr;
}
static void peek_start(void)
{
    s_me = xTaskGetCurrentTaskHandle();
    esp_timer_handle_t t;
    const esp_timer_create_args_t a = { .callback = peek, .name = "peek" };
    if (esp_timer_create(&a, &t) == ESP_OK) esp_timer_start_periodic(t, 5000);
}
static void who_ran(uint32_t wrote_ms)
{
    static char line[2][160] IN_PSRAM;
    const uint32_t n = uxTaskGetSystemState(s_look, WHO_MAX, NULL);
    const int64_t now = esp_timer_get_time();
    if (s_stalled && now - s_said > 1000000 && s_rans[0]) {
        s_said = now;
        int at[2] = { 0, 0 };
        line[0][0] = line[1][0] = 0;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t was = 0;
            bool had = false;
            for (uint32_t k = 0; k < s_rans[0] && !had; k++) if (s_ran[0][k].h == s_look[i].xHandle) { was = s_ran[0][k].ran; had = true; }
            const uint32_t ms = (uint32_t)(s_look[i].ulRunTimeCounter - was) / 1000;
            if (ms < 3) continue;
            const int c = s_look[i].xCoreID == 1;
            if (at[c] < (int)sizeof line[c] - 28) at[c] += snprintf(line[c] + at[c], sizeof line[c] - (size_t)at[c], " %s%s %u", s_look[i].pcTaskName, s_look[i].xCoreID > 1 ? "*" : "", (unsigned)ms);
        }
        ESP_LOGW("speaker", "a write to the codec took %u ms. In the %u ms around it, core 0:%s; core 1:%s. Longest without an I2S interrupt %u ms; memory asked for %u times inside the chip, %u in PSRAM, given back %u",
                 (unsigned)wrote_ms, (unsigned)((now - s_ran_at[0]) / 1000), line[0], line[1], (unsigned)board_i2s_gap_ms(),
                 (unsigned)atomic_exchange(&s_allocs[0], 0), (unsigned)atomic_exchange(&s_allocs[1], 0), (unsigned)atomic_exchange(&s_frees, 0));
        ESP_LOGW("speaker", "during that write, looked at every 5 ms: its task was ready %u times, blocked %u, other %u; the drawing task ran at priority %u at most (its own is 4, the speaker's 16)",
                 (unsigned)s_was[0], (unsigned)s_was[1], (unsigned)s_was[2], (unsigned)s_was[3]);
    }
    if (!s_stalled) { atomic_store(&s_allocs[0], 0); atomic_store(&s_allocs[1], 0); atomic_store(&s_frees, 0); board_i2s_gap_ms(); }
    s_stalled = false;
    memcpy(s_ran[0], s_ran[1], sizeof s_ran[0]);
    s_rans[0] = s_rans[1];
    s_ran_at[0] = s_ran_at[1];
    for (uint32_t i = 0; i < n; i++) s_ran[1][i] = (ran_t){ s_look[i].xHandle, s_look[i].ulRunTimeCounter };
    s_rans[1] = n;
    s_ran_at[1] = now;
}
#define WHO_RAN 1
#endif
static _Atomic int s_loud;                  /* spk_out_loudest */
static _Atomic uint32_t s_slow[3];           /* see spk_out_slowest */
static cm_t *s_cm;                          /* only where the output isn't stereo */
static uint8_t *s_raw;                      /* 10 ms of the USB microphone, up to 32 channels: in PSRAM */
static StreamBufferHandle_t s_music;
static _Atomic bool s_selected, s_running, s_singing;
static _Atomic uint8_t s_vol = 90, s_level = 50;
static _Atomic sing_t s_sing;
static _Atomic bool s_echo;

bool spk_out_present(void) { return board_codec() != NULL; }
bool spk_out_selected(void) { return s_selected; }
bool spk_out_running(void) { return s_running; }
bool spk_out_singing(void) { return s_singing; }

/* The USB microphone runs on its own clock: usb_task's queue is emptied here, voice_mix evens it out. */
static void usb_reader(void *arg)
{
    vm_t *vm = arg;
    while (vm_usb_wanted(vm)) {
        if (usb_mic_read_raw(s_raw) == ESP_OK) vm_usb_push(vm, s_raw);
        else if (!usb_mic_ready()) break;                    /* unplugged: the music goes on */
    }
    vm_usb_gone(vm);
    vTaskDelete(NULL);
}

#ifdef ESP_PLATFORM
#define NOW_US() esp_timer_get_time()
#else
#define NOW_US() ((int64_t)0)                /* the tests and the apps time nothing here */
#endif
static void mix_task(void *arg)
{
    vm_t *vm = arg;
    esp_codec_dev_handle_t dev = board_codec();
    int16_t *in = s_in, *out = s_out;
    sing_t mic = SING_OFF;
    int vol = -1, held = 0;
    bool hold = true;
    memset(out, 0, BYTES);
    for (int i = 0; i < 2; i++) esp_codec_dev_write(dev, out, BYTES);      /* what may go wrong elsewhere: 20 ms */
    while (s_running) {
        if (mic == SING_USB && !vm_usb_wanted(vm)) {                       /* unplugged: until asked again */
            vm_usb_close(vm);
            usb_mic_stop();
            sing_t was = mic;
            atomic_compare_exchange_strong(&s_sing, &was, SING_OFF);
            mic = SING_OFF;
        }
        if (vol != s_vol) { vol = s_vol; esp_codec_dev_set_out_vol(dev, vol * 100 / 127); }
        if (mic != s_sing) {
            if (mic == SING_USB) { vm_usb_close(vm); usb_mic_stop(); }
            mic = s_sing;
            wav_fmt_t f;
            if (mic == SING_BOARD) esp_codec_dev_set_in_gain(dev, PREAMP);
            if (mic == SING_USB) {
                bool ok = usb_mic_ready() && usb_mic_start_raw(SPK_RATE, &f) == ESP_OK;
                /* one that has nothing as slow as 48 kHz runs faster: does 10 ms of it still fit? */
                if (ok && !(f.rate / 100 * wav_frame_bytes(&f) <= STEP * UA_MAX_FRAME && vm_usb_open(vm, &f) && xTaskCreatePinnedToCore(usb_reader, "sing", 3072, vm, 15, NULL, 0) == pdPASS)) {
                    vm_usb_gone(vm); vm_usb_close(vm); usb_mic_stop(); ok = false;
                }
                if (!ok) {
                    ESP_LOGW(TAG, "no USB microphone to sing into");
                    atomic_compare_exchange_strong(&s_sing, &mic, SING_OFF);
                    mic = SING_OFF;
                }
            }
        }
        s_singing = mic == SING_BOARD || (mic == SING_USB && vm_usb_wanted(vm));
        /* reading sets the pace: the speaker and the microphones share a clock */
        const int64_t t0 = NOW_US();
        if (esp_codec_dev_read(dev, in, BYTES) != ESP_CODEC_DEV_OK) { memset(in, 0, BYTES); vTaskDelay(pdMS_TO_TICKS(10)); }
        const int64_t t1 = NOW_US();
        xSemaphoreTake(s_turn, portMAX_DELAY);
        /* the first music waits until there is some more of it: it was played alone, and then nothing until the next was decoded */
        if (hold && (xStreamBufferBytesAvailable(s_music) >= FIRST || (xStreamBufferBytesAvailable(s_music) && ++held > 5))) hold = false;
        size_t got = hold ? 0 : xStreamBufferReceive(s_music, out, BYTES, 0);
        memset((uint8_t *)out + got, 0, BYTES - got);
        vm_mix(vm, out, mic == SING_BOARD ? in : NULL, s_level, s_echo);
        if (s_cm) {                                                        /* one speaker: all of it on both of the codec's slots */
            cm_run(s_cm, out, STEP, s_one);
            for (int i = 0; i < STEP; i++) out[2 * i] = out[2 * i + 1] = s_one[i];
        }
        int most = s_loud;
        for (int i = 0; i < 2 * STEP; i++) { const int v = out[i] < 0 ? -out[i] : out[i]; if (v > most) most = v; }
        s_loud = most;
        const int64_t t2 = NOW_US();
#ifdef WHO_RAN
        if (!s_me) peek_start();
        s_seen_ready = s_seen_blocked = s_seen_other = s_draw_prio = 0;
        s_writing = true;
        esp_codec_dev_write(dev, out, BYTES);
        s_writing = false;
#else
        esp_codec_dev_write(dev, out, BYTES);
#endif
        xSemaphoreGive(s_turn);
        const int64_t t3 = NOW_US();           /* the longest each step took, for spk_out_slowest: 10 ms a turn is right */
        const uint32_t d[3] = { (uint32_t)(t1 - t0) / 1000, (uint32_t)(t2 - t1) / 1000, (uint32_t)(t3 - t2) / 1000 };
        for (int i = 0; i < 3; i++) if (d[i] > s_slow[i]) s_slow[i] = d[i];
#ifdef WHO_RAN
        static uint32_t turn, worst;
        if (d[2] > 40) {
            s_stalled = true;
            if (d[2] > worst) { worst = d[2]; s_was[0] = s_seen_ready; s_was[1] = s_seen_blocked; s_was[2] = s_seen_other; s_was[3] = s_draw_prio; }
        }
        if (++turn % 10 == 0 || d[2] > 40) { who_ran(worst); if (!s_stalled) worst = 0; }
#endif
    }
    if (mic == SING_USB) { vm_usb_close(vm); usb_mic_stop(); }
    s_singing = false;
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

static void stop(void)                      /* lock held */
{
    if (!s_running) return;
    s_running = false;
    xSemaphoreTake(s_done, portMAX_DELAY);
    esp_codec_dev_close(board_codec());
}

static bool ready(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_done) s_done = xSemaphoreCreateBinary();
    if (!s_turn) s_turn = xSemaphoreCreateMutex();
    if (!s_music) s_music = xStreamBufferCreateWithCaps(QUEUE, 1, MALLOC_CAP_SPIRAM);
    if (!s_vm) s_vm = vm_create();
    if (!s_in) s_in = heap_caps_malloc(BYTES, MALLOC_CAP_INTERNAL);
    if (!s_out) s_out = heap_caps_malloc(BYTES, MALLOC_CAP_INTERNAL);
    if (!s_raw) s_raw = heap_caps_malloc(STEP * UA_MAX_FRAME, MALLOC_CAP_SPIRAM);
    if (BOARD_SPK_CHANNELS != 2 && !s_cm) {
        if (!s_one) s_one = heap_caps_malloc(BYTES / 2, MALLOC_CAP_INTERNAL);
        cm_t *c = s_one ? heap_caps_malloc(sizeof *c, MALLOC_CAP_SPIRAM) : NULL;
        if (!c) return false;
        cm_map_t in, to;
        cm_default(&in, 2);
        cm_default(&to, BOARD_SPK_CHANNELS);
        cm_setup(c, &in, &to, SPK_RATE);
        s_cm = c;
    }
    return s_lock && s_done && s_turn && s_music && s_vm && s_in && s_out && s_raw;
}

void spk_out_select(bool on)
{
    if (!on && !s_lock) return;             /* never used: takes no memory */
    if (!ready()) { ESP_LOGE(TAG, "no memory"); return; }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_selected = on && spk_out_present();
    if (!s_selected) stop();
    xSemaphoreGive(s_lock);
}

bool spk_out_start(void)
{
    if (!s_selected) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_running) mic_ear(NULL);          /* one codec for both */
    if (s_selected && !s_running) {
        esp_codec_dev_sample_info_t fs = { .bits_per_sample = 16, .channel = 2, .sample_rate = SPK_RATE };
        bool open = esp_codec_dev_open(board_codec(), &fs) == ESP_CODEC_DEV_OK;
        vm_reset(s_vm);
        xStreamBufferReset(s_music);
        s_running = open;
        if (open && xTaskCreatePinnedToCore(mix_task, "speaker", 5120, s_vm, 16, NULL, 0) != pdPASS) s_running = false;
        if (!s_running) {
            ESP_LOGE(TAG, "the speaker didn't start");
            if (open) esp_codec_dev_close(board_codec());
        }
    }
    bool ok = s_running;
    xSemaphoreGive(s_lock);
    return ok;
}

void spk_out_stop(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    stop();
    xSemaphoreGive(s_lock);
}

/* ms, the longest since last asked: reading the codec, mixing, writing to it */
void spk_out_slowest(uint32_t ms[3]) { for (int i = 0; i < 3; i++) ms[i] = atomic_exchange(&s_slow[i], 0); }
int spk_out_loudest(void) { return atomic_exchange(&s_loud, 0); }
static _Atomic uint32_t s_waited;            /* ms spent waiting for room in the queue */
uint32_t spk_out_waited_ms(void) { return atomic_exchange(&s_waited, 0); }

bool spk_out_write(const int16_t *b, size_t frames)
{
    const uint8_t *p = (const uint8_t *)b;
    for (size_t n = frames * 4; n;) {
        if (!s_running) return false;
        size_t k = xStreamBufferSpacesAvailable(s_music) & ~(size_t)3;       /* whole frames: half of one would swap the channels */
        if (k > n) k = n;
        if (!k) { vTaskDelay(pdMS_TO_TICKS(5)); s_waited += 5; continue; }
        k = xStreamBufferSend(s_music, p, k, 0);
        p += k;
        n -= k;
    }
    return true;
}

#ifdef TD_ON_A_MAC
size_t mac_out_back(int16_t *old, size_t want, size_t *got);              /* mac/sound.c has a store of its own */
#endif
int32_t spk_out_swap(int16_t *old, size_t want, void (*cross)(size_t got), const int16_t *fresh, size_t frames)
{
    if (!s_lock) return -1;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_running) { xSemaphoreGive(s_lock); return -1; }
    xSemaphoreTake(s_turn, portMAX_DELAY);
    size_t got = 0, back = 0, k;
#ifdef TD_ON_A_MAC
    if (!s_singing) back = mac_out_back(old, want, &got);                  /* a voice in it can't be sung again */
#endif
    if (got < want) {
        k = xStreamBufferReceive(s_music, old + got * 2, (want - got) * 4, 0) / 4;
        got += k;
        back += k;
    }
    back += (QUEUE - xStreamBufferSpacesAvailable(s_music)) / 4;
    xStreamBufferReset(s_music);
    cross(got);
    xStreamBufferSend(s_music, fresh, (frames * 4 < QUEUE ? frames * 4 : QUEUE), 0);
    xSemaphoreGive(s_turn);
    xSemaphoreGive(s_lock);
    return (int32_t)back;
}

void spk_out_volume(uint8_t v) { s_vol = v > 127 ? 127 : v; }

void spk_out_sing(sing_t mic, uint8_t level, bool echo)
{
    s_level = level > 100 ? 100 : level;
    s_echo = echo;
    s_sing = mic;
}
