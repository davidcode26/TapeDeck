/* See headless.h */
#ifdef TD_HEADLESS
#include "app/psram.h"
#include "board/headless.h"
#include "radio/radio.h"
#include "board/who_holds.h"
#include "board/web_put.h"
#include "freertos/freertos_debug.h"
#include "esp_memory_utils.h"
#include "app/app_events.h"
#include "net/net_wifi.h"
#include "net/dns_all.h"
#include "esp_http_server.h"
#include "board/stick_ahead.h"
#include "board/usb_stick.h"
#include "esp_heap_task_info.h"
#include "minimdns/mdns_say.h"
#include "app/called.h"
#include "freertos/idf_additions.h"
#include <netinet/tcp.h>
#include <stdatomic.h>
#include <arpa/inet.h>
#include "driver/jpeg_encode.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_flash.h"
#include "bt/bt_core.h"
#include "app/disk.h"
#include "app/update.h"
#include "audio/spk_out.h"
#include "board/board.h"
#include "audiofiles/bigfile.h"
#include "lib/library.h"
#include "lib/zip_out.h"
#include "esp_random.h"
#include "lwip/sockets.h"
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

#define WEB_NAME "tapedeck"                 /* the page is http://tapedeck-3f2a.local/ (called.h), and http://tapedeck.local/, which any deck here answers to */
#define DIGITS   "@@@@"                     /* in the page: where those four stand */
#define W     800
#define H     480
#define BYTES (W * H * 2)

static lv_display_t *s_disp;
static lv_indev_t   *s_finger;
static uint8_t      *s_px, *s_copy;             /* what LVGL draws into, and the picture that is being sent */
static volatile int16_t s_x, s_y;
/* What the finger did, not yet looked at: LVGL looks 30 times a second, and gets all of it then, each point with its time */
#define DID 64
#define QUICK_MS 30000                        /* after a touch the radio stays awake for so long: another one may follow */
#define DRAWS_MS 66                          /* 15 pictures a second: nobody sees more of them over the Wi-Fi. The finger is looked at more often */
static struct { int16_t x, y; bool down, paged; uint32_t t; } s_did[DID] IN_PSRAM;
static unsigned     s_did_in, s_did_out;
static portMUX_TYPE s_did_lock = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t s_frames;             /* so often the screen was drawn anew: who has that one needs no other */

static void wake_pages(void);                   /* then: the pages that wait for a picture get it */
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)a; (void)px;
    if (lv_display_flush_is_last(d)) { s_frames++; wake_pages(); }
    lv_display_flush_ready(d);
}
static void redraw(lv_event_t *e) { (void)e; lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, NULL); }
static uint32_t lvgl_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
/* A page says every 120 ms that its finger still rests. As long as it has said nothing, what it did is on its way, and no time has gone by for the
 * finger: else each drag over a slow Wi-Fi would begin with a long press. After QUIET_MS the time goes on without it */
#define QUIET_MS 1500
static void finger(lv_indev_t *i, lv_indev_data_t *d)
{
    static int16_t x, y;
    static bool down, paged;
    static uint32_t at, came;                    /* the last point's time, and when it was taken */
    (void)i;
    taskENTER_CRITICAL(&s_did_lock);
    if (s_did_out != s_did_in) {
        const unsigned k = s_did_out++ % DID;
        x = s_did[k].x; y = s_did[k].y; down = s_did[k].down;
        d->timestamp = at = s_did[k].t;
        paged = s_did[k].paged;
        came = lvgl_ms();
        d->continue_reading = s_did_out != s_did_in;
    }
    else if (down && paged && lvgl_ms() - came < QUIET_MS) d->timestamp = at;
    taskEXIT_CRITICAL(&s_did_lock);
    d->point.x = x;
    d->point.y = y;
    d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void headless_turn(bool upright)
{
    if (!s_disp || upright == (lv_display_get_horizontal_resolution(s_disp) == H)) return;
    lv_display_set_resolution(s_disp, upright ? H : W, upright ? W : H);
    lv_display_set_buffers(s_disp, s_px, NULL, BYTES, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_obj_invalidate(lv_display_get_screen_active(s_disp));
}

/* ---- the finger ---- */
static void touch_at(int x, int y, bool down, uint32_t t, bool paged)
{
    s_x = (int16_t)x;
    s_y = (int16_t)y;
    taskENTER_CRITICAL(&s_did_lock);
    if (s_did_in - s_did_out == DID) s_did_in--;            /* full: the newest instead of the one before it */
    s_did[s_did_in % DID].x = (int16_t)x; s_did[s_did_in % DID].y = (int16_t)y; s_did[s_did_in % DID].down = down; s_did[s_did_in % DID].t = t ? t : 1; s_did[s_did_in % DID].paged = paged;
    s_did_in++;
    taskEXIT_CRITICAL(&s_did_lock);
    lvgl_port_task_wake(LVGL_PORT_EVENT_USER, NULL);        /* its timer looks at it: ui_glide counts on that */
}
static void touch(int x, int y, bool down) { touch_at(x, y, down, lvgl_ms(), false); }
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
    if (!strcmp(l, "codec")) {                  /* the song goes on and nothing is heard: where is it lost? */
        static char m[200] IN_PSRAM;
        board_codec_look(m, sizeof m);
        printf("TD OK codec loudest since the last time %d of 32767; %s\n", spk_out_loudest(), m);
        return;
    }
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
        net_join(l + 5, pass ? pass : "", false);
        printf("TD OK wifi %s\n", l + 5);       /* not the password */
        return;
    }
    if (!strcmp(l, "up")) touch(s_x, s_y, false);
    else if (sscanf(l, "down %d %d", &a, &b) == 2 || sscanf(l, "move %d %d", &a, &b) == 2) touch(a, b, true);
    else if ((ms = 300, sscanf(l, "swipe %d %d %d %d %d", &a, &b, &c, &d, &ms)) >= 4) swipe(a, b, c, d, ms > 10000 ? 10000 : ms);
    else if ((ms = 80, sscanf(l, "tap %d %d %d", &a, &b, &ms)) >= 2) { touch(a, b, true); wait_ms(ms > 10000 ? 10000 : ms); touch(a, b, false); }
    else if ((how[0] = 0, sscanf(l, "key %15s %7s", name, how)) >= 1 && key(name, !strcmp(how, "long"))) { }
    else { printf("TD ERR what is \"%s\"? size, tap, down, move, up, swipe, key, shot, wifi, forget, ip, mem, codec\n", l); return; }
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
 *   /touch?p=x,y,d,ms;...  what the finger did, with the times. d: 1 down or moved, 0 up. ms: since it was put down
 *   /touch?x=&y=&d=        the same for one, now
 *   /key?name=[&long=1]
 *   /open                  whoever asks is content with the deck's own network, and isn't asked to sign in any more
 *   /download?n=           the songs of the DOWNLOAD that has this number: X-D says it with the picture
 *   /mem                   how much memory is free, as text
 *   /stacks                of every task: its stack, and the least of it that was ever free
 *   /have, /put            files for the library: board/web_put.h
 * Anybody on the network can use it: it is for a board on a desk, which is why only this build has it. */
static const char k_page[] =
"<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1,user-scalable=no'>"
"<title>Tape Deck " DIGITS "</title>"
"<style>html,body{margin:0;height:100%;background:#111;color:#bbb;font:14px system-ui,sans-serif}"
"body{display:flex;flex-direction:column;align-items:center}"
/* as large as the screen of 4.3 inches is in the hand: 233 of its points are an inch. How many of the page's points an inch has, the
 * browser doesn't say: 127 on a MacBook's own screen */
"#w{flex:none;overflow:hidden}canvas{display:block;touch-action:none;cursor:pointer;-webkit-tap-highlight-color:transparent;-webkit-touch-callout:none;-webkit-user-select:none;user-select:none}"
"#k{flex:none;padding:6px;display:flex;gap:6px;flex-wrap:wrap;justify-content:center;align-items:center}"
"button{background:#222;color:#f5a623;border:1px solid #f5a623;border-radius:4px;padding:6px 10px;font:inherit}"
"#no{position:fixed;inset:0;background:#000a;display:flex;align-items:center;justify-content:center}#no[hidden]{display:none}#re{font-size:20px;padding:16px 28px}"
"#u,#ub{flex-basis:100%;text-align:center}#u:empty{display:none}#ub{accent-color:#f5a623;height:8px;max-width:480px}</style>"
"<div id=w><canvas id=c width=480 height=800></canvas></div><div id=no hidden><button id=re>REFRESH</button></div>"
/* a line nobody sees: a phone shows its keyboard only for one of these, and only when a finger has just touched the page */
"<input id=t enterkeyhint=go autocapitalize=off autocomplete=off autocorrect=off spellcheck=false style='position:fixed;left:0;top:0;width:1px;height:1px;opacity:0;border:0;padding:0;font-size:16px'>"
"<div id=k><span id=pb style='display:none'><button id=po>OPEN IN BROWSER</button> or type tapedeck-" DIGITS ".local there</span><span id=s>connecting</span> <button id=kb style='display:none'>KEYBOARD</button> <button id=af>ADD FILES</button><button id=ad>ADD FOLDER</button><span id=u></span><progress id=ub max=1 value=0 hidden></progress><input id=ff type=file multiple hidden><input id=fd type=file webkitdirectory hidden></div>"
"<script>"
"const $=i=>document.getElementById(i),c=document.getElementById('c'),g=c.getContext('2d'),s=document.getElementById('s'),k=document.getElementById('k');"
/* what DOWNLOAD was tapped for has a number. The one that is there when the page comes is an old one */
"let gave=null;function save(n){if(gave===null||n==='0'){if(gave===null)gave=n;return}if(n===gave)return;gave=n;"
"const a=document.createElement('a');a.href='/download?n='+n;a.download='';document.body.append(a);a.click();a.remove()}"
"const rest=n=>new Promise(f=>setTimeout(f,n));"
"let have=0,down=false,busy=false,wh=null,wt=0;"
/* on a phone as large as the page lets it be, whole; elsewhere as large as the screen of 4.3 inches is in the hand */
/* a phone that joined the deck's own network shows this page in a window for signing in, which can do less than its browser. The deck is told
 * first that this phone is content, or the phone leaves the network with the window */
"const portal=location.search=='?portal';if(portal){document.getElementById('pb').style.display='';document.getElementById('po').onclick=async()=>{"
"try{await fetch('/open')}catch(e){}window.open('http://tapedeck-" DIGITS ".local/','_blank')}}"
/* While a phone's keyboard is up, only what is above the deck's own keyboard is shown, in the room that is left: where that room is, the browser
 * says, which would rather push the page up. Whether it is up is seen by the room it takes: some browsers make the page smaller, others don't */
"const t=$('t'),w=$('w'),vv=window.visualViewport,phone=matchMedia('(pointer:coarse)').matches;let open=false,keys_at=0,tall=0,wide=0;"
"function up(){const h=vv?vv.height:innerHeight;if(wide!=innerWidth){wide=innerWidth;tall=0}tall=Math.max(tall,h);return h<tall-120}"
"function fit(){const part=up()&&phone&&open&&keys_at>0,h=part?keys_at:c.height;let z=127/233;"
"if(phone)z=part?Math.min(innerWidth/c.width,vv?vv.height/h:innerHeight/h):Math.min(innerWidth/c.width,(innerHeight-Math.max(30,k.offsetHeight))/h);"
"c.style.width=c.width*z+'px';c.style.height=c.height*z+'px';w.style.height=h*z+'px';k.style.visibility=part?'hidden':'';"
"w.style.cssText+=part?';position:fixed;top:'+(vv?vv.offsetTop:0)+'px;left:'+((vv?vv.offsetLeft:0)+(innerWidth-c.width*z)/2)+'px':';position:static'}"
"if(vv){vv.addEventListener('resize',fit);vv.addEventListener('scroll',fit)}"
"addEventListener('resize',fit);"
"fit();"
/* the picture comes as a JPEG the chip made, with its number in a header: who has that one is told so, and asks again a little later */
/* asked once, answered when the screen has changed (or after 20 s that it hasn't): nothing is asked again and again */
/* No answer for longer than that, or none to a tap within 3 s: the browser has lost the connection without saying so. Then it is asked for
 * the picture as such, which comes at once; if it doesn't, twice, the page stops, takes no touches, and shows a key to go on. It stays
 * dark after that until the first picture is there */
"let live=false,lp=[0,0],ask=null,probe=false,again=null;const no=$('no'),re=$('re');"
"function dead(){if(live){wend();if(down){down=false;put(lp[0],lp[1],0,performance.now())}}live=false}"
"function look(){const a=ask;if(a)setTimeout(()=>{if(ask===a){probe=true;a.abort()}},3000)}"
"async function screen(){for(let bad=0;;){const a=ask=new AbortController(),y=setTimeout(()=>a.abort(),have?25000:5000);try{"
"const r=await fetch('http://'+location.hostname+':81/frame?have='+have,{cache:'no-store',signal:a.signal});ask=null;"
"if(r.status==200){const n=+r.headers.get('X-N'),b=await createImageBitmap(await r.blob());have=n;save(r.headers.get('X-D'));keys_at=+r.headers.get('X-T');field(r.headers.get('X-K')==='1');"
"if(c.width!=b.width||c.height!=b.height){c.width=b.width;c.height=b.height;fit()}"
"g.drawImage(b,0,0);b.close();no.hidden=true;s.textContent='Tape Deck " DIGITS "'}else if(r.status!=204)throw 0;bad=0;live=true}"
"catch(e){have=0;if(probe)bad=0;else{dead();s.textContent='no answer';if(++bad>1){ask=null;clearTimeout(y);no.hidden=false;re.disabled=false;re.textContent='REFRESH';await new Promise(f=>again=f);re.disabled=true;re.textContent=s.textContent='CONNECTING';bad=0}"
"else await rest(1000)}}"
"clearTimeout(y);ask=null;probe=false}}"
"re.onclick=()=>again&&again();"
"function at(e){const r=c.getBoundingClientRect(),z=Math.min(r.width/c.width,r.height/c.height),"
"x=(e.clientX-r.left-(r.width-c.width*z)/2)/z,y=(e.clientY-r.top-(r.height-c.height*z)/2)/z;"
"return[Math.max(0,Math.min(c.width-1,Math.round(x))),Math.max(0,Math.min(c.height-1,Math.round(y)))]}"
/* Every point goes to the deck with its time, as many at once as there are by when the last ones have arrived: the way there takes longer
 * than a finger takes from one point to the next, and how fast it was when it let go is what a list is thrown with */
"let q=[],t0=0,moved=0;"
"async function send(){if(busy)return;busy=true;while(q.length){const b=q.splice(0,24);try{await fetch('/touch?p='+b.map(p=>p.join(',')).join(';'))}"
"catch(e){const l=b[b.length-1];if(!l[2])q.unshift(l);await new Promise(f=>setTimeout(f,300))}}busy=false}"
"function put(x,y,d,t,first){moved=performance.now();if(first)t0=t;q.push([x,y,d,Math.max(0,Math.round(t-t0))]);send()}"
"function touch(e,d,first){const p=lp=at(e);put(p[0],p[1],d,e.timeStamp,first)}"
/* a finger that rests says so, too: the deck can't tell one from points that are still on their way, and would take a drag for a long press */
"setInterval(()=>{if(down&&performance.now()-moved>110)put(lp[0],lp[1],1,performance.now())},120);"
"c.onpointerdown=e=>{if(!live)return;c.setPointerCapture(e.pointerId);wend();down=true;touch(e,1,1);e.preventDefault()};"
"c.onpointermove=e=>{if(down)touch(e,1)};"
"c.onpointerup=c.onpointercancel=e=>{if(down){down=false;touch(e,0);look()}};"
/* two fingers on a trackpad, or a wheel: a finger put down where the pointer is, moved as far as was scrolled, and lifted when that
 * stops or the edge of the screen is reached */
"function wend(){if(!wh)return;clearTimeout(wt);const x=wh[0],y=Math.round(wh[1]);wh=null;put(x,y,0,performance.now());look()}"
"c.addEventListener('wheel',e=>{e.preventDefault();if(down||!live)return;if(!wh){const p=at(e);wh=[p[0],p[1]];put(p[0],p[1],1,e.timeStamp,1)}"
"const y=wh[1]-e.deltaY*c.width/c.getBoundingClientRect().width*(e.deltaMode?16:1),edge=y<0||y>c.height-1;"
"wh[1]=Math.max(0,Math.min(c.height-1,y));put(wh[0],Math.round(wh[1]),1,e.timeStamp);clearTimeout(wt);if(edge)wend();else wt=setTimeout(wend,140)},{passive:false});"
/* files and folders for the library: picked, or dropped on the page. One after the other; one that is there already isn't sent */
"const u=$('u');let todo=[],ups=false,un=0,ut=0,uh=0,ux=0,ug='';"
"const post=(a,b,on)=>new Promise(f=>{const x=new XMLHttpRequest();x.open('POST',a);x.setRequestHeader('X-Deck','1');if(on)x.upload.onprogress=on;"
"x.onload=()=>f(x.status==200?x.responseText:'');x.onerror=()=>f('');x.send(b)});"
"const tell=(t,p)=>{u.textContent=t;const b=$('ub');b.hidden=p===undefined;if(p===null)b.removeAttribute('value');else b.value=p||0;fit()};"
"async function putall(){if(ups)return;ups=true;while(todo.length){const[p,f]=todo.shift();let a='';if(todo.length)todo[0][1].slice(0,1).arrayBuffer().catch(()=>{});"
"for(let i=0;i<5&&!a;i++){if(i)await rest(2000);const w=(un+uh+ux+1)+' of '+ut;tell(w+': '+f.name,null);a=await post('/have',f.size+'\\n'+p);"
/* a file that is in a cloud is fetched by the computer when it is read: that comes first, or the deck would wait for it in vain */
"if(a=='send'){const y=setTimeout(()=>tell(w+', waiting for this device to fetch '+f.name,null),1000);"
"try{await f.slice(0,1).arrayBuffer()}catch(x){a='no'}clearTimeout(y)}"
"if(a=='send')a=await post('/put',new Blob([p+'\\n',f]),e=>tell(w+', '+Math.round(e.loaded/e.total*100)+' %: '+f.name,e.loaded/e.total));if(a=='bad')a=''}"
"if(a=='ok')un++;else if(a=='have')uh++;else ux++;if(a=='full'){ux+=todo.length;todo=[];ug=' The memory stick is full.'}}"
"tell(un+' added'+(uh?', '+uh+' already there':'')+(ux?', '+ux+' not added':'')+'.'+ug);un=uh=ux=ut=0;ug='';ups=false}"
"const songs=/\\.(mp3|m4a|mp4|aac|flac|wav|aiff?|aifc|wma|opus|ogg|jpe?g|png|lrc)$/i;"
"function add(l){l=l.filter(([p])=>songs.test(p)&&!/(^|\\/)\\./.test(p)).map(([p,f])=>[p.normalize('NFC'),f]);if(!l.length&&!ups){tell('No music in there');return}"
"todo.push(...l);ut+=l.length;putall()}"
"for(const[b,i]of[['af','ff'],['ad','fd']]){$(b).onclick=e=>{e.target.blur();if(!ups)tell(i=='fd'?'Reading the folder once it is picked...':'Reading the files once they are picked...',null);$(i).click()};$(i).oncancel=()=>{if(!ups)tell('')};"
"$(i).onchange=e=>{add([...e.target.files].map(f=>[f.webkitRelativePath||f.name,f]));e.target.value=''}}"
"if(!('webkitdirectory'in $('fd')))$('ad').style.display='none';"
"async function walk(e,l){if(e.isFile){try{l.push([e.fullPath.slice(1),await new Promise((f,n)=>e.file(f,n))])}catch(x){}return}"
"const r=e.createReader();for(;;){const k=await new Promise(f=>r.readEntries(f,()=>f([])));if(!k.length)return;for(const i of k)await walk(i,l)}}"
"addEventListener('dragover',e=>e.preventDefault());addEventListener('drop',async e=>{e.preventDefault();if(!ups)tell('Reading what was dropped...',null);"
"const s=[...e.dataTransfer.items].map(i=>i.webkitGetAsEntry&&i.webkitGetAsEntry()).filter(i=>i),l=[];for(const i of s)await walk(i,l);add(l)});"
"addEventListener('beforeunload',e=>{if(ups)e.preventDefault()});"
/* the computer's keys, one after the other in the order they were pressed */
"let keys=Promise.resolve();"
"function key(n){if(!live)return;keys=keys.then(()=>fetch('/type?c='+n).catch(()=>{}))}"
"const kb=$('kb');"
"document.addEventListener('keydown',e=>{if(e.metaKey||e.ctrlKey||e.altKey)return;"
"if(e.target===t){if(e.key==='Enter'){key(13);e.preventDefault()}return}"
"const n=e.key==='Backspace'?8:e.key==='Enter'?13:[...e.key].length===1?e.key.codePointAt(0):0;if(!n)return;e.preventDefault();key(n)});"
/* a phone's keyboard: what it puts into the unseen line, and what it takes out of it; a blank stays in it, so there is always something to take out */
"t.value=' ';"
"t.addEventListener('input',e=>{if(e.inputType&&e.inputType.startsWith('delete'))key(8);else if(e.inputType==='insertLineBreak')key(13);"
"else for(const ch of(e.data||''))key(ch.codePointAt(0));t.value=' '});"
/* a line to type into came up on the deck or went: the phone's keyboard with it, where the browser lets it come by itself; else the key */
/* Whether the keyboard really came is seen by the room it takes (up), not by where the focus is: an iPhone gives the unseen line the
 * focus when the page asks for it outside a touch, and shows no keyboard; the key was hidden then, and nothing could be typed */
"function key_or_not(){kb.style.display=open&&phone&&!up()?'':'none'}"
"function field(on){if(on===open)return;open=on;fit();if(!phone)return;if(on){t.focus({preventScroll:true});setTimeout(key_or_not,500)}"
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
    const char *p = k_page;
    for (const char *z; (z = strstr(p, DIGITS)); p = z + sizeof DIGITS - 1)
        if (httpd_resp_send_chunk(r, p, z - p) != ESP_OK || (*deck_digits() && httpd_resp_sendstr_chunk(r, deck_digits()) != ESP_OK)) return ESP_FAIL;
    if (httpd_resp_sendstr_chunk(r, p) != ESP_OK) return ESP_FAIL;
    return httpd_resp_send_chunk(r, NULL, 0);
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

/* ---- songs for the browser to save ---- */
typedef struct { uint32_t *ids, n; char name[160]; bool zip; } give_t;
static give_t   s_give;                         /* the last one that was asked for: with the display lock */
static uint32_t s_give_n, s_give_to, s_toucher; /* its number, and whose it is */
static uint32_t peer_of(int fd)                 /* the end of its address, which tells those of a network apart */
{
    struct sockaddr_storage a;
    socklen_t n = sizeof a;
    if (getpeername(fd, (struct sockaddr *)&a, &n)) return 0;
#if CONFIG_LWIP_IPV6
    if (a.ss_family == AF_INET6) return ((struct sockaddr_in6 *)&a)->sin6_addr.un.u32_addr[3];
#endif
    return ((struct sockaddr_in *)&a)->sin_addr.s_addr;
}
static uint32_t peer(httpd_req_t *r) { return peer_of(httpd_req_to_sockfd(r)); }
void headless_give(uint32_t *ids, uint32_t n, bool zip, const char *name)
{
    free(s_give.ids);
    s_give = (give_t){ .ids = ids, .n = n, .zip = zip };
    snprintf(s_give.name, sizeof s_give.name, "%s", name);
    if (!s_give_n) s_give_n = esp_random() >> 1;                    /* a page that is still open from before a restart doesn't know it */
    s_give_n = s_give_n == INT32_MAX ? 1 : s_give_n + 1;
    s_give_to = s_toucher;
    lv_obj_invalidate(lv_display_get_screen_active(s_disp));        /* a new picture takes the number to the page */
}
static bool song_path(void *ctx, uint32_t i, char *out, size_t cap)
{
    const give_t *g = ctx;
    return cap >= LIB_PATH_MAX && *library_path(g->ids[i], out);
}
static bool give_put(void *ctx, const void *d, size_t n)            /* the music comes first; and a browser may ask somebody before it goes on */
{
    const char *p = d;
    int64_t since = esp_timer_get_time();
    while (!disk_free()) vTaskDelay(pdMS_TO_TICKS(20));
    while (n) {
        const int k = httpd_send(ctx, p, n);
        if (k > 0) { p += k; n -= (size_t)k; since = esp_timer_get_time(); continue; }
        if (k != HTTPD_SOCK_ERR_TIMEOUT || esp_timer_get_time() - since > 120 * 1000000LL) return false;
    }
    return true;
}
static bool give_head(httpd_req_t *r, const char *name, const char *end, uint64_t size)
{
    char h[1024];
    int m = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nCache-Control: no-store\r\nContent-Length: %llu\r\n"
                     "Content-Disposition: attachment; filename*=UTF-8''", (unsigned long long)size);
    for (int k = 0; k < 2; k++, name = end)
        for (const uint8_t *c = (const uint8_t *)name; *c && m < (int)sizeof h - 16; c++) {
            const bool plain = (*c | 32) >= 'a' && (*c | 32) <= 'z';
            m += snprintf(h + m, sizeof h - (size_t)m, plain || (*c >= '0' && *c <= '9') || *c == '.' || *c == '-' ? "%c" : "%%%02X", *c == '/' || *c == ':' ? '-' : *c);
        }
    m += snprintf(h + m, sizeof h - (size_t)m, "\r\n\r\n");
    return give_put(r, h, (size_t)m);
}
static _Atomic int s_giving;
static void give_task(void *arg)                /* only there for as long as it takes */
{
    httpd_req_t *r = arg;
    give_t *g = r->user_ctx;
    enum { PIECE = 16384 };
    uint8_t *buf = heap_caps_malloc(PIECE, MALLOC_CAP_SPIRAM);
    bool ok = false, none = true;
    const int64_t from = esp_timer_get_time();
    uint64_t size = 0;
    disk_back();
    net_quick(true);
    if (buf && g->zip) {
        zip_out_t *z = zip_plan(g->n, song_path, g);
        if (z) {
            none = false;
            size = zip_size(z);
            ok = give_head(r, g->name, ".zip", size) && zip_send(z, buf, PIECE, give_put, r);
            zip_free(z);
        }
    } else if (buf) {
        char path[LIB_PATH_MAX];
        bf_t *f = song_path(g, 0, path, sizeof path) ? bf_open(path, BF_READ) : NULL;
        if (f) {
            none = false;
            size = bf_size(f);
            const char *name = strrchr(path, '/');
            ok = give_head(r, name ? name + 1 : path, "", size);
            for (uint64_t at = 0; ok && at < size; ) {
                const size_t k = size - at < PIECE ? (size_t)(size - at) : PIECE;
                ok = bf_read(f, buf, k) == k && give_put(r, buf, k);
                at += k;
            }
            bf_close(f);
        }
    }
    if (none) { httpd_resp_set_status(r, "204 No Content"); ok = httpd_resp_send(r, NULL, 0) == ESP_OK; ESP_LOGW(TAG, "download: no file is there"); }
    else ESP_LOGI(TAG, "download: %u songs, %llu KB in %u s%s", (unsigned)g->n, (unsigned long long)(size / 1024), (unsigned)((esp_timer_get_time() - from) / 1000000), ok ? "" : ", broken off");
    const httpd_handle_t h = r->handle;
    const int fd = httpd_req_to_sockfd(r);
    net_quick(false);
    r->user_ctx = NULL;
    httpd_req_async_handler_complete(r);
    if (!ok) httpd_sess_trigger_close(h, fd);
    free(buf);
    free(g->ids);
    free(g);
    s_giving--;
    vTaskDeleteWithCaps(NULL);
}
bool headless_busy(void) { return s_giving || web_putting(); }
static esp_err_t give_get(httpd_req_t *r)
{
    give_t *g = NULL;
    httpd_req_t *own = NULL;
    lvgl_port_lock(0);
    if (s_give.ids && s_give.n && (uint32_t)asked(r, "n", 0) == s_give_n && s_giving < 2 && !update_installing() && (g = malloc(sizeof *g))) {
        *g = s_give;
        if ((g->ids = malloc(s_give.n * sizeof *g->ids))) memcpy(g->ids, s_give.ids, s_give.n * sizeof *g->ids); else { free(g); g = NULL; }
    }
    lvgl_port_unlock();
    if (g && httpd_req_async_handler_begin(r, &own) == ESP_OK) {
        own->user_ctx = g;
        s_giving++;
        if (xTaskCreatePinnedToCoreWithCaps(give_task, "download", 8192, own, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return ESP_OK;
        s_giving--;
        own->user_ctx = NULL;
        httpd_req_async_handler_complete(own);
    }
    if (g) { free(g->ids); free(g); }
    httpd_resp_set_status(r, "204 No Content");         /* the page stays as it is */
    return httpd_resp_send(r, NULL, 0);
}

/* ---- the picture for the pages ----
 * A page asks once and is answered when the screen has changed: nothing goes over the Wi-Fi while it stands still. After 20 s it is told that
 * nothing is new. Until then only its connection is kept in mind, and nobody waits with it: the server's one task sleeps until a
 * connection has something to say or it is woken because the screen was drawn (wake_pages). So several pages get along, and a picture is
 * made once for all that lack it. The answer is written here and not by the server, which would keep a copy of the whole request for that.
 * This is the second server's only request (port 81): the first one's touches and keys aren't kept waiting. */
#define PAGES    3
#define NONE_US  (20 * 1000000ll)
typedef struct { int fd; uint32_t have; int64_t since; } page_t;      /* fd 0: none; the network's begin far above that */
static page_t s_page[PAGES];                    /* the server's task alone, as all below but wake_pages */
static httpd_handle_t s_pics;
static esp_timer_handle_t s_pace;
static _Atomic int  s_waiting;
static _Atomic bool s_woken;
static void answer_pages(void *arg);
static void wake_pages(void)                    /* any task */
{
    if (s_pics && s_waiting && !atomic_exchange(&s_woken, true) && httpd_queue_work(s_pics, answer_pages, NULL) != ESP_OK) s_woken = false;
}
static void on_pace(void *arg) { (void)arg; wake_pages(); }
static void page_done(page_t *p) { if (p->fd) s_waiting--; *p = (page_t){ 0 }; }
static bool to_page(int fd, const void *d, size_t n)
{
    for (const char *b = d; n;) {
        const int k = httpd_socket_send(s_pics, fd, b, n, 0);
        if (k <= 0) return false;
        b += k; n -= (size_t)k;
    }
    return true;
}
static void on_page_gone(httpd_handle_t h, int fd)
{
    (void)h;
    for (int i = 0; i < PAGES; i++) if (s_page[i].fd == fd) page_done(&s_page[i]);
    close(fd);
}
#define FOR_ALL "Cache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\nAccess-Control-Expose-Headers: X-N, X-K, X-T, X-D\r\n"
#define NO_NEWS "HTTP/1.1 204 No Content\r\n" FOR_ALL "\r\n"
#define NO_GOOD "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n" FOR_ALL "\r\n"
/* The screen as a JPEG, and the number of what is in it. false: it can't be made */
static bool picture(const uint8_t **b, uint32_t *size, uint32_t *n, int *keys)
{
    static jpeg_encoder_handle_t enc;
    static uint8_t *out;
    static size_t out_most;
    if (!enc) {
        const jpeg_encode_engine_cfg_t eng = { .timeout_ms = 500 };
        const jpeg_encode_memory_alloc_cfg_t out_cfg = { .buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER };
        if (!out) out = jpeg_alloc_encoder_mem(BYTES / 3, &out_cfg, &out_most);
        if (!out || jpeg_new_encoder_engine(&eng, &enc) != ESP_OK) { enc = NULL; ESP_LOGE(TAG, "no JPEG encoder for the page"); return false; }
    }
    lvgl_port_lock(0);
    const int w = lv_display_get_horizontal_resolution(s_disp), h = lv_display_get_vertical_resolution(s_disp);
    lv_refr_now(s_disp);
    *n = s_frames ? s_frames : 1;
    lv_obj_t *k = keys_in(lv_layer_top());                   /* a line to type into is up: a phone shows its keyboard, and only what is above ours */
    if (!k) k = keys_in(lv_screen_active());
    lv_area_t at = { 0 };
    if (k) lv_obj_get_coords(k, &at);
    *keys = !k ? -1 : at.y1 > 0 ? (int)at.y1 : 0;
    lvgl_port_unlock();
    const jpeg_encode_cfg_t cfg = { .height = (uint32_t)h, .width = (uint32_t)w, .src_type = JPEG_ENCODE_IN_FORMAT_RGB565, .sub_sample = JPEG_DOWN_SAMPLING_YUV420, .image_quality = 60 };
    /* Straight from what LVGL draws into, which is made the way the encoder wants its input (headless_start): no copy of
     * 768 KB to keep and to make for every picture. LVGL may draw meanwhile, so a picture can be of two moments; the next
     * one puts that right. */
    const esp_err_t e = jpeg_encoder_process(enc, &cfg, s_px, BYTES, out, (uint32_t)out_most, size);
    if (e != ESP_OK) { ESP_LOGE(TAG, "JPEG of the screen: %s", esp_err_to_name(e)); return false; }
    *b = out;
    return true;
}
static void answer_pages(void *arg)
{
    static int64_t last;
    static char head[360] IN_PSRAM;
    (void)arg;
    s_woken = false;
    const int64_t now = esp_timer_get_time();
    bool lacks = false;
    for (int i = 0; i < PAGES; i++) {
        page_t *p = &s_page[i];
        if (!p->fd) continue;
        if (p->have != s_frames || !s_frames) lacks = true;
        else if (now - p->since > NONE_US) { to_page(p->fd, NO_NEWS, sizeof NO_NEWS - 1); page_done(p); }
    }
    if (!lacks) return;
    /* no more pictures than are drawn: each is the whole screen packed and sent, and the music comes first */
    if (now - last < DRAWS_MS * 1000) {
        if (!esp_timer_is_active(s_pace)) esp_timer_start_once(s_pace, (uint64_t)(DRAWS_MS * 1000 - (now - last)));
        return;
    }
    last = now;
    const uint8_t *b = NULL;
    uint32_t size = 0, n = 0;
    int keys = -1;                                           /* where the keyboard on the screen begins, -1: there is none */
    const bool ok = picture(&b, &size, &n, &keys);
    for (int i = 0; i < PAGES; i++) {
        page_t *p = &s_page[i];
        if (!p->fd || p->have == n) continue;
        const int fd = p->fd;
        page_done(p);
        if (!ok) { to_page(fd, NO_GOOD, sizeof NO_GOOD - 1); continue; }
        const int k = snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n" FOR_ALL "X-N: %u\r\nX-K: %d\r\nX-T: %d\r\nX-D: %u\r\n\r\n",
                               (unsigned)size, (unsigned)n, keys >= 0, keys > 0 ? keys : 0, s_give_to == peer_of(fd) ? (unsigned)s_give_n : 0u);
        if (!to_page(fd, head, (size_t)k) || !to_page(fd, b, size)) httpd_sess_trigger_close(s_pics, fd);      /* it got half of it */
    }
}
static esp_err_t frame_get(httpd_req_t *r)
{
    const int fd = httpd_req_to_sockfd(r);
    page_t *p = NULL;
    for (int i = 0; i < PAGES; i++) if (s_page[i].fd == fd || (!p && !s_page[i].fd)) p = &s_page[i];
    if (!p) return httpd_resp_send_500(r);      /* there are as many as connections */
    const int now = 1;                          /* the end of a picture, less than a packet, doesn't wait until all before it has arrived */
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &now, sizeof now);
    page_done(p);
    *p = (page_t){ fd, (uint32_t)asked(r, "have", 0), esp_timer_get_time() };
    s_waiting++;                                /* before the look at what there is: a picture drawn from now on wakes this task */
    answer_pages(NULL);
    return ESP_OK;
}

static esp_err_t touch_get(httpd_req_t *r)
{
    s_toucher = peer(r);
    net_quick_for(QUICK_MS);
    static char q[512] IN_PSRAM, p[512] IN_PSRAM;            /* the server has one task */
    if (httpd_req_get_url_query_str(r, q, sizeof q) == ESP_OK && httpd_query_key_value(q, "p", p, sizeof p) == ESP_OK) {
        static uint32_t from;                    /* the page's clock and this one: as if the point that was quickest here had taken no time */
        static bool on;
        const uint32_t now = lvgl_ms();
        uint32_t last = 0;
        int x, y, d, n;
        unsigned t;
        for (const char *c = p; sscanf(c, "%d,%d,%d,%u%n", &x, &y, &d, &t, &n) == 4; c += n + (c[n] == ';')) last = t;
        if (!on || (int32_t)(from + last - now) > 0) from = now - last;
        for (const char *c = p; sscanf(c, "%d,%d,%d,%u%n", &x, &y, &d, &t, &n) == 4; c += n + (c[n] == ';')) {
            if (d && !on && t <= last) from = now - last;     /* a new touch has a new clock */
            on = d != 0;
            touch_at(x, y, on, (int32_t)(from + t - now) > 0 ? now : from + t, true);
        }
    } else touch(asked(r, "x", s_x), asked(r, "y", s_y), asked(r, "d", 0) != 0);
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
        else if (c == 13) { if (lv_obj_send_event(k, LV_EVENT_READY, NULL) == LV_RESULT_OK) lv_obj_send_event(t, LV_EVENT_READY, NULL); }      /* as its OK key does: some wait for it at the keys, some at the line. Not OK: the keys are gone, and the line with them */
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
    char m[420];
    uint32_t n, ms, lost, reads, asked;
    mem(m, sizeof m);
    usb_stick_stalls(&n, &ms, &lost);
    ahead_sum(&reads, &asked);
    size_t k = strlen(m);
#ifdef TD_RADIO_FIND
    k += (size_t)snprintf(m + k, sizeof m - k, "\nradio: state %d, trouble %d, %u ms ahead", radio_state(), radio_trouble(), (unsigned)radio_ahead_ms());
#endif
    snprintf(m + k, sizeof m - k, "\nstick: %u times it stopped answering (the last one for %u ms), %u times it had to be put in anew; %u reads took %u requests; running for %u s\n",
             (unsigned)n, (unsigned)ms, (unsigned)lost, (unsigned)reads, (unsigned)asked, (unsigned)(esp_timer_get_time() / 1000000));
    httpd_resp_set_type(r, "text/plain");
    return httpd_resp_sendstr(r, m);
}
#if defined(CONFIG_HEAP_USE_HOOKS) && !defined(CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS)
#define WHO_HOLDS 1
static void who_line(const char *line, void *r) { httpd_resp_sendstr_chunk(r, line); }
static esp_err_t who_get(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/plain");
    who_holds(who_line, r);
    if (asked(r, "again", 0)) who_holds_again();
    return httpd_resp_sendstr_chunk(r, NULL);
}
#endif
/* The least of each task's stack that was ever free: a new stack is filled with one value, and what still has it was never used. (The chip
 * itself stops a task that leaves its stack: ESP_SYSTEM_HW_STACK_GUARD.) */
typedef struct { char name[configMAX_TASK_NAME_LEN]; uint32_t size, least; bool in; } stack_t_;
static int by_least(const void *a, const void *b) { const uint32_t x = ((const stack_t_ *)a)->least, y = ((const stack_t_ *)b)->least; return x < y ? -1 : x > y; }
static esp_err_t stacks_get(httpd_req_t *r)
{
    enum { MOST = 64 };
    stack_t_ *k = heap_caps_calloc(MOST, sizeof *k, MALLOC_CAP_SPIRAM);
    int n = 0;
    char line[96];
    if (!k) return ESP_ERR_NO_MEM;
    for (TaskIterator_t i = { 0 }; n < MOST && xTaskGetNext(&i) != -1; ) {
        TaskSnapshot_t s;
        if (!i.pxTaskHandle || vTaskGetSnapshot(i.pxTaskHandle, &s) != pdTRUE) continue;
        const uint8_t *low = xTaskGetStackStart(i.pxTaskHandle);
        snprintf(k[n].name, sizeof k[n].name, "%s", pcTaskGetName(i.pxTaskHandle));
        k[n].size = (uint32_t)((const uint8_t *)s.pxEndOfStack - low);
        k[n].in = esp_ptr_internal(low);
        k[n++].least = uxTaskGetStackHighWaterMark(i.pxTaskHandle);
    }
    qsort(k, (size_t)n, sizeof *k, by_least);
    httpd_resp_set_type(r, "text/plain");
    httpd_resp_sendstr_chunk(r, "least free   of   task (bytes; * its stack is in internal memory)\n");
    for (int i = 0; i < n; i++) {
        snprintf(line, sizeof line, "%8u %8u   %s%s\n", (unsigned)k[i].least, (unsigned)k[i].size, k[i].name, k[i].in ? " *" : "");
        httpd_resp_sendstr_chunk(r, line);
    }
    free(k);
    return httpd_resp_sendstr_chunk(r, NULL);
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
    if (i.state == NET_ONLINE) printf("TD OK ip %s: the screen is at http://" WEB_NAME "-%s.local/ and http://%s/\n", i.ip, deck_digits(), i.ip);
    else if (i.wired) printf("TD OK ip none: the network cable is in, and nothing there has given an address yet. Without the cable the Wi-Fi comes back\n");
    else printf("TD OK ip none: the Wi-Fi is %s. \"wifi <name> <password>\" joins a network\n", i.mode == NET_PROHIBIT ? "prohibited" : i.state == NET_JOINING ? "joining" : "on no network");
}
static void serve(void);
/* ---- on a network of its own: whoever joins is shown the page ---- */
static volatile bool s_own, s_names;
static uint32_t s_content[8];                   /* these have pressed OPEN IN BROWSER */
static unsigned s_contents;
static bool content(uint32_t who) { for (int i = 0; i < 8; i++) if (who && s_content[i] == who) return true; return false; }
static void names_task(void *arg)               /* there as long as that network is */
{
    static const uint8_t ip[4] = { 192, 168, 4, 1 };
    static uint8_t b[512] IN_PSRAM;
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    const struct sockaddr_in me = { .sin_family = AF_INET, .sin_port = htons(53) };
    const struct timeval wait = { .tv_sec = 1 };
    (void)arg;
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait) || bind(fd, (const struct sockaddr *)&me, sizeof me)) ESP_LOGE(TAG, "no names for the deck's own network");
    else while (s_own) {
        struct sockaddr_in to;
        socklen_t l = sizeof to;
        const int n = recvfrom(fd, b, sizeof b, 0, (struct sockaddr *)&to, &l);
        const size_t m = n > 0 ? dns_all(b, (size_t)n, sizeof b, ip) : 0;
        if (m) sendto(fd, b, m, 0, (const struct sockaddr *)&to, l);
    }
    if (fd >= 0) close(fd);
    s_names = false;
    vTaskDeleteWithCaps(NULL);
}
static esp_err_t open_get(httpd_req_t *r)
{
    const uint32_t who = peer(r);
    if (!content(who)) s_content[s_contents++ % 8] = who;
    httpd_resp_set_status(r, "204 No Content");
    return httpd_resp_send(r, NULL, 0);
}
/* Any page there isn't. A phone or a computer that has joined asks for one of its maker's and knows what it should say: what isn't that is
 * the page to sign in with */
static esp_err_t other_get(httpd_req_t *r, httpd_err_code_t e)
{
    if (!s_own) return httpd_resp_send_err(r, e, NULL);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    if (content(peer(r))) {                     /* it gets what it waits for */
        if (strstr(r->uri, "generate_204") || strstr(r->uri, "gen_204")) { httpd_resp_set_status(r, "204 No Content"); return httpd_resp_send(r, NULL, 0); }
        if (strstr(r->uri, "hotspot-detect") || strstr(r->uri, "/library/test/success")) return httpd_resp_sendstr(r, "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
        if (strstr(r->uri, "connecttest.txt")) { httpd_resp_set_type(r, "text/plain"); return httpd_resp_sendstr(r, "Microsoft Connect Test"); }
    }
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", "http://192.168.4.1/?portal");
    return httpd_resp_sendstr(r, "Tape Deck");       /* an iPhone wants some text with it */
}

static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    static bool was;
    static net_info_t i IN_PSRAM;
    (void)arg; (void)base; (void)id; (void)data;
    net_info(&i);
    if (i.state == NET_ONLINE) serve();
    s_own = i.own && i.state == NET_ONLINE;
    if (!s_own) memset(s_content, 0, sizeof s_content);
    if (s_own && !s_names) {
        s_names = true;
        if (xTaskCreatePinnedToCoreWithCaps(names_task, "names", 4096, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_names = false;
    }
    if ((i.state == NET_ONLINE) != was && (was = i.state == NET_ONLINE)) ESP_LOGI(TAG, "the screen is at http://" WEB_NAME "-%s.local/ and http://%s/", deck_digits(), i.ip);
}

/* Bonjour: the page is found as http://tapedeck-3f2a.local/, and browsers that list such pages show it. Beside the group's own announcer */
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
    static ms_what_t w = { .service = "_http._tcp.local", .also = WEB_NAME, .port = 80 };
    (void)arg;
    snprintf(w.name, sizeof w.name, WEB_NAME "-%s", deck_digits());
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
    cfg.max_uri_handlers = 16;
    cfg.lru_purge_enable = true;
    if (httpd_start(&h, &cfg) != ESP_OK) { ESP_LOGE(TAG, "no web page"); return; }
    {                                           /* the picture, from a server of its own: its request waits until the screen changes */
        static const httpd_uri_t frame = { .uri = "/frame", .method = HTTP_GET, .handler = frame_get };
        httpd_config_t c2 = cfg;
        c2.server_port = 81;
        c2.ctrl_port = cfg.ctrl_port + 1;
        c2.max_open_sockets = PAGES;
        c2.close_fn = on_page_gone;
        c2.send_wait_timeout = 2;               /* s: a page that takes nothing keeps the others waiting no longer */
        const esp_timer_create_args_t pace = { .callback = on_pace, .name = "pictures" };
        if (esp_timer_create(&pace, &s_pace) != ESP_OK || httpd_start(&s_pics, &c2) != ESP_OK || httpd_register_uri_handler(s_pics, &frame) != ESP_OK) ESP_LOGE(TAG, "no picture for the web page");
    }
    static const httpd_uri_t uris[] = {
        { .uri = "/", .method = HTTP_GET, .handler = page_get }, { .uri = "/screen", .method = HTTP_GET, .handler = screen_get },
        { .uri = "/touch", .method = HTTP_GET, .handler = touch_get }, { .uri = "/key", .method = HTTP_GET, .handler = key_get },
        { .uri = "/download", .method = HTTP_GET, .handler = give_get },
        { .uri = "/open", .method = HTTP_GET, .handler = open_get },
        { .uri = "/have", .method = HTTP_POST, .handler = web_have }, { .uri = "/put", .method = HTTP_POST, .handler = web_put },
        { .uri = "/stacks", .method = HTTP_GET, .handler = stacks_get },
        { .uri = "/mem", .method = HTTP_GET, .handler = mem_get },
#ifdef WHO_HOLDS
        { .uri = "/who", .method = HTTP_GET, .handler = who_get },
#endif
        { .uri = "/type", .method = HTTP_GET, .handler = type_get },
    };
    for (size_t i = 0; i < sizeof uris / sizeof *uris; i++) httpd_register_uri_handler(h, &uris[i]);
    httpd_register_err_handler(h, HTTPD_404_NOT_FOUND, other_get);
    if (xTaskCreatePinnedToCoreWithCaps(web_say, "web_say", 6144, NULL, 2, NULL, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) ESP_LOGE(TAG, "the page has no name on the network");
}

void headless_web_start(void)
{
    if (!s_disp) return;
    td_subscribe(TD_EVT_WIFI, on_wifi, NULL);
    on_wifi(NULL, NULL, 0, NULL);
}

static void put_turn(lv_timer_t *t) { (void)t; web_put_turn(); net_quick_turn(); wake_pages(); }      /* wake_pages: who has waited long enough */

/* LVGL's time, read from the chip's clock when LVGL asks. The port's own way is a timer every 5 ms that takes a mutex the
 * drawing task holds for as long as it handles a touch, a whole scroll's work: the timer's task (priority 22) waited for
 * it, so the drawing task ran at 22 meanwhile, above the speaker's task, and the sound ran dry for 80 to 100 ms */
esp_err_t headless_start(void)
{
    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.task_stack = 12288;                    /* the library and history screens read files */
    esp_err_t e = lvgl_port_init(&port);
    if (e != ESP_OK) return e;
    uint32_t chip = 0;
    if (esp_flash_read_id(NULL, &chip) == ESP_OK) ESP_LOGI(TAG, "the flash chip: %06x", (unsigned)chip);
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
            lv_timer_set_period(lv_display_get_refr_timer(s_disp), DRAWS_MS);
            lv_timer_create(put_turn, 1000, NULL);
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
