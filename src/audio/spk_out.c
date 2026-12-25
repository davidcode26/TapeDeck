#include "audio/spk_out.h"
#include "audio/deck_sounds.h"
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

static const char *TAG = "speaker";

#define STEP   VM_STEP                      /* 10 ms */
#define BYTES  (STEP * 4)
#ifndef SPK_QUEUE_MS                        /* the iPhone app has more, see ios/lib.sh */
#define SPK_QUEUE_MS 100
#endif
#define QUEUE  (SPK_QUEUE_MS / 10 * BYTES)  /* of music */
#define PREAMP 21.5f                        /* dB, the board's microphones for singing close to them */

static SemaphoreHandle_t s_lock;            /* start, stop, select: player and controller */
static SemaphoreHandle_t s_done;
static SemaphoreHandle_t s_turn;            /* whoever takes music out of the queue */
static vm_t *s_vm;                          /* these once and for all: nothing to run out of later */
static int16_t *s_in, *s_out, *s_one;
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

static void mix_task(void *arg)
{
    vm_t *vm = arg;
    esp_codec_dev_handle_t dev = board_codec();
    int16_t *in = s_in, *out = s_out;
    sing_t mic = SING_OFF;
    int vol = -1;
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
        if (esp_codec_dev_read(dev, in, BYTES) != ESP_CODEC_DEV_OK) { memset(in, 0, BYTES); vTaskDelay(pdMS_TO_TICKS(10)); }
        xSemaphoreTake(s_turn, portMAX_DELAY);
        size_t got = xStreamBufferReceive(s_music, out, BYTES, 0);
        memset((uint8_t *)out + got, 0, BYTES - got);
        vm_mix(vm, out, mic == SING_BOARD ? in : NULL, s_level, s_echo);
        if (s_cm) {                                                        /* one speaker: all of it on both of the codec's slots */
            cm_run(s_cm, out, STEP, s_one);
            for (int i = 0; i < STEP; i++) out[2 * i] = out[2 * i + 1] = s_one[i];
        }
        esp_codec_dev_write(dev, out, BYTES);
        xSemaphoreGive(s_turn);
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
    deck_sounds_hold(false);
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
    if (s_selected && !s_running && deck_sounds_hold(true)) {
        esp_codec_dev_sample_info_t fs = { .bits_per_sample = 16, .channel = 2, .sample_rate = SPK_RATE };
        bool open = esp_codec_dev_open(board_codec(), &fs) == ESP_CODEC_DEV_OK;
        vm_reset(s_vm);
        xStreamBufferReset(s_music);
        s_running = open;
        if (open && xTaskCreatePinnedToCore(mix_task, "speaker", 5120, s_vm, 16, NULL, 0) != pdPASS) s_running = false;
        if (!s_running) {
            ESP_LOGE(TAG, "the speaker didn't start");
            if (open) esp_codec_dev_close(board_codec());
            deck_sounds_hold(false);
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

bool spk_out_write(const int16_t *b, size_t frames)
{
    const uint8_t *p = (const uint8_t *)b;
    for (size_t n = frames * 4; n;) {
        if (!s_running) return false;
        size_t k = xStreamBufferSpacesAvailable(s_music) & ~(size_t)3;       /* whole frames: half of one would swap the channels */
        if (k > n) k = n;
        if (!k) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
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
