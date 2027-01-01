#if defined(TAPEDECK_BOARD_KORVO1) || defined(TAPEDECK_BOARD_WS43C)
#include "board/turn.h"
#include "driver/ppa.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

static ppa_client_handle_t s_chip;
static bool s_tried;

uint16_t *turn_stripe(int h, uint32_t *bytes)
{
    *bytes = ((uint32_t)h * TURN_ROWS * 2 + 127) & ~127u;
    return heap_caps_aligned_alloc(128, *bytes, MALLOC_CAP_SPIRAM);
}

/* What is at x, y upright is at y, h - 1 - x on the panel */
typedef struct { uint32_t x, y, w, h; } block_t;
static block_t lying(const lv_area_t *a, int h)
{
    return (block_t){ (uint32_t)a->y1, (uint32_t)(h - 1 - a->x2), (uint32_t)lv_area_get_height(a), (uint32_t)lv_area_get_width(a) };
}
static uint32_t across(const lv_area_t *a) { return lv_draw_buf_width_to_stride((uint32_t)lv_area_get_width(a), LV_COLOR_FORMAT_RGB565) / 2; }

static bool by_chip(ppa_srm_oper_config_t *op, const block_t *b, uint16_t *to, int w, int h)
{
    op->in.srm_cm = op->out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    op->out.buffer = to;
    op->out.buffer_size = (uint32_t)w * (uint32_t)h * 2;
    op->out.pic_w = (uint32_t)w;
    op->out.pic_h = (uint32_t)h;
    op->out.block_offset_x = b->x;
    op->out.block_offset_y = b->y;
    op->scale_x = op->scale_y = 1;
    op->mode = PPA_TRANS_MODE_BLOCKING;
    if (ppa_do_scale_rotate_mirror(s_chip, op) == ESP_OK) return true;
    ESP_LOGW("turn", "the chip can't: from now on the processor turns the picture");
    ppa_unregister_client(s_chip);
    s_chip = NULL;
    return false;
}
/* The engine throws away what the cache has of the rows it writes, so nothing may be left there */
static void written(uint16_t *to, const block_t *b, int w)
{
    esp_cache_msync(to + b->y * (uint32_t)w, b->h * (uint32_t)w * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
}

static bool turn_by_chip(const lv_area_t *a, const uint16_t *from, uint16_t *to, int w, int h)
{
    const block_t b = lying(a, h);
    ppa_srm_oper_config_t op = { .in = { .buffer = from, .pic_w = across(a), .pic_h = b.w, .block_w = b.h, .block_h = b.w },
                                 .rotation_angle = PPA_SRM_ROTATION_ANGLE_90 };      /* against the clock */
    return by_chip(&op, &b, to, w, h);
}
/* In squares, as PSRAM is slow when it is read by columns. check: only whether it is there */
static bool turn_by_hand(const lv_area_t *a, const uint16_t *from, uint16_t *to, int w, int h, bool check)
{
    enum { N = 32 };
    const block_t b = lying(a, h);
    const uint32_t step = across(a);
    for (uint32_t y0 = 0; y0 < b.h; y0 += N) for (uint32_t x0 = 0; x0 < b.w; x0 += N)
        for (uint32_t y = y0; y < y0 + N && y < b.h; y++) {
            uint16_t *o = to + (b.y + y) * (uint32_t)w + b.x;
            const uint16_t *i = from + b.h - 1 - y;
            for (uint32_t x = x0; x < x0 + N && x < b.w; x++) {
                if (!check) o[x] = i[x * step];
                else if (o[x] != i[x * step]) return false;
            }
        }
    if (!check) written(to, &b, w);
    return true;
}

void turn_put(const lv_area_t *a, const uint8_t *px, uint16_t *to, int w, int h)
{
    const uint16_t *from = (const uint16_t *)(const void *)px;
    if (!s_tried) {                             /* the first one is done both ways: how long each takes, and whether they agree */
        s_tried = true;
        const ppa_client_config_t c = { .oper_type = PPA_OPERATION_SRM, .max_pending_trans_num = 1 };
        if (ppa_register_client(&c, &s_chip) != ESP_OK) s_chip = NULL;
        const int64_t t0 = esp_timer_get_time();
        const bool done = s_chip && turn_by_chip(a, from, to, w, h);
        const int64_t t1 = esp_timer_get_time();
        const bool same = done && turn_by_hand(a, from, to, w, h, true);
        const int64_t t2 = esp_timer_get_time();
        turn_by_hand(a, from, to, w, h, false);
        ESP_LOGI("turn", "%d x %d: %d us by the chip, %d us by the processor; %s", (int)lv_area_get_width(a), (int)lv_area_get_height(a), (int)(t1 - t0),
                 (int)(esp_timer_get_time() - t2), same ? "the chip does it" : done ? "they differ: the processor does it" : "the processor does it");
        (void)t0; (void)t1; (void)t2;
        if (done && !same) { ppa_unregister_client(s_chip); s_chip = NULL; }
        return;
    }
    if (!s_chip || !turn_by_chip(a, from, to, w, h)) turn_by_hand(a, from, to, w, h, false);
}

void turn_copy(const lv_area_t *a, const uint16_t *shown, uint16_t *to, int w, int h)
{
    const block_t b = lying(a, h);
    ppa_srm_oper_config_t op = { .in = { .buffer = shown, .pic_w = (uint32_t)w, .pic_h = (uint32_t)h, .block_w = b.w, .block_h = b.h, .block_offset_x = b.x, .block_offset_y = b.y },
                                 .rotation_angle = PPA_SRM_ROTATION_ANGLE_0 };
    if (s_chip && by_chip(&op, &b, to, w, h)) return;
    for (uint32_t y = b.y; y < b.y + b.h; y++) memcpy(to + y * (uint32_t)w + b.x, shown + y * (uint32_t)w + b.x, b.w * 2);
    written(to, &b, w);
}
#endif
