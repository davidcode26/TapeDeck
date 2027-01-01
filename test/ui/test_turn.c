/* board/turn: what the panel shows after each picture is the whole screen, turned, though only what has changed is drawn. With the chip's 2D
 * engine (one that does here what ESP-IDF says of it), with one that stops working, with one that turns the wrong way, and without any. */
#include "screen.h"
#include "board/turn.h"
#include "driver/ppa.h"
#include <stdint.h>

void *heap_caps_aligned_alloc(size_t to, size_t n, uint32_t caps) { (void)caps; return aligned_alloc(to, n); }
int64_t esp_timer_get_time(void) { return (int64_t)s_now * 1000; }

enum { PW = 800, PH = 480 };
static _Alignas(128) uint16_t s_fb[2][PW * PH];
static int s_shown, s_pictures;
static long s_drawn, s_copied, s_by_chip;                   /* pixels; jobs */

static enum { NONE, GOOD, WRONG, STOPS } s_kind;
static int s_client;
esp_err_t ppa_register_client(const ppa_client_config_t *c, ppa_client_handle_t *h) { (void)c; if (s_kind == NONE) return ESP_FAIL; s_client++; *h = (ppa_client_handle_t)(void *)&s_client; return ESP_OK; }
esp_err_t ppa_unregister_client(ppa_client_handle_t h) { NEED(h); s_client--; return ESP_OK; }
esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t h, const ppa_srm_oper_config_t *c)
{
    NEED(h && c->scale_x == 1 && c->scale_y == 1 && c->in.srm_cm == PPA_SRM_COLOR_MODE_RGB565 && c->out.srm_cm == PPA_SRM_COLOR_MODE_RGB565);
    const bool turns = c->rotation_angle == PPA_SRM_ROTATION_ANGLE_90;
    NEED(turns || c->rotation_angle == PPA_SRM_ROTATION_ANGLE_0);
    const uint32_t bw = c->in.block_w, bh = c->in.block_h, w = turns ? bh : bw, n = turns ? bw : bh;
    NEED(bw && bh && c->in.block_offset_x + bw <= c->in.pic_w && c->in.block_offset_y + bh <= c->in.pic_h);
    NEED(c->out.block_offset_x + w <= c->out.pic_w && c->out.block_offset_y + n <= c->out.pic_h && c->out.pic_w * c->out.pic_h * 2 <= c->out.buffer_size);
    NEED(!((uintptr_t)c->out.buffer % 128) && !(c->out.buffer_size % 128));
    if (s_kind == STOPS && s_by_chip > 300) return ESP_FAIL;
    s_by_chip++;
    const uint16_t *i = c->in.buffer;
    uint16_t *o = c->out.buffer;
    for (uint32_t y = 0; y < bh; y++) for (uint32_t x = 0; x < bw; x++) {
        const uint32_t ox = turns ? (s_kind == WRONG ? bh - 1 - y : y) : x, oy = turns ? (s_kind == WRONG ? x : bw - 1 - x) : y;
        o[(c->out.block_offset_y + oy) * c->out.pic_w + c->out.block_offset_x + ox] = i[(c->in.block_offset_y + y) * c->in.pic_w + c->in.block_offset_x + x];
    }
    return ESP_OK;
}

/* as board_ws43c.c and board_korvo1.c have them */
static void show_up(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    turn_put(a, px, s_fb[!s_shown], PW, PH);
    s_drawn += lv_area_get_size(a);
    if (lv_display_flush_is_last(d)) { s_shown = !s_shown; s_pictures++; }
    lv_display_flush_ready(d);
}
static void sync_up(lv_display_t *d, const lv_area_t *a) { turn_copy(a, s_fb[s_shown], s_fb[!s_shown], PW, PH); s_copied += lv_area_get_size(a); lv_display_sync_ready(d); }

static bool right(void)
{
    lv_draw_buf_t *all = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
    NEED(all && all->header.w == PH && all->header.h == PW);
    long bad = 0;
    for (int y = 0; y < PW; y++) for (int x = 0; x < PH; x++)
        bad += ((const uint16_t *)(const void *)(all->data + (uint32_t)y * all->header.stride))[x] != s_fb[s_shown][(PH - 1 - x) * PW + y];
    lv_draw_buf_destroy(all);
    if (bad) printf("picture %d: %ld pixels are not as they should be\n", s_pictures, bad);
    return !bad;
}

int main(int argc, char **argv)
{
    if (argc < 2) {                                         /* turn.c tries the engine once: each kind in a run of its own */
        static const char *const k_names[] = { "none", "good", "wrong", "stops" };
        int bad = 0;
        for (int k = 0; k < 4; k++) { char run[600]; snprintf(run, sizeof run, "'%s' %d", argv[0], k); fflush(stdout); printf("engine: %s\n", k_names[k]); fflush(stdout); bad += system(run) != 0; }
        printf("turn: %s\n", bad ? "FAILED" : "ok");
        return bad != 0;
    }
    s_kind = (unsigned)atoi(argv[1]) % 4;
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(PW, PH);
    uint32_t n;
    uint16_t *stripe = turn_stripe(PH, &n);
    NEED(stripe && n < 40000);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(d, stripe, NULL, n, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, show_up);
    lv_display_set_sync_cb(d, sync_up);
    if (s_kind % 2) lv_display_set_rotation(d, LV_DISPLAY_ROTATION_90); else lv_display_set_resolution(d, PH, PW);      /* one board each way */

    lv_obj_t *scr = lv_screen_active(), *list = lv_obj_create(scr), *row[12], *spot = lv_obj_create(scr), *bar = lv_bar_create(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x102030), 0);
    lv_obj_set_size(list, 480, 600); lv_obj_set_pos(list, 0, 80); lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    for (int i = 0; i < 12; i++) { row[i] = lv_button_create(list); lv_obj_set_size(row[i], 420, 90); lv_label_set_text_fmt(lv_label_create(row[i]), "Song %d", i); }
    lv_obj_set_size(spot, 37, 21);
    lv_obj_set_size(bar, 301, 9); lv_obj_set_pos(bar, 90, 740);
    run(100); OK(right() && s_drawn >= (long)PW * PH);
    srand(7);
    for (int i = 0; i < 150; i++) {
        s_drawn = s_copied = 0;
        const int what = i < 50 ? 0 : rand() % 5, was = s_pictures;
        if (what == 0) lv_bar_set_value(bar, i * 7 % 101, LV_ANIM_OFF);
        else if (what == 1) lv_obj_scroll_to_y(list, rand() % 400, LV_ANIM_OFF);
        else if (what == 2) lv_obj_set_pos(spot, rand() % 500 - 20, rand() % 820 - 10);
        else if (what == 3) lv_obj_set_style_bg_color(row[rand() % 12], lv_color_hex((uint32_t)rand() & 0xffffff), 0);
        else { lv_obj_set_pos(spot, rand() % 443, rand() % 779); lv_label_set_text_fmt(lv_obj_get_child(row[rand() % 12], 0), "%d", rand()); }
        run(50);
        if (!right()) { OK(!"a picture is wrong"); break; }
        if (i > 1 && i < 50 && s_pictures > was) OK(s_drawn + s_copied < PW * PH / 20);      /* only the bar */
    }
    printf("  %d pictures, %ld jobs for the engine\n", s_pictures, s_by_chip);
    OK(s_pictures > 80 && s_client == (s_kind == GOOD) && (s_kind == GOOD ? s_by_chip > 300 : s_kind == NONE ? !s_by_chip : s_kind == WRONG ? s_by_chip == 1 : s_by_chip == 301));
    return s_bad != 0;
}
