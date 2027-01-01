/* How lists coast, against what a UIScrollView of 402 x 874 points did with the same finger (iOS 18.6, in the simulator, December 2026). */
#include "screen.h"
#include "ui/ui_glide.h"
#include <math.h>

typedef struct { int ms; float at; } seen_t;
static const seen_t k_coast[] = { { 0, 253.3f }, { 150, 420.7f }, { 300, 544.3f }, { 450, 636.0f }, { 600, 704.0f }, { 750, 754.3f }, { 900, 791.7f }, { 1050, 819.3f },
    { 1200, 839.7f }, { 1350, 854.7f }, { 1500, 866.0f }, { 1650, 874.3f }, { 1800, 880.3f }, { 1950, 885.0f }, { 2100, 888.3f }, { 2250, 891.0f }, { 2400, 892.7f } };
static const seen_t k_end[] = { { 0, 564.7f }, { 67, 403.0f }, { 133, 261.3f }, { 200, 137.7f }, { 267, 29.3f }, { 333, -41.0f }, { 400, -47.7f }, { 467, -36.3f },
    { 533, -24.0f }, { 600, -14.7f }, { 667, -8.7f }, { 733, -5.0f }, { 800, -2.7f }, { 867, -1.7f }, { 933, -0.7f } };
static const seen_t k_back[] = { { 0, -129.0f }, { 50, -84.7f }, { 100, -55.0f }, { 150, -35.3f }, { 200, -22.3f }, { 250, -14.3f }, { 300, -9.0f }, { 350, -5.7f },
    { 400, -3.3f }, { 450, -2.3f }, { 500, -1.3f } };

static lv_obj_t *s_list, *s_row, *s_beside;
static int s_taps, s_ends;
static float s_y[600];                                      /* where the list is, each 10 ms */
static void tapped(lv_event_t *e) { (void)e; s_taps++; }
static void ended(lv_event_t *e)  { (void)e; s_ends++; }
static void changes(lv_timer_t *t) { (void)t; lv_obj_t *o = lv_obj_create(s_list); lv_obj_set_size(o, 9, 9); lv_obj_delete(o); }     /* as the library drops its rows */

static int far(void) { int n = 0; while (n < 600 && (ui_glides(s_list) || !n)) { s_y[n++] = (float)lv_obj_get_scroll_y(s_list); run(10); } for (int i = n; i < 600; i++) s_y[i] = (float)lv_obj_get_scroll_y(s_list); return n * 10; }
/* the largest difference to what was seen, with the start of the clock where it fits best: the two weren't started together */
static float off(const seen_t *k, int n)
{
    float best = 1e9f;
    for (int from = 0; from < 60; from++) {
        float most = 0;
        for (int i = 0; i < n; i++) {
            const int t = from + k[i].ms, a = t / 10;
            if (a + 1 >= 600) return best;
            most = fmaxf(most, fabsf(s_y[a] + (s_y[a + 1] - s_y[a]) * (float)(t % 10) / 10 - k[i].at));
        }
        best = fminf(best, most);
    }
    return best;
}
#define OFF(k) off(k, (int)(sizeof k / sizeof *k))
static void rest(void) { for (int i = 0; i < 600; i++) s_y[i] = (float)lv_obj_get_scroll_y(s_list); }
static void at(int y)  { lv_obj_scroll_to_y(s_list, y, LV_ANIM_OFF); run(50); rest(); s_ends = 0; }
static int where(void) { return lv_obj_get_scroll_y(s_list); }

/* the page of the board without a screen: what the finger did comes later and all at once, each point with its time */
static struct { int x, y; bool down; uint32_t t; } s_late[16];
static int s_lates, s_lately;
static bool s_page;
static lv_indev_read_cb_t s_real;
static void late(lv_indev_t *i, lv_indev_data_t *d)
{
    static int x, y; static bool on;
    if (!s_page) { s_real(i, d); return; }
    if (s_lately < s_lates) { x = s_late[s_lately].x; y = s_late[s_lately].y; on = s_late[s_lately].down; d->timestamp = s_late[s_lately].t; d->continue_reading = ++s_lately < s_lates; }
    d->point.x = x; d->point.y = y; d->state = on ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}
static void came(int x, int y, bool on, uint32_t t) { if (s_lately == s_lates) s_lately = s_lates = 0; s_late[s_lates].x = x; s_late[s_lates].y = y; s_late[s_lates].down = on; s_late[s_lates++].t = t; }

int main(void)
{
    NEED(board_display_start() == ESP_OK);
    s_w = 480; s_h = 1000;                                  /* only for the finger: nothing is looked at */
    s_real = lv_indev_get_read_cb(lv_indev_get_next(NULL));
    lv_indev_set_read_cb(lv_indev_get_next(NULL), late);
    ui_glide_start(lv_indev_get_next(NULL));
    lv_timer_set_period(lv_indev_get_read_timer(lv_indev_get_next(NULL)), 10);      /* as in the apps */
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_scrollable(scr, false);
    s_list = lv_obj_create(scr);
    lv_obj_remove_style_all(s_list);
    lv_obj_set_size(s_list, 300, 874);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    lv_obj_add_event_cb(s_list, ended, LV_EVENT_SCROLL_END, NULL);
    s_row = lv_obj_create(s_list);
    lv_obj_remove_style_all(s_row);
    lv_obj_set_size(s_row, 300, 60000);
    lv_obj_add_event_cb(s_row, tapped, LV_EVENT_CLICKED, NULL);
    s_beside = lv_button_create(scr);
    lv_obj_set_pos(s_beside, 320, 0);
    lv_obj_set_size(s_beside, 100, 400);
    lv_obj_add_event_cb(s_beside, tapped, LV_EVENT_CLICKED, NULL);
    run(100);

    /* a flick of 1.38 points a ms: on for 684 more. 2.46 s there; the last 2 pixels are left out here, as a pixel is less than a point */
    at(0); down(100, 450); drag(100, 312, 100); const int let = where(); s_down = false; run(10);
    int ms = far(); const int went = where() - let;
    OK(abs(went - 684) < 14 && abs(ms - 2370) < 40 && s_ends == 1 && !s_taps);
    for (int i = 0; i < 600; i++) s_y[i] += (float)(893 - where());
    OK(OFF(k_coast) < 4);
    printf("coasts %d in %d ms, off by %.1f\n", went, ms, (double)OFF(k_coast));

    /* into the end, at 2.77: over it by 49 and back */
    at(2000); down(100, 100); drag(100, 377, 100); const int by = 2000 - where(); up(); far();
    at(654 + by); down(100, 100); drag(100, 377, 100); OK(where() == 654); s_down = false; run(10); rest(); far();
    float least = 0; for (int i = 0; i < 600; i++) least = fminf(least, s_y[i]);
    OK(where() == 0 && fabsf(least + 49) < 3 && OFF(k_end) < 8);
    printf("over the end by %.0f, off by %.1f\n", (double)-least, (double)OFF(k_end));

    /* pulled over the end, held, let go */
    at(0); down(100, 100); drag(100, 446, 1000);
    const int over = where(); OK(over < -146 && over > -157);
    run(600); OK(where() == over); s_down = false; run(10); rest(); ms = far();
    OK(where() == 0 && OFF(k_back) < 6 && abs(ms - 620) < 200);
    printf("pulled to %d, back in %d ms, off by %.1f\n", over, ms, (double)OFF(k_back));
    down(100, 100); drag(100, 300, 400); drag(100, 100, 400); OK(abs(where()) <= 12); up(); far();       /* there and back under the finger */

    /* pulled over the end, and the finger goes back a little as it lets go: to the end, and it stays there. At both ends, slow and fast */
    const int last = 60000 - 874;
    for (int k = 0; k < 6; k++) {
        const int pull = k < 3 ? 60 : 200, back = (int[]){ 4, 12, pull * 2 / 5 }[k % 3];      /* in 40 ms */
        at(0); down(100, 300); drag(100, 300 + pull, 150); drag(100, 300 + pull - back, 40); const int top = where(); s_down = false; run(10); far(); const int t = where();
        at(last); down(100, 400); drag(100, 400 - pull, 150); drag(100, 400 - pull + back, 40); const int low = where() - last; s_down = false; run(10); far();
        printf("over by %d and %d, let go %d pixels back: rests %d and %d away\n", -top, low, back, t, last - where());
        OK(top < 0 && low > 0 && !t && where() == last);
    }

    /* the same, pulled and thrown, in a list that drops rows meanwhile: LVGL puts such a one back to its lower end */
    lv_timer_t *rows = lv_timer_create(changes, 50, NULL);
    for (int k = 0; k < 2; k++) {
        at(last); down(100, 700); drag(100, 100, k ? 120 : 250); const int low = where() - last; s_down = false; run(10); rest(); far();
        float most = 0, jump = 0; for (int i = 0; i < 100; i++) { most = fmaxf(most, s_y[i] - (float)last); if (i) jump = fmaxf(jump, s_y[i - 1] - s_y[i]); }
        printf("thrown over the lower end by %d: rests %d away, at most %.0f in 10 ms\n", low, last - where(), (double)jump);
        OK(low > 140 && most > (float)low - 40 && where() == last && jump < 30);
    }
    lv_timer_delete(rows);

    /* a finger that rests before it lets go throws nothing */
    at(5000); down(100, 450); drag(100, 312, 100); run(120); up(); ms = where(); run(500); OK(where() == ms && !ui_glides(s_list));

    /* a touch stops it and is no tap; the next one is. Beside the list it is one, and the list goes on */
    at(5000); s_taps = 0; down(100, 450); drag(100, 312, 100); up(); run(200); OK(ui_glides(s_list));
    s_ends = 0; down(100, 400); ms = where(); run(100); OK(where() == ms && !ui_glides(s_list) && s_ends == 1); up(); OK(!s_taps && where() == ms); tap(100, 400); OK(s_taps == 1);
    down(100, 450); drag(100, 312, 100); up(); run(200); tap(370, 100); OK(s_taps == 2 && ui_glides(s_list)); far();
    /* caught and thrown again: as far as the first time */
    at(5000); down(100, 450); drag(100, 312, 100); up(); run(100); down(100, 450); ms = where(); drag(100, 312, 100); up(); far(); OK(abs(where() - ms - 684 - 138) < 25);

    /* with the boards' 30 pictures a second: as far, in the same time, and as far over the end */
    lv_timer_t *turns = lv_indev_get_read_timer(lv_indev_get_next(NULL));
    lv_timer_set_period(turns, 33);
    at(5000); down(100, 450); drag(100, 312, 100); s_down = false; ms = 0; run(40);
    const int from = where(); ms = far(); printf("30 pictures a second: coasts %d more in %d ms", where() - from, ms); OK(abs(where() - 5000 - 138 - 684) < 50 && abs(ms - 2340) < 80);
    at(654 + by); down(100, 100); drag(100, 377, 100); s_down = false; run(10); rest(); far();
    least = 0; for (int i = 0; i < 600; i++) least = fminf(least, s_y[i]);
    printf(", over the end by %.0f\n", (double)-least); OK(where() == 0 && fabsf(least + 49) < 9);        /* the farthest may be between two pictures */
    /* the same flick over the Wi-Fi: first it is put down, and 200 ms later all the rest is there. As far; and one that rested throws nothing */
    s_page = true;
    for (int rests = 0; rests < 2; rests++) {
        at(5000);
        const uint32_t t = lv_tick_get();
        came(100, 450, true, t); run(200);
        for (int k = 1; k <= 10; k++) came(100, 450 - 138 * k / 10, true, t + 10 * (uint32_t)k);
        came(100, 312, false, t + (rests ? 190 : 100)); run(40);
        far(); printf("late and all at once%s: went %d\n", rests ? ", after a rest" : "", where() - 5000);
        OK(rests ? abs(where() - 5138) < 12 : abs(where() - 5000 - 138 - 684) < 50);
    }
    s_page = false;
    lv_timer_set_period(turns, 10);

    /* the program scrolls it: that counts. And it may go while it coasts */
    down(100, 450); drag(100, 312, 100); up(); lv_obj_scroll_to_y(s_list, 100, LV_ANIM_ON); run(1500); OK(where() == 100);
    down(100, 450); drag(100, 312, 100); up(); OK(ui_glides(s_list)); lv_obj_delete(s_list); run(500); OK(!ui_glides(s_list)); tap(370, 100); OK(s_taps == 3);
    printf("glide: %s\n", s_bad ? "FAILED" : "ok");
    return s_bad != 0;
}
