/* See jpeg_chip.h */
#include "lib/jpeg_chip.h"
#if defined(ESP_PLATFORM) && !defined(__APPLE__)
#include "soc/soc_caps.h"
#endif

#if (defined(ESP_PLATFORM) && !defined(__APPLE__)) && SOC_JPEG_DECODE_SUPPORTED && SOC_PPA_SUPPORTED
#include "driver/jpeg_decode.h"
#include "driver/ppa.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "jpeg";

#define MOST   (6u * 1024 * 1024)               /* bytes of a decoded picture: 2000 x 2000 where colours are stored for every second point */
#define BAND   16
#define PARTS  16                               /* the scaler's steps: sixteenths */

static jpeg_decoder_handle_t s_dec;
static ppa_client_handle_t   s_ppa;
static SemaphoreHandle_t     s_one;             /* one picture at a time: each takes megabytes */

static bool ready(void)
{
    static bool tried;
    if (!tried) {
        tried = true;
        const jpeg_decode_engine_cfg_t cfg = { .timeout_ms = 3000 };
        const ppa_client_config_t pc = { .oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1 };
        s_one = xSemaphoreCreateMutex();
        if (!s_one || jpeg_new_decoder_engine(&cfg, &s_dec) != ESP_OK) s_dec = NULL;
        if (s_dec && ppa_register_client(&pc, &s_ppa) != ESP_OK) s_ppa = NULL;
        if (!s_dec || !s_ppa) ESP_LOGW(TAG, "the chip's decoder or scaler can't be had: covers are decoded in software");
    }
    return s_dec && s_ppa;
}

typedef struct {
    uint32_t w, h;                              /* of the picture */
    uint32_t across, down;                      /* what the decoder fills: whole blocks, 8 or 16 points a side by how the colours are stored */
    jpeg_dec_output_format_t out;               /* as the file has them */
    ppa_srm_color_mode_t in;                    /* the same, in the scaler's words */
    size_t bytes;
} shape_t;

static bool shape(const uint8_t *jpeg, size_t len, shape_t *s)
{
    jpeg_decode_picture_info_t i;
    if (!jpeg || len < 4 || jpeg_decoder_get_info(jpeg, (uint32_t)len, &i) != ESP_OK || i.width < 2 || i.height < 2) return false;
    uint32_t bw, bh;
    switch (i.sample_method) {
    case JPEG_DOWN_SAMPLING_YUV422: bw = 16; bh = 8;  s->out = JPEG_DECODE_OUT_FORMAT_YUV422; s->in = PPA_SRM_COLOR_MODE_YUV422_YVYU; break;
    case JPEG_DOWN_SAMPLING_YUV420: bw = 16; bh = 16; s->out = JPEG_DECODE_OUT_FORMAT_YUV420; s->in = PPA_SRM_COLOR_MODE_YUV420; break;
    default: return false;
    }
    s->w = i.width;
    s->h = i.height;
    s->across = (i.width + bw - 1) / bw * bw;
    s->down = (i.height + bh - 1) / bh * bh;
    s->bytes = (size_t)s->across * s->down * (s->out == JPEG_DECODE_OUT_FORMAT_YUV420 ? 3 : 4) / 2;
    return s->bytes <= MOST;
}

bool jpeg_chip_size(const uint8_t *jpeg, size_t len, uint32_t *w, uint32_t *h)
{
    shape_t s;
    if (!ready() || !shape(jpeg, len, &s)) return false;
    *w = s.w;
    *h = s.h;
    return true;
}

bool jpeg_chip_rows(const uint8_t *jpeg, size_t len, uint32_t least, jpeg_rows_fn fn, void *ctx)
{
    shape_t s;
    if (!ready() || !shape(jpeg, len, &s)) return false;
    const uint32_t bw = s.w & ~1u, bh = s.h & ~1u, side = bw < bh ? bw : bh;         /* the scaler wants even numbers of these */
    uint32_t parts = (least * PARTS + side - 1) / side;
    if (parts > PARTS || !least) parts = PARTS;
    if (!parts) parts = 1;
    const uint32_t w = parts == PARTS ? bw : bw * parts / PARTS, h = parts == PARTS ? bh : bh * parts / PARTS;
    if (!w || !h) return false;
    const size_t small_n = ((size_t)w * h * 2 + 127) / 128 * 128;
    const jpeg_decode_memory_alloc_cfg_t in_cfg = { .buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER }, out_cfg = { .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER };
    const jpeg_decode_cfg_t cfg = { .output_format = s.out };
    size_t in_n = 0, out_n = 0;
    uint32_t made = 0;
    uint8_t *in = jpeg_alloc_decoder_mem(len, &in_cfg, &in_n);                 /* its own copy: the decoder wants it where its memory lines begin */
    uint8_t *out = in ? jpeg_alloc_decoder_mem(s.bytes, &out_cfg, &out_n) : NULL;
    uint8_t *small = out ? heap_caps_aligned_calloc(128, 1, small_n, MALLOC_CAP_SPIRAM) : NULL;
    uint8_t *band = small ? heap_caps_malloc((size_t)w * BAND * 3, MALLOC_CAP_SPIRAM) : NULL;
    bool ok = band != NULL;
    if (ok) {
        memcpy(in, jpeg, len);
        xSemaphoreTake(s_one, portMAX_DELAY);
        const int64_t t = esp_timer_get_time();
        ok = jpeg_decoder_process(s_dec, &cfg, in, (uint32_t)len, out, (uint32_t)out_n, &made) == ESP_OK;
        const int64_t t1 = esp_timer_get_time();
        if (ok) {
            const ppa_srm_oper_config_t op = {
                .in = { .buffer = out, .pic_w = s.across, .pic_h = s.down, .block_w = bw, .block_h = bh, .srm_cm = s.in,
                        .yuv_range = PPA_COLOR_RANGE_FULL, .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601 },       /* as JPEG has them */
                .out = { .buffer = small, .buffer_size = (uint32_t)small_n, .pic_w = w, .pic_h = h, .srm_cm = PPA_SRM_COLOR_MODE_RGB565 },
                .rotation_angle = PPA_SRM_ROTATION_ANGLE_0, .scale_x = (float)parts / PARTS, .scale_y = (float)parts / PARTS,
                .alpha_update_mode = PPA_ALPHA_NO_CHANGE, .mode = PPA_TRANS_MODE_BLOCKING,
            };
            ok = ppa_do_scale_rotate_mirror(s_ppa, &op) == ESP_OK;
        }
        xSemaphoreGive(s_one);
        ESP_LOGI(TAG, "%u x %u to %u x %u: %s, %d ms to decode, %d ms to make small", (unsigned)s.w, (unsigned)s.h, (unsigned)w, (unsigned)h,
                 ok ? "done" : "left to the decoder in software", (int)((t1 - t) / 1000), (int)((esp_timer_get_time() - t1) / 1000));
    }
    for (uint32_t top = 0; ok && top < h; top += BAND) {
        const uint32_t rows = h - top < BAND ? h - top : BAND;
        uint8_t *o = band;
        for (uint32_t y = top; y < top + rows; y++) {
            const uint16_t *p = (const uint16_t *)(const void *)(small + (size_t)y * w * 2);
            for (uint32_t x = 0; x < w; x++, o += 3) {
                const uint16_t c = p[x];
                const uint8_t r = (uint8_t)(c >> 11), g = (uint8_t)(c >> 5 & 63), b = (uint8_t)(c & 31);
                o[0] = (uint8_t)(b << 3 | b >> 2); o[1] = (uint8_t)(g << 2 | g >> 4); o[2] = (uint8_t)(r << 3 | r >> 2);
            }
        }
        fn(ctx, band, w, h, top, rows);
    }
    free(band);
    free(small);
    free(out);
    free(in);
    return ok;
}

#elif (defined(ESP_PLATFORM) && !defined(__APPLE__))
bool jpeg_chip_size(const uint8_t *jpeg, size_t len, uint32_t *w, uint32_t *h) { (void)jpeg; (void)len; (void)w; (void)h; return false; }
bool jpeg_chip_rows(const uint8_t *jpeg, size_t len, uint32_t least, jpeg_rows_fn fn, void *ctx) { (void)jpeg; (void)len; (void)least; (void)fn; (void)ctx; return false; }
#endif
