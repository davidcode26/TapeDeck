/* See headless.h */
#ifdef TD_HEADLESS
#include "app/psram.h"
#include "board/headless.h"
#include "app/app_events.h"
#include "net/net_wifi.h"
#include "esp_http_server.h"
#include "board/usb_stick.h"
#include "esp_heap_task_info.h"
#include "minimdns/mdns_say.h"
#include "freertos/idf_additions.h"
#include <arpa/inet.h>
#include "driver/jpeg_encode.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "bt/bt_core.h"
#include "esp_timer.h"
#include <dirent.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include "esp_lvgl_port.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *TAG = "headless";

#define WEB_NAME "tapedeck"                 /* the page is http://tapedeck.local/ */
#define W     800
#define H     480
#define BYTES (W * H * 2)

static lv_display_t *s_disp;
static lv_indev_t   *s_finger;
static uint8_t      *s_px, *s_copy;             /* what LVGL draws into, and the picture that is being sent */
static volatile int16_t s_x, s_y;
static volatile bool    s_down;
static volatile uint32_t s_frames;             /* so often the screen was drawn anew: who has that one needs no other */

static SemaphoreHandle_t s_drawn;               /* given then: the page's request for the picture waits for it */
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)a; (void)px;
    if (lv_display_flush_is_last(d)) { s_frames++; if (s_drawn) xSemaphoreGive(s_drawn); }
    lv_display_flush_ready(d);
}
static void redraw(lv_event_t *e) { (void)e; lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, NULL); }
static void finger(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    d->point.x = s_x;
    d->point.y = s_y;
    d->state = s_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void headless_turn(bool upright)
{
    if (!s_disp || upright == (lv_display_get_horizontal_resolution(s_disp) == H)) return;
    lv_display_set_resolution(s_disp, upright ? H : W, upright ? W : H);
    lv_display_set_buffers(s_disp, s_px, NULL, BYTES, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_obj_invalidate(lv_display_get_screen_active(s_disp));
}

/* ---- the finger ---- */
static void touch(int x, int y, bool down)
{
    s_x = (int16_t)x;
    s_y = (int16_t)y;
    s_down = down;
    lvgl_port_task_wake(LVGL_PORT_EVENT_TOUCH, s_finger);
}
static void wait_ms(int ms) { vTaskDelay(pdMS_TO_TICKS(ms < 1 ? 1 : ms)); }
static void swipe(int x1, int y1, int x2, int y2, int ms)
{
    const int steps = ms / 16 < 2 ? 2 : ms / 16;
    touch(x1, y1, true);
    for (int i = 1; i <= steps; i++) { wait_ms(16); touch(x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps, true); }
    wait_ms(40);                                /* at rest before it lifts: a swipe, not a throw */
    touch(x2, y2, false);
}

/* ---- the picture ---- */
#define RAW 765                                 /* bytes a line, a multiple of 3: 1020 letters */
static struct { uint8_t raw[RAW]; int n; uint32_t bytes, crc; } s_out IN_PSRAM;

static void line_out(void)
{
    static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static char text[4 + RAW / 3 * 4 + 2] IN_PSRAM;
    char *o = text;
    if (!s_out.n) return;
    memcpy(o, "TD:", 3); o += 3;
    for (int i = 0; i < s_out.n; i += 3) {
        const int left = s_out.n - i;
        const uint32_t v = (uint32_t)s_out.raw[i] << 16 | (uint32_t)(left > 1 ? s_out.raw[i + 1] : 0) << 8 | (left > 2 ? s_out.raw[i + 2] : 0);
        *o++ = abc[v >> 18]; *o++ = abc[v >> 12 & 63]; *o++ = left > 1 ? abc[v >> 6 & 63] : '='; *o++ = left > 2 ? abc[v & 63] : '=';
    }
    *o++ = '\n'; *o = 0;
    fputs(text, stdout);                        /* one call: a line of the log can't get into it */
    s_out.crc = esp_rom_crc32_le(s_out.crc, s_out.raw, (uint32_t)s_out.n);
    s_out.bytes += (uint32_t)s_out.n;
    s_out.n = 0;
}
static void run_out(int n, uint16_t px)
{
    if (s_out.n == RAW) line_out();
    s_out.raw[s_out.n++] = (uint8_t)(n - 1);
    s_out.raw[s_out.n++] = (uint8_t)px;
    s_out.raw[s_out.n++] = (uint8_t)(px >> 8);
}
static void shot(void)
{
    if (!s_copy && !(s_copy = heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM))) { printf("TD ERR no memory for the picture\n"); return; }
    lvgl_port_lock(0);
    const int w = lv_display_get_horizontal_resolution(s_disp), h = lv_display_get_vertical_resolution(s_disp);
    lv_refr_now(s_disp);                        /* what is due is drawn first */
    memcpy(s_copy, s_px, BYTES);
    lvgl_port_unlock();
    printf("TD SHOT %d %d\n", w, h);
    s_out.n = 0; s_out.bytes = 0; s_out.crc = 0;
    const uint16_t *p = (const uint16_t *)(const void *)s_copy;
    int n = 1;
    for (int i = 1; i < W * H; i++) {
        if (p[i] == p[i - 1] && n < 256) { n++; continue; }
        run_out(n, p[i - 1]);
        n = 1;
    }
    run_out(n, p[W * H - 1]);
    line_out();
    printf("TD END %u %08x\n", (unsigned)s_out.bytes, (unsigned)s_out.crc);
    fflush(stdout);
}

static void where(void);
static void mem(char *out, size_t cap)
{
    snprintf(out, cap, "internal %u KB free, largest block %u KB, least ever %u KB; PSRAM %u KB free, largest %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
}

/* ---- the console ---- */
static bool key(const char *name, bool held)
{
    static const struct { const char *name; td_key_t key; } k[] = {
        { "rec", TD_KEY_REC }, { "play", TD_KEY_PLAY }, { "stop", TD_KEY_STOP }, { "pause", TD_KEY_PAUSE }, { "split", TD_KEY_SPLIT },
        { "rew", TD_KEY_REW }, { "ff", TD_KEY_FF }, { "vol+", TD_KEY_VOL_UP }, { "vol-", TD_KEY_VOL_DOWN }, { "mode", TD_KEY_MODE }, { "toggle", TD_KEY_TOGGLE },
    };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) if (!strcasecmp(name, k[i].name)) { td_key(k[i].key, held); return true; }
    return false;
}

static void line_in(char *l)
{
    int a, b, c, d, ms;
    char name[16], how[8];
    if (!strcmp(l, "size")) {
        lvgl_port_lock(0);
        const int w = lv_display_get_horizontal_resolution(s_disp), h = lv_display_get_vertical_resolution(s_disp);
        lvgl_port_unlock();
        printf("TD SIZE %d %d\n", w, h);
        return;
    }
    if (!strcmp(l, "shot")) { shot(); return; }
    if (!strcmp(l, "ip")) { where(); return; }
    if (!strcmp(l, "stick")) { usb_stick_again(); vTaskDelay(pdMS_TO_TICKS(4000)); printf("TD OK stick %s\n", usb_stick_there() ? "there" : "none"); return; }
    if (!strncmp(l, "ls ", 3)) {                 /* what a folder of the stick holds: names, sizes, dates */
        DIR *d = opendir(l + 3);
        char p[400];
        struct stat st;
        for (struct dirent *e; d && (e = readdir(d)); ) {
            snprintf(p, sizeof p, "%s/%s", l + 3, e->d_name);
            if (stat(p, &st)) { printf("TD ? %s\n", e->d_name); continue; }
            printf("TD %10lu %10ld %s%s\n", (unsigned long)st.st_size, (long)st.st_mtime, e->d_name, S_ISDIR(st.st_mode) ? "/" : "");
        }
        if (d) closedir(d);
        if (d) printf("TD OK %s\n", l); else printf("TD ERR no such folder\n");
        return;
    }
#if CONFIG_HEAP_TASK_TRACKING                   /* a build for looking into the memory: which task has asked for how much */
    if (!strcmp(l, "who")) {                    /* per task: the chip's own memory now and at its most, and PSRAM the same, in KB */
        heap_all_tasks_stat_t all = { 0 };
        if (heap_caps_alloc_all_task_stat_arrays(&all) == ESP_OK && heap_caps_get_all_task_stat(&all) == ESP_OK) {
            for (size_t i = 0; i < all.task_count; i++) {
                const task_stat_t *t = &all.stat_arr[i];
                unsigned in = 0, in_most = 0, out = 0, out_most = 0;
                for (size_t h = 0; h < t->heap_count; h++) {
                    const heap_stat_t *x = &t->heap_stat[h];
                    if (x->caps & MALLOC_CAP_SPIRAM) { out += (unsigned)x->current_usage; out_most += (unsigned)x->peak_usage; }
                    else { in += (unsigned)x->current_usage; in_most += (unsigned)x->peak_usage; }
                }
                printf("WHO %-16s%s inside %4u most %4u   PSRAM %5u most %5u\n", t->name, t->is_alive ? " " : "x", in / 1024, in_most / 1024, out / 1024, out_most / 1024);
            }
        }
        heap_caps_free_all_task_stat_arrays(&all);
        printf("TD OK who\n");
        return;
    }
#endif
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS      /* a build for looking into the speed: which task has had how much of the time since the start */
    if (!strcmp(l, "cpu")) {
        char *b = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
        if (b) { vTaskGetRunTimeStats(b); printf("%s", b); vTaskList(b); printf("%s", b); free(b); }
        printf("TD OK cpu\n");
        return;
    }
#endif
    if (!strcmp(l, "unpair")) { printf("TD OK unpair %d\n", bt_core_forget_all()); return; }
    if (!strncmp(l, "log ", 4)) {               /* how much one part of the log says: its name, then 0 (nothing) to 5 (all) */
        char tag[24]; int lv;
        if (sscanf(l + 4, "%23s %d", tag, &lv) == 2) esp_log_level_set(tag, (esp_log_level_t)lv);
        printf("TD OK log %s\n", l + 4);
        return;
    }
    if (!strcmp(l, "mem")) { char m[160]; mem(m, sizeof m); printf("TD OK mem %s\n", m); return; }
    if (!strncmp(l, "forget ", 7)) { net_forget(l + 7); printf("TD OK forget %s\n", l + 7); return; }
    if (!strncmp(l, "wifi ", 5)) {              /* the name, a tab, the password; with no tab in it, a space parts them */
        char *pass = strchr(l + 5, '\t');
        if (!pass) pass = strchr(l + 5, ' ');
        if (pass) *pass++ = 0;
        net_switch(true);
        net_join(l + 5, pass ? pass : "", false);
        printf("TD OK wifi %s\n", l + 5);       /* not the password */
        return;
    }
    if (!strcmp(l, "up")) touch(s_x, s_y, false);
    else if (sscanf(l, "down %d %d", &a, &b) == 2 || sscanf(l, "move %d %d", &a, &b) == 2) touch(a, b, true);
    else if ((ms = 300, sscanf(l, "swipe %d %d %d %d %d", &a, &b, &c, &d, &ms)) >= 4) swipe(a, b, c, d, ms > 10000 ? 10000 : ms);
    else if ((ms = 80, sscanf(l, "tap %d %d %d", &a, &b, &ms)) >= 2) { touch(a, b, true); wait_ms(ms > 10000 ? 10000 : ms); touch(a, b, false); }
    else if ((how[0] = 0, sscanf(l, "key %15s %7s", name, how)) >= 1 && key(name, !strcmp(how, "long"))) { }
    else { printf("TD ERR what is \"%s\"? size, tap, down, move, up, swipe, key, shot, wifi, forget, ip, mem\n", l); return; }
    printf("TD OK %s\n", l);
}

static void console(void *arg)
{
    static char l[256];
    size_t n = 0;
    (void)arg;
    for (;;) {
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1) continue;
        if (ch == '\r' || ch == '\n') { l[n] = 0; if (n) line_in(l); n = 0; fflush(stdout); }
        else if (n + 1 < sizeof l) l[n++] = ch;
    }
}

/* ---- the same over the Wi-Fi: a page that shows the screen and passes on what a mouse or a finger does on it ----
 *   /                      the page
 *   /screen?have=<n>       204 if picture n is still the one; else 8 bytes (width, height: 16 bits each; n: 32 bits; low byte
 *                          first) and the runs as "shot" has them
 *   /touch?x=&y=&d=        d: 1 down or moved, 0 up
 *   /key?name=[&long=1]
 *   /mem                   how much memory is free, as text
 * Anybody on the network can use it: it is for a board on a desk, which is why only this build has it. */
static const char k_page[] =
"<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1,user-scalable=no'>"
"<title>Tape Deck</title>"
"<style>html,body{margin:0;height:100%;background:#111;color:#bbb;font:14px system-ui,sans-serif}"
"body{display:flex;flex-direction:column;align-items:center}"
/* as large as the screen of 4.3 inches is in the hand: 233 of its points are an inch. How many of the page's points an inch has, the
 * browser doesn't say: 127 on a MacBook's own screen */
"canvas{flex:none;touch-action:none;cursor:pointer}"
"#k{flex:none;padding:6px;display:flex;gap:6px;flex-wrap:wrap;justify-content:center;align-items:center}"
"button{background:#222;color:#f5a623;border:1px solid #f5a623;border-radius:4px;padding:6px 10px;font:inherit}"
"#s{min-width:9em}</style>"
"<canvas id=c width=480 height=800></canvas>"
/* a line nobody sees: a phone shows its keyboard only for one of these, and only when a finger has just touched the page */
"<input id=t autocapitalize=off autocomplete=off autocorrect=off spellcheck=false style='position:fixed;left:0;bottom:0;width:1px;height:1px;opacity:0;border:0;padding:0;font-size:16px'>"
"<div id=k><span id=s>connecting</span> <button id=kb style='display:none'>KEYBOARD</button></div>"
"<script>"
"const c=document.getElementById('c'),g=c.getContext('2d'),s=document.getElementById('s'),k=document.getElementById('k');"
"let have=0,down=false,want=null,busy=false,wh=null,wt=0;"
/* on a phone as large as the page lets it be, whole; elsewhere as large as the screen of 4.3 inches is in the hand */
"function fit(){let w=c.width/233*127;if(matchMedia('(pointer:coarse)').matches)w=Math.min(innerWidth,(innerHeight-30)*c.width/c.height);"
"c.style.width=w+'px';c.style.height=w*c.height/c.width+'px'}"
"addEventListener('resize',fit);"
"fit();"
/* the picture comes as a JPEG the chip made, with its number in a header: who has that one is told so, and asks again a little later */
/* asked once, answered when the screen has changed (or after 20 s that it hasn't): nothing is asked again and again */
"async function screen(){for(;;){try{const r=await fetch('http://'+location.hostname+':81/frame?have='+have,{cache:'no-store'});"
"if(r.status==200){have=+r.headers.get('X-N');field(r.headers.get('X-K')==='1');const b=await createImageBitmap(await r.blob());"
"if(c.width!=b.width||c.height!=b.height){c.width=b.width;c.height=b.height;fit()}"
"g.drawImage(b,0,0);b.close();s.textContent=''}}"
"catch(e){s.textContent='no answer';await new Promise(f=>setTimeout(f,1000))}}}"
"function at(e){const r=c.getBoundingClientRect(),z=Math.min(r.width/c.width,r.height/c.height),"
"x=(e.clientX-r.left-(r.width-c.width*z)/2)/z,y=(e.clientY-r.top-(r.height-c.height*z)/2)/z;"
"return[Math.max(0,Math.min(c.width-1,Math.round(x))),Math.max(0,Math.min(c.height-1,Math.round(y)))]}"
"async function send(){if(busy)return;busy=true;while(want){const t=want;want=null;try{await fetch('/touch?x='+t[0]+'&y='+t[1]+'&d='+t[2])}catch(e){}}busy=false}"
/* an up is never dropped for a later move: it is put in line behind whatever is on its way */
"function touch(e,d){const p=at(e);if(!d&&want&&want[2]){const m=want;want=null;fetch('/touch?x='+m[0]+'&y='+m[1]+'&d=1').finally(()=>{want=[p[0],p[1],0];send()});return}want=[p[0],p[1],d];send()}"
"c.onpointerdown=e=>{c.setPointerCapture(e.pointerId);down=true;touch(e,1);e.preventDefault()};"
"c.onpointermove=e=>{if(down)touch(e,1)};"
"c.onpointerup=c.onpointercancel=e=>{if(down){down=false;touch(e,0)}};"
/* two fingers on a trackpad, or a wheel: a finger put down where the pointer is, moved as far as was scrolled, and lifted when that
 * stops or the edge of the screen is reached */
"function wend(){if(!wh)return;const x=wh[0],y=Math.round(wh[1]);wh=null;"
"if(want&&want[2]){const m=want;want=null;fetch('/touch?x='+m[0]+'&y='+m[1]+'&d=1').finally(()=>{want=[x,y,0];send()})}else{want=[x,y,0];send()}}"
"c.addEventListener('wheel',e=>{e.preventDefault();if(down)return;if(!wh){const p=at(e);wh=[p[0],p[1]];want=[p[0],p[1],1];send()}"
"const y=wh[1]-e.deltaY*c.width/c.getBoundingClientRect().width*(e.deltaMode?16:1),edge=y<0||y>c.height-1;"
"wh[1]=Math.max(0,Math.min(c.height-1,y));want=[wh[0],Math.round(wh[1]),1];send();clearTimeout(wt);if(edge)wend();else wt=setTimeout(wend,140)},{passive:false});"
/* the computer's keys, one after the other in the order they were pressed */
"let keys=Promise.resolve(),open=false;"
"function key(n){keys=keys.then(()=>fetch('/type?c='+n).catch(()=>{}))}"
"const t=document.getElementById('t'),kb=document.getElementById('kb'),phone=matchMedia('(pointer:coarse)').matches;"
"document.addEventListener('keydown',e=>{if(e.metaKey||e.ctrlKey||e.altKey)return;"
"if(e.target===t){if(e.key==='Enter'){key(13);e.preventDefault()}return}"
"const n=e.key==='Backspace'?8:e.key==='Enter'?13:[...e.key].length===1?e.key.codePointAt(0):0;if(!n)return;e.preventDefault();key(n)});"
/* a phone's keyboard: what it puts into the unseen line, and what it takes out of it; a blank stays in it, so there is always something to take out */
"t.value=' ';"
"t.addEventListener('input',e=>{if(e.inputType&&e.inputType.startsWith('delete'))key(8);else if(e.inputType==='insertLineBreak')key(13);"
"else for(const ch of(e.data||''))key(ch.codePointAt(0));t.value=' '});"
/* a line to type into came up on the deck or went: the phone's keyboard with it, where the browser lets it come by itself; else the key */
/* Whether the keyboard really came is seen by the room it takes, not by where the focus is: an iPhone gives the unseen line the
 * focus when the page asks for it outside a touch, and shows no keyboard; the key was hidden then, and nothing could be typed */
"const vv=window.visualViewport,up=()=>vv?vv.height<innerHeight-120:document.activeElement===t;"
"function key_or_not(){kb.style.display=open&&phone&&!up()?'':'none'}"
"function field(on){if(on===open)return;open=on;if(!phone)return;if(on){t.focus({preventScroll:true});setTimeout(key_or_not,500)}"
"else{t.blur();kb.style.display='none'}}"
"kb.onclick=()=>{t.blur();t.focus({preventScroll:true});setTimeout(key_or_not,500)};"
"t.onblur=()=>setTimeout(key_or_not,300);"
"if(vv)vv.addEventListener('resize',key_or_not);"
"screen()"
"</script>";

static uint8_t *s_runs;                         /* a picture as it is sent: the longest there can be */
#define RUNS_MOST (8 + W * H * 3)

static esp_err_t page_get(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    return httpd_resp_send(r, k_page, sizeof k_page - 1);
}
static int asked(httpd_req_t *r, const char *key, int or_else)
{
    char q[96], v[16];
    return httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && httpd_query_key_value(q, key, v, sizeof v) == ESP_OK ? atoi(v) : or_else;
}
static esp_err_t screen_get(httpd_req_t *r)
{
    static SemaphoreHandle_t one;               /* the picture's memory is one */
    if (!one) one = xSemaphoreCreateMutex();
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    if ((uint32_t)asked(r, "have", 0) == s_frames && s_frames) { httpd_resp_set_status(r, "204 No Content"); return httpd_resp_send(r, NULL, 0); }
    if (!one || (!s_runs && !(s_runs = heap_caps_malloc(RUNS_MOST, MALLOC_CAP_SPIRAM))) || (!s_copy && !(s_copy = heap_caps_malloc(BYTES, MALLOC_CAP_SPIRAM)))) return httpd_resp_send_500(r);
    xSemaphoreTake(one, portMAX_DELAY);
    lvgl_port_lock(0);
    const int w = lv_display_get_horizontal_resolution(s_disp), h = lv_display_get_vertical_resolution(s_disp);
    lv_refr_now(s_disp);
    const uint32_t n = s_frames ? s_frames : 1;
    memcpy(s_copy, s_px, BYTES);
    lvgl_port_unlock();
    uint8_t *o = s_runs;
    *o++ = (uint8_t)w; *o++ = (uint8_t)(w >> 8); *o++ = (uint8_t)h; *o++ = (uint8_t)(h >> 8);
    *o++ = (uint8_t)n; *o++ = (uint8_t)(n >> 8); *o++ = (uint8_t)(n >> 16); *o++ = (uint8_t)(n >> 24);
    const uint16_t *p = (const uint16_t *)(const void *)s_copy;
    int run = 1;
    for (int i = 1; i <= W * H; i++) {
        if (i < W * H && p[i] == p[i - 1] && run < 256) { run++; continue; }
        *o++ = (uint8_t)(run - 1); *o++ = (uint8_t)p[i - 1]; *o++ = (uint8_t)(p[i - 1] >> 8);
        run = 1;
    }
    httpd_resp_set_type(r, "application/octet-stream");
    const esp_err_t e = httpd_resp_send(r, (const char *)s_runs, o - s_runs);
    xSemaphoreGive(one);
    return e;
}
/* The same picture as a JPEG from the chip's encoder: a tenth and less of what the runs are, which is what Wi-Fi has to carry.
 * Not as sharp; who wants every point as it is, asks for /screen. */
static lv_obj_t *keys_in(lv_obj_t *o);
static esp_err_t frame_get(httpd_req_t *r)
{
    static SemaphoreHandle_t one;
    static jpeg_encoder_handle_t enc;
    static uint8_t *out;
    static size_t out_most;
    static char num[12];
    if (!one) one = xSemaphoreCreateMutex();
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    /* The page asks once and is answered when the screen has changed: nothing goes over the Wi-Fi while it stands still. After
     * 20 s it is told that nothing is new, so a page that has gone doesn't hold this up for good. This is the second server's only
     * request (port 81): the first one's touches and keys aren't kept waiting. */
    httpd_resp_set_hdr(r, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(r, "Access-Control-Expose-Headers", "X-N, X-K");
    const uint32_t have = (uint32_t)asked(r, "have", 0);
    if (have == s_frames && s_frames) {
        if (s_drawn) xSemaphoreTake(s_drawn, pdMS_TO_TICKS(20000));
        if (have == s_frames) { httpd_resp_set_status(r, "204 No Content"); return httpd_resp_send(r, NULL, 0); }
    }
    {                                           /* no more than 10 pictures a second: each is the whole screen copied, packed and sent, and the music comes first */
        static int64_t last;
        const int64_t since = (esp_timer_get_time() - last) / 1000;
        if (since >= 0 && since < 100) vTaskDelay(pdMS_TO_TICKS(100 - since));
        last = esp_timer_get_time();
    }
    if (!one) return httpd_resp_send_500(r);
    xSemaphoreTake(one, portMAX_DELAY);
    if (!enc) {
        const jpeg_encode_engine_cfg_t eng = { .timeout_ms = 500 };
        const jpeg_encode_memory_alloc_cfg_t out_cfg = { .buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER };
        if (!out) out = jpeg_alloc_encoder_mem(BYTES / 3, &out_cfg, &out_most);
        if (!out || jpeg_new_encoder_engine(&eng, &enc) != ESP_OK) { enc = NULL; xSemaphoreGive(one); ESP_LOGE(TAG, "no JPEG encoder for the page"); return httpd_resp_send_500(r); }
    }
    lvgl_port_lock(0);
    const int w = lv_display_get_horizontal_resolution(s_disp), h = lv_display_get_vertical_resolution(s_disp);
    lv_refr_now(s_disp);
    const uint32_t n = s_frames ? s_frames : 1;
    const bool field = keys_in(lv_layer_top()) || keys_in(lv_screen_active());      /* a line to type into is up: a phone shows its keyboard */
    lvgl_port_unlock();
    const jpeg_encode_cfg_t cfg = { .height = (uint32_t)h, .width = (uint32_t)w, .src_type = JPEG_ENCODE_IN_FORMAT_RGB565, .sub_sample = JPEG_DOWN_SAMPLING_YUV420, .image_quality = 60 };
    uint32_t size = 0;
    /* Straight from what LVGL draws into, which is made the way the encoder wants its input (headless_start): no copy of
     * 768 KB to keep and to make for every picture. LVGL may draw meanwhile, so a picture can be of two moments; the next
     * one puts that right. */
    esp_err_t e = jpeg_encoder_process(enc, &cfg, s_px, BYTES, out, (uint32_t)out_most, &size);
    if (e != ESP_OK) { xSemaphoreGive(one); ESP_LOGE(TAG, "JPEG of the screen: %s", esp_err_to_name(e)); return httpd_resp_send_500(r); }
    snprintf(num, sizeof num, "%u", (unsigned)n);
    httpd_resp_set_hdr(r, "X-N", num);
    httpd_resp_set_hdr(r, "X-K", field ? "1" : "0");
    httpd_resp_set_type(r, "image/jpeg");
    e = httpd_resp_send(r, (const char *)out, size);
    xSemaphoreGive(one);
    return e;
}

static esp_err_t touch_get(httpd_req_t *r)
{
    touch(asked(r, "x", s_x), asked(r, "y", s_y), asked(r, "d", 0) != 0);
    httpd_resp_set_status(r, "204 No Content");
    return httpd_resp_send(r, NULL, 0);
}
/* A key of the computer's keyboard, typed into the page: into the line that the keyboard on the screen types into, if one is up */
static lv_obj_t *keys_in(lv_obj_t *o)
{
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(o, &lv_keyboard_class)) return o;
    for (uint32_t i = lv_obj_get_child_count(o); i--;) { lv_obj_t *k = keys_in(lv_obj_get_child(o, (int32_t)i)); if (k) return k; }
    return NULL;
}
static bool typed(uint32_t c)
{
    lvgl_port_lock(0);
    lv_obj_t *k = keys_in(lv_layer_top());
    if (!k) k = keys_in(lv_screen_active());
    lv_obj_t *t = k ? lv_keyboard_get_textarea(k) : NULL;
    if (t) {
        if (c == 8) lv_textarea_delete_char(t);
        else if (c == 13) lv_obj_send_event(k, LV_EVENT_READY, NULL);
        else if (c >= 32) lv_textarea_add_char(t, c);
    }
    lvgl_port_unlock();
    return t != NULL;
}
static esp_err_t type_get(httpd_req_t *r)
{
    httpd_resp_set_status(r, typed((uint32_t)asked(r, "c", 0)) ? "204 No Content" : "404 Not Found");
    return httpd_resp_send(r, NULL, 0);
}
static esp_err_t mem_get(httpd_req_t *r)
{
    char m[160];
    mem(m, sizeof m);
    httpd_resp_set_type(r, "text/plain");
    return httpd_resp_sendstr(r, m);
}
static esp_err_t key_get(httpd_req_t *r)
{
    char q[64], name[16] = "";
    if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK) httpd_query_key_value(q, "name", name, sizeof name);
    if (!strcmp(name, "vol ")) strcpy(name, "vol+");                 /* a + in an address is a space */
    httpd_resp_set_status(r, key(name, asked(r, "long", 0) != 0) ? "204 No Content" : "404 Not Found");
    return httpd_resp_send(r, NULL, 0);
}

static void where(void)
{
    static net_info_t i IN_PSRAM;
    net_info(&i);
    if (i.state == NET_ONLINE) printf("TD OK ip %s: the screen is at http://" WEB_NAME ".local/ and http://%s/\n", i.ip, i.ip);
    else printf("TD OK ip none: the Wi-Fi is %s. \"wifi <name> <password>\" joins a network\n", !i.on ? "off" : i.state == NET_JOINING ? "joining" : "on no network");
}
static void serve(void);
static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    static bool was;
    static net_info_t i IN_PSRAM;
    (void)arg; (void)base; (void)id; (void)data;
    net_info(&i);
    if (i.state == NET_ONLINE) serve();
    if ((i.state == NET_ONLINE) != was && (was = i.state == NET_ONLINE)) ESP_LOGI(TAG, "the screen is at http://" WEB_NAME ".local/ and http://%s/", i.ip);
}

/* Bonjour: the page is found as http://tapedeck.local/, and browsers that list such pages show it. Beside the group's own announcer */
static bool web_address(uint8_t ip[4])
{
    static net_info_t i IN_PSRAM;                        /* this task's */
    struct in_addr a;
    net_info(&i);
    if (i.state != NET_ONLINE || !inet_aton(i.ip, &a)) return false;
    memcpy(ip, &a.s_addr, 4);
    return true;
}
static bool for_good(void *arg) { (void)arg; return true; }
static void web_say(void *arg)
{
    static ms_what_t w = { .service = "_http._tcp.local", .name = WEB_NAME, .port = 80 };
    (void)arg;
    ms_txt(&w, "path", "/");
    for (;;) { ms_serve(&w, web_address, for_good, NULL); vTaskDelay(pdMS_TO_TICKS(5000)); }      /* it comes back only if it couldn't begin */
}

/* Once, when the deck is first on a network: before that the network's own code isn't set up, and a socket would stop the deck */
static void serve(void)
{
    static bool done;
    if (done) return;
    done = true;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t h = NULL;
    cfg.stack_size = 16384;                     /* a request for the picture has LVGL draw the screen, on this stack: 6144 ran over */
    cfg.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    cfg.max_open_sockets = 4;
    cfg.lru_purge_enable = true;
    if (httpd_start(&h, &cfg) != ESP_OK) { ESP_LOGE(TAG, "no web page"); return; }
    {                                           /* the picture, from a server of its own: its request waits until the screen changes */
        static const httpd_uri_t frame = { .uri = "/frame", .method = HTTP_GET, .handler = frame_get };
        httpd_handle_t h2 = NULL;
        httpd_config_t c2 = cfg;
        c2.server_port = 81;
        c2.ctrl_port = cfg.ctrl_port + 1;
        c2.max_open_sockets = 2;
        s_drawn = xSemaphoreCreateBinary();
        if (httpd_start(&h2, &c2) != ESP_OK || httpd_register_uri_handler(h2, &frame) != ESP_OK) ESP_LOGE(TAG, "no picture for the web page");
    }
    static const httpd_uri_t uris[] = {
        { .uri = "/", .method = HTTP_GET, .handler = page_get }, { .uri = "/screen", .method = HTTP_GET, .handler = screen_get },
        { .uri = "/touch", .method = HTTP_GET, .handler = touch_get }, { .uri = "/key", .method = HTTP_GET, .handler = key_get },
        { .uri = "/mem", .method = HTTP_GET, .handler = mem_get },
        { .uri = "/type", .method = HTTP_GET, .handler = type_get },
    };
    for (size_t i = 0; i < sizeof uris / sizeof *uris; i++) httpd_register_uri_handler(h, &uris[i]);
    if (xTaskCreatePinnedToCoreWithCaps(web_say, "web_say", 6144, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) ESP_LOGE(TAG, "the page has no name on the network");
}

void headless_web_start(void)
{
    if (!s_disp) return;
    td_subscribe(TD_EVT_WIFI, on_wifi, NULL);
    net_acquire(NULL, NULL);                    /* for good: the Wi-Fi stays connected while it is switched on */
    on_wifi(NULL, NULL, 0, NULL);
}

/* LVGL's time, read from the chip's clock when LVGL asks. The port's own way is a timer every 5 ms that takes a mutex the
 * drawing task holds for as long as it handles a touch, a whole scroll's work: the timer's task (priority 22) waited for
 * it, so the drawing task ran at 22 meanwhile, above the speaker's task, and the sound ran dry for 80 to 100 ms */
static uint32_t lvgl_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
esp_err_t headless_start(void)
{
    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.task_stack = 12288;                    /* the library and history screens read files */
    esp_err_t e = lvgl_port_init(&port);
    if (e != ESP_OK) return e;
    if (!(s_px = heap_caps_aligned_calloc(128, 1, BYTES, MALLOC_CAP_SPIRAM))) return ESP_ERR_NO_MEM;

    lvgl_port_lock(0);
    lvgl_port_stop();                           /* its timer; that switches LVGL's own timers off too */
    lv_timer_enable(true);
    lv_tick_set_cb(lvgl_ms);
    if ((s_disp = lv_display_create(W, H))) {
        lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(s_disp, s_px, NULL, BYTES, LV_DISPLAY_RENDER_MODE_DIRECT);     /* one picture that is always whole */
        lv_display_set_flush_cb(s_disp, flush);
        lv_display_add_event_cb(s_disp, redraw, LV_EVENT_INVALIDATE_AREA, NULL);
        lv_display_add_event_cb(s_disp, redraw, LV_EVENT_REFR_REQUEST, NULL);
        if ((s_finger = lv_indev_create())) {
            lv_indev_set_type(s_finger, LV_INDEV_TYPE_POINTER);
            lv_indev_set_read_cb(s_finger, finger);
            lv_indev_set_display(s_finger, s_disp);
        }
    }
    lvgl_port_unlock();
    if (!s_disp || !s_finger) return ESP_FAIL;

    /* the console's own driver: what is written waits for room instead of being dropped, and what comes in is read here */
    if (!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t cfg = { .tx_buffer_size = 4096, .rx_buffer_size = 256 };
        if ((e = usb_serial_jtag_driver_install(&cfg)) != ESP_OK) { ESP_LOGE(TAG, "console: %s", esp_err_to_name(e)); return ESP_OK; }      /* the deck runs all the same */
    }
    usb_serial_jtag_vfs_use_driver();
    if (xTaskCreatePinnedToCoreWithCaps(console, "headless", 6144, NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) ESP_LOGE(TAG, "no task for the console");
    ESP_LOGI(TAG, "no display: %dx%d in memory; touches and pictures through this console (tools/headless/deck.py)", W, H);
    return ESP_OK;
}
#endif
