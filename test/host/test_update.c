/* New firmware from GitHub (src/app/update.c), into a pretended flash: only a whole, newer one for this board may ever be started. */
#include "app/update.h"
#include "app/app_events.h"
#include "app/awake.h"
#include "netkit/net_hold.h"
#include "net/net_wifi.h"
#include "radio/fetch.h"
#include "esp_ota_ops.h"
#include <stdatomic.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

#define SLOT 5000
static uint8_t s_flash[2][SLOT];
static const esp_partition_t k_slot[2] = { { SLOT, 0 }, { SLOT, 1 } };
static size_t s_at;
static int s_boot, s_open, s_aborted, s_valid, s_bad_write = -1;
static bool s_invalid, s_pending;
const esp_partition_t *esp_ota_get_running_partition(void) { return &k_slot[0]; }
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *f) { (void)f; return &k_slot[1]; }
const esp_partition_t *esp_ota_get_last_invalid_partition(void) { return s_invalid ? &k_slot[1] : NULL; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t *p, esp_ota_img_states_t *st) { CHECK(p == &k_slot[0]); *st = s_pending ? ESP_OTA_IMG_PENDING_VERIFY : ESP_OTA_IMG_VALID; return ESP_OK; }
esp_err_t esp_partition_read(const esp_partition_t *p, size_t at, void *o, size_t n) { CHECK(at + n <= p->size); memcpy(o, s_flash[p->no] + at, n); return ESP_OK; }
esp_err_t esp_ota_begin(const esp_partition_t *p, size_t n, esp_ota_handle_t *h) { CHECK(p == &k_slot[1] && n == OTA_WITH_SEQUENTIAL_WRITES && !s_open); s_open = 1; s_at = 0; *h = 7; return ESP_OK; }
esp_err_t esp_ota_write(esp_ota_handle_t h, const void *d, size_t n)
{
    CHECK(h == 7 && s_open);
    if (s_at + n > SLOT || (s_bad_write >= 0 && (size_t)s_bad_write < s_at + n)) return ESP_FAIL;
    memcpy(s_flash[1] + s_at, d, n); s_at += n;
    return ESP_OK;
}
/* as the real one: the last byte is the checksum */
static uint8_t sum(const uint8_t *p, size_t n) { uint8_t s = 0xEF; while (n--) s = (uint8_t)(s * 31 + *p++); return s; }
esp_err_t esp_ota_end(esp_ota_handle_t h) { CHECK(h == 7 && s_open); s_open = 0; return s_at > UP_HEAD && sum(s_flash[1], s_at - 1) == s_flash[1][s_at - 1] ? ESP_OK : ESP_FAIL; }
esp_err_t esp_ota_abort(esp_ota_handle_t h) { CHECK(h == 7 && s_open); s_open = 0; s_aborted++; return ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) { CHECK(!s_open); s_boot = p->no; return ESP_OK; }
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { s_valid++; return ESP_OK; }

static void (*s_timer)(void *);
esp_err_t esp_timer_create(const esp_timer_create_args_t *a, esp_timer_handle_t *h) { s_timer = a->callback; *h = &s_timer; return ESP_OK; }
esp_err_t esp_timer_start_once(esp_timer_handle_t h, uint64_t us) { (void)h; CHECK(us >= 5000000); return ESP_OK; }
int64_t esp_timer_get_time(void) { return 0; }
void xTaskNotifyGive(TaskHandle_t t) { (void)t; }
uint32_t ulTaskNotifyTake(int c, TickType_t w) { (void)c; (void)w; return 1; }

static atomic_bool s_online = true;
static atomic_int s_holds, s_awake, s_done, s_moved;
bool net_on(void) { return true; }
net_hold_t *net_acquire(net_cb_t cb, void *arg) { s_holds++; cb(s_online, arg); return (net_hold_t *)&s_holds; }
void net_release(net_hold_t *h) { CHECK(h); s_holds--; }
awake_t *awake_acquire(const char *n) { (void)n; s_awake++; return (awake_t *)&s_awake; }
void awake_release(awake_t *h) { CHECK(h); s_awake--; }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{
    (void)d; (void)n; CHECK(id == TD_EVT_UPDATE);
    up_info_t i; update_info(&i);
    s_moved++;
    if (i.state != UP_CHECKING && i.state != UP_INSTALLING) s_done++;
    return 0;
}

/* ---- what GitHub has ---- */
static uint8_t s_file[SLOT * 2]; static size_t s_len; static int s_cut = -1; static fetch_t s_says = FETCH_OK; static size_t s_piece = 700; static size_t s_read;
fetch_t fetch(air_t *a, const char *url, const air_to_t *to, bool home, bool (*go)(void *), void *arg)
{
    CHECK(!home && to->file && !to->from && !strcmp(url, "https://github.com/davidcode26/TapeDeck/releases/download/latest-build/tapedeck-ws43c-update.bin"));
    s_read = 0;
    if (s_says != FETCH_OK) return s_says;
    a->length = s_len;
    const size_t all = s_cut >= 0 ? (size_t)s_cut : s_len;
    while (s_read < all) {
        const size_t k = all - s_read < s_piece ? all - s_read : s_piece;
        to->body(to->ctx, s_file + s_read, k); s_read += k;
        if (!go(arg)) return FETCH_STOPPED;
    }
    return s_cut >= 0 ? FETCH_NO_ANSWER : FETCH_OK;
}
static void offer(const char *board, const char *version, size_t len)
{
    struct { uint32_t magic; char board[12], version[32]; } d = { .magic = 0x4B434454u };
    strcpy(d.board, board); strcpy(d.version, version);
    for (size_t i = 0; i < len; i++) s_file[i] = (uint8_t)(i * 7);
    s_file[0] = 0xE9; memcpy(s_file + 288, &d, sizeof d);
    s_len = len; s_file[len - 1] = sum(s_file, len - 1);
    s_cut = -1; s_says = FETCH_OK;
}
static up_info_t after(void (*what)(void))
{
    const int n = s_done;
    what();
    for (int i = 0; s_done == n; i++) { CHECK(i < 20000); usleep(200); }
    up_info_t u; update_info(&u);
    usleep(300);
    CHECK(!s_holds && !s_awake && !s_open);
    return u;
}

int main(void)
{
    static const char here[] = "2026-12-22 20:15 aaaaaaa", next[] = "2026-12-23 01:00 bbbbbbb";
    CHECK(!strcmp(update_version(), here));
    up_info_t u; update_info(&u); CHECK(u.state == UP_IDLE && !update_installing());
    update_install(); update_info(&u); CHECK(u.state == UP_IDLE);                    /* nothing was found yet */

    CHECK(up_newer(next, here) && !up_newer(here, next) && !up_newer(here, here));
    CHECK(!up_newer("2026-12-22 20:15 ccccccc", "2026-12-22 20:15 aaaaaaa+") && up_newer(here, "unknown") && !up_newer("unknown", here) && !up_newer("", here));

    /* looking: the same, an older, a newer one; no more is read than it takes */
    offer("ws43c", here, 4000); u = after(update_check); CHECK(u.state == UP_NEWEST);
    offer("ws43c", "2025-01-01 00:00 0000000", 4000); u = after(update_check); CHECK(u.state == UP_NEWEST);
    update_install(); update_info(&u); CHECK(u.state == UP_NEWEST);
    offer("ws43c", next, 4000); u = after(update_check); CHECK(u.state == UP_THERE && !strcmp(u.version, next) && !u.again && s_read <= 700 && !s_boot);

    /* installing: all of it is there, and only then is it the one to start */
    for (size_t piece = 1; piece < 5000; piece = piece * 5 + 3) {
        s_piece = piece; s_boot = 0; memset(s_flash[1], 0, SLOT);
        u = after(update_check); CHECK(u.state == UP_THERE);
        const int m = s_moved;
        u = after(update_install); CHECK(u.state == UP_READY && update_installing() && s_boot == 1 && !memcmp(s_flash[1], s_file, 4000) && s_moved - m < 105);
        update_check(); update_info(&u); CHECK(u.state == UP_READY);                 /* it's about to restart */
        extern void test_forget(void); test_forget();
    }
    s_piece = 700; s_boot = 0;

    /* what mustn't be started */
    static const struct { const char *board, *version; int len, cut, spoil, bad_write; bool offline; fetch_t says; up_trouble_t look, install; } k[] = {
        { "korvo1", next, 4000, -1, -1, -1, false, FETCH_OK, UP_NOT_OURS, UP_NOT_OURS },
        { "ws43c", here, 4000, -1, -1, -1, false, FETCH_OK, UP_FINE, UP_NOT_OURS },                       /* replaced meanwhile */
        { "ws43c", next, 4000, 2000, -1, -1, false, FETCH_OK, UP_FINE, UP_NO_ANSWER },
        { "ws43c", next, 4000, 200, -1, -1, false, FETCH_OK, UP_NO_ANSWER, UP_NO_ANSWER },
        { "ws43c", next, 4000, -1, 3000, -1, false, FETCH_OK, UP_FINE, UP_DAMAGED },
        { "ws43c", next, 4000, -1, 0, -1, false, FETCH_OK, UP_NOT_OURS, UP_NOT_OURS },
        { "ws43c", next, 4000, -1, 288, -1, false, FETCH_OK, UP_NOT_OURS, UP_NOT_OURS },
        { "ws43c", "2026-12-23 01:00\n", 4000, -1, -1, -1, false, FETCH_OK, UP_NOT_OURS, UP_NOT_OURS },
        { "ws43c", next, 300, 300, -1, -1, false, FETCH_OK, UP_NO_ANSWER, UP_NO_ANSWER },
        { "ws43c", next, SLOT + 100, -1, -1, -1, false, FETCH_OK, UP_FINE, UP_NOT_OURS },
        { "ws43c", next, 4000, -1, -1, 2500, false, FETCH_OK, UP_FINE, UP_FLASH },
        { "ws43c", next, 4000, -1, -1, -1, true, FETCH_OK, UP_NO_WIFI, UP_NO_WIFI },
        { "ws43c", next, 4000, -1, -1, -1, false, FETCH_REFUSED, UP_NO_ANSWER, UP_NO_ANSWER },
        { "ws43c", next, 4000, -1, -1, -1, false, FETCH_NO_MEMORY, UP_NO_MEMORY, UP_NO_MEMORY },
    };
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) for (int install = 0; install < 2; install++) {
        if (install) { offer("ws43c", next, 4000); u = after(update_check); CHECK(u.state == UP_THERE); }
        offer(k[i].board, k[i].version, k[i].len > 340 ? (size_t)k[i].len : 340);
        s_cut = k[i].cut; s_says = k[i].says; s_online = !k[i].offline; s_bad_write = k[i].bad_write;
        if (k[i].spoil >= 0) s_file[k[i].spoil] ^= 0x55;
        u = after(install ? update_install : update_check);
        const up_trouble_t want = install ? k[i].install : k[i].look;
        if (u.trouble != want || (u.state == UP_FAILED) != (want != UP_FINE)) { fprintf(stderr, "case %zu, install %d: state %d, trouble %d\n", i, install, u.state, u.trouble); return 1; }
        CHECK(!s_boot && !update_installing());
        s_online = true; s_bad_write = -1;
    }

    /* one that didn't start is said to be so; the next isn't */
    offer("ws43c", next, 4000); memcpy(s_flash[1], s_file, 4000); s_invalid = true;
    u = after(update_check); CHECK(u.state == UP_THERE && u.again);
    offer("ws43c", "2026-12-24 10:00 ddddddd", 4000); u = after(update_check); CHECK(u.state == UP_THERE && !u.again);

    /* after the restart: it stays once it has run for a while */
    CHECK(!update_init() && !s_timer);
    s_pending = true; CHECK(update_init() && s_timer && !s_valid); s_timer(NULL); CHECK(s_valid == 1);
    fprintf(stderr, "test_update OK\n");
    return 0;
}
