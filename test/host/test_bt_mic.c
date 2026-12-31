/* A Bluetooth headset's microphone: the real connection logic and call-audio reader against a pretend
 * headset. The pretend mSBC codec carries every sample's phase, not real compression. */
#include "esp_hf_ag_api.h"
#include "encoder/impl/esp_sbc_enc.h"
#include "freertos/stream_buffer.h"
#include "app/app_events.h"
#include "bt/bt_mic.h"
#include <math.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

struct fake_sb { pthread_mutex_t m; uint8_t *d; size_t cap, n; };
StreamBufferHandle_t xStreamBufferCreateWithCaps(size_t n, size_t t, int c) { (void)t; (void)c; StreamBufferHandle_t s = calloc(1, sizeof *s); s->d = malloc(n); s->cap = n; pthread_mutex_init(&s->m, NULL); return s; }
void vStreamBufferDeleteWithCaps(StreamBufferHandle_t s) { free(s->d); free(s); }
size_t xStreamBufferBytesAvailable(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); size_t n = s->n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferSpacesAvailable(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); size_t n = s->cap - s->n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferSend(StreamBufferHandle_t s, const void *p, size_t n, TickType_t w)
{ (void)w; pthread_mutex_lock(&s->m); if (n > s->cap - s->n) n = s->cap - s->n; memcpy(s->d + s->n, p, n); s->n += n; pthread_mutex_unlock(&s->m); return n; }
size_t xStreamBufferReceive(StreamBufferHandle_t s, void *p, size_t n, TickType_t w)
{
    for (unsigned t = 0;; t++) {
        pthread_mutex_lock(&s->m);
        size_t k = s->n < n ? s->n : n;
        if (k) { memcpy(p, s->d, k); memmove(s->d, s->d + k, s->n -= k); }
        pthread_mutex_unlock(&s->m);
        if (k || t >= w) return k;
        usleep(1000);
    }
}
int xStreamBufferReset(StreamBufferHandle_t s) { pthread_mutex_lock(&s->m); s->n = 0; pthread_mutex_unlock(&s->m); return 1; }

/* codec: a frame is 0xAD and the number of its first sample */
static _Atomic int s_plc, s_dec;
esp_audio_err_t esp_aac_dec_open(void *c, uint32_t n, void **h) { (void)n; CHECK(((esp_sbc_dec_cfg_t *)c)->sbc_mode == ESP_SBC_MODE_MSBC); *h = malloc(1); s_dec++; return 0; }
esp_audio_err_t esp_aac_dec_close(void *h) { free(h); s_dec--; return 0; }
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f)
{
    (void)h; (void)f; CHECK(o->len >= 240 && ((uintptr_t)o->buffer & 1) == 0);
    int16_t *p = (int16_t *)o->buffer; o->decoded_size = 240;
    if (i->frame_recover == ESP_AUDIO_DEC_RECOVERY_PLC) { s_plc++; memset(p, 0, 240); return 0; }
    CHECK(i->buffer[0] == 0xAD && i->len == 57);
    uint32_t n; memcpy(&n, i->buffer + 1, 4);
    for (int k = 0; k < 120; k++) p[k] = (int16_t)lrint(13000 * sin(2 * M_PI * 1000 * (n + k) / 16000));
    return 0;
}
esp_audio_err_t esp_sbc_enc_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = malloc(1); return 0; }
esp_audio_err_t esp_sbc_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o) { (void)h; CHECK(i->len == 240 && o->len == 57); memset(o->buffer, 0x5A, 57); o->encoded_bytes = 57; return 0; }
void esp_sbc_enc_close(void *h) { free(h); }

/* the stack: calls are answered later, from one other thread, in order */
static void (*s_cb)(esp_hf_cb_event_t, esp_hf_cb_param_t *);
static void (*s_data)(esp_hf_sync_conn_hdl_t, esp_hf_audio_buff_t *, bool);
static struct { int ev, state; } s_q[32]; static _Atomic int s_head, s_tail;
static pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
static _Atomic int s_mode = ESP_HF_AUDIO_STATE_CONNECTED_MSBC, s_bufs; static _Atomic bool s_unreachable, s_no_call, s_up, s_link;
static _Atomic bool s_call; static _Atomic int s_lose, s_sent, s_slow;
static uint32_t s_n;
static void later(int ev, int st) { pthread_mutex_lock(&s_m); s_q[s_tail++ % 32].ev = ev; s_q[(s_tail - 1) % 32].state = st; pthread_mutex_unlock(&s_m); }
esp_err_t bt_core_init(void) { return 0; }
static bool s_known = true;
bool bt_source_headset(uint8_t b[6], char *n, size_t c) { (void)n; (void)c; memset(b, 7, 6); return s_known; }
esp_err_t esp_hf_ag_register_callback(void (*cb)(esp_hf_cb_event_t, esp_hf_cb_param_t *)) { s_cb = cb; return 0; }
esp_err_t esp_hf_ag_register_audio_data_callback(void (*cb)(esp_hf_sync_conn_hdl_t, esp_hf_audio_buff_t *, bool)) { s_data = cb; return 0; }
esp_err_t esp_hf_ag_init(void) { CHECK(!s_up); s_up = true; later(ESP_HF_PROF_STATE_EVT, ESP_HF_INIT_SUCCESS); return 0; }
esp_err_t esp_hf_ag_deinit(void) { CHECK(s_up); s_up = s_link = s_call = false; later(ESP_HF_PROF_STATE_EVT, ESP_HF_DEINIT_SUCCESS); return 0; }
esp_err_t esp_hf_ag_slc_connect(esp_bd_addr_t a) { CHECK(s_up && a[0] == 7); s_link = !s_unreachable; later(ESP_HF_CONNECTION_STATE_EVT, s_unreachable ? ESP_HF_CONNECTION_STATE_DISCONNECTED : ESP_HF_CONNECTION_STATE_SLC_CONNECTED); return 0; }
esp_err_t esp_hf_ag_slc_disconnect(esp_bd_addr_t a) { (void)a; CHECK(s_link); return 0; }
esp_err_t esp_hf_ag_audio_connect(esp_bd_addr_t a) { (void)a; CHECK(s_link); later(ESP_HF_AUDIO_STATE_EVT, s_no_call ? ESP_HF_AUDIO_STATE_DISCONNECTED : s_mode); return 0; }
esp_err_t esp_hf_ag_audio_disconnect(esp_bd_addr_t a) { (void)a; CHECK(s_link); s_call = false; return 0; }
esp_hf_audio_buff_t *esp_hf_ag_audio_buff_alloc(uint16_t n) { esp_hf_audio_buff_t *b = malloc(sizeof *b + n); b->buff_size = n; b->data = (uint8_t *)(b + 1); s_bufs++; return b; }
void esp_hf_ag_audio_buff_free(esp_hf_audio_buff_t *b) { free(b); s_bufs--; }
esp_err_t esp_hf_ag_audio_data_send(esp_hf_sync_conn_hdl_t h, esp_hf_audio_buff_t *b)
{ CHECK(h == 9); if (!s_call) return -1; bool w = s_mode == ESP_HF_AUDIO_STATE_CONNECTED_MSBC; CHECK(b->data_len == (w ? 57 : 120) && b->data[0] == (w ? 0x5A : 0)); s_sent++; esp_hf_ag_audio_buff_free(b); return 0; }

static void *stack(void *x)
{
    (void)x;
    for (int tick = 0;; tick++) {
        usleep(400);
        pthread_mutex_lock(&s_m);
        bool any = s_head < s_tail; int ev = 0, st = 0;
        if (any && (!s_slow || tick % 50 == 0)) { ev = s_q[s_head % 32].ev; st = s_q[s_head++ % 32].state; } else any = false;
        pthread_mutex_unlock(&s_m);
        if (any) {
            esp_hf_cb_param_t p; memset(&p, 0, sizeof p); p.prof_stat.state = st;
            if (ev == ESP_HF_CONNECTION_STATE_EVT) { memset(p.conn_stat.remote_bda, 7, 6); p.conn_stat.state = st; }
            if (ev == ESP_HF_AUDIO_STATE_EVT) { memset(p.audio_stat.remote_addr, 7, 6); p.audio_stat.state = st; }
            if (ev == ESP_HF_AUDIO_STATE_EVT && st >= ESP_HF_AUDIO_STATE_CONNECTED) s_call = s_link;
            s_cb(ev, &p);
        }
        if (s_call) {
            bool w = s_mode == ESP_HF_AUDIO_STATE_CONNECTED_MSBC, bad = s_lose && tick % s_lose == 0;
            esp_hf_audio_buff_t *b = esp_hf_ag_audio_buff_alloc(w ? 58 : 120); b->data_len = b->buff_size;
            if (w) { memset(b->data, 0, 58); if (bad) memset(b->data, 0xEE, 58); else { b->data[0] = 0xAD; memcpy(b->data + 1, &s_n, 4); } s_n += 120; }
            else { int16_t *o = (int16_t *)b->data; for (int k = 0; k < 60; k++, s_n++) o[k] = (int16_t)lrint(13000 * sin(2 * M_PI * 1000 * s_n / 8000)); }
            s_data(9, b, bad && tick % 2);      /* a bad frame isn't always marked as one */
        }
    }
    return NULL;
}

static _Atomic int s_ev[3];
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { CHECK(id == TD_EVT_BT_MIC && n == sizeof(td_bt_mic_t)); s_ev[*(const td_bt_mic_t *)d]++; return 0; }
static void until(_Atomic int *v, int n) { for (int i = 0; *v < n; i++) { CHECK(i < 3000); usleep(1000); } }
static void settle(void) { for (int i = 0; s_head < s_tail; i++) { CHECK(i < 3000); usleep(1000); } usleep(3000); }

static void listen(int blocks, bool strict)
{
    int16_t b[1920]; bool clip = false; double c = 0, s = 0, e = 0; long k = 0;
    for (int i = 0; i < 5 + blocks; i++) {
        CHECK(bt_mic_read(b, 960, &clip) == ESP_OK);
        if (i >= 5) for (int j = 0; j < 960; j++, k++) { double x = b[2 * j]; CHECK(b[2 * j] == b[2 * j + 1]); c += x * cos(2 * M_PI * k / 48); s += x * sin(2 * M_PI * k / 48); e += x * x; }
    }
    double a = 2 * hypot(c, s) / k, noise = e / k - a * a / 2;
    CHECK(!clip);
    if (strict) CHECK(fabs(a / 13000 - 1) < .02 && 10 * log10(a * a / 2 / (noise > 1e-3 ? noise : 1e-3)) > 50);
}

int main(void)
{
    pthread_t t; pthread_create(&t, NULL, stack, NULL);
    int16_t b[1920]; bool clip;
    s_known = false; CHECK(!bt_mic_known() && bt_mic_start() != ESP_OK); s_known = true;
    bt_mic_set_level(false, 2);

    CHECK(bt_mic_read(b, 960, &clip) == ESP_ERR_NOT_FINISHED);
    CHECK(bt_mic_start() == ESP_OK); until(&s_ev[TD_BT_MIC_READY], 1);
    CHECK(bt_mic_ready()); listen(50, true); CHECK(s_sent > 50 && s_dec == 1);
    { esp_hf_cb_param_t o = { .conn_stat = { { 8 }, ESP_HF_CONNECTION_STATE_DISCONNECTED } }; s_cb(ESP_HF_CONNECTION_STATE_EVT, &o); CHECK(bt_mic_ready() && !s_ev[TD_BT_MIC_LOST]); }      /* another device isn't it */
    s_plc = 0; s_lose = 20; for (int i = 0; i < 8 && s_plc <= 3; i++) listen(50, false); s_lose = 0; CHECK(s_plc > 3);       /* gaps are filled, in time */
    bt_mic_stop(); settle(); CHECK(!s_up && !bt_mic_ready() && !s_bufs);

    s_mode = ESP_HF_AUDIO_STATE_CONNECTED;                                         /* an old headset: 8 kHz */
    CHECK(bt_mic_start() == ESP_OK); until(&s_ev[TD_BT_MIC_READY], 2); listen(50, true);
    /* switched off while recording: said once, and reading reports it isn't there */
    s_call = false; later(ESP_HF_AUDIO_STATE_EVT, ESP_HF_AUDIO_STATE_DISCONNECTED); later(ESP_HF_CONNECTION_STATE_EVT, ESP_HF_CONNECTION_STATE_DISCONNECTED); s_link = false;
    until(&s_ev[TD_BT_MIC_LOST], 1); settle();
    CHECK(s_ev[TD_BT_MIC_LOST] == 1 && !s_ev[TD_BT_MIC_FAILED] && bt_mic_read(b, 960, &clip) == ESP_ERR_NOT_FINISHED);
    bt_mic_stop(); settle(); CHECK(!s_up);

    s_unreachable = true; CHECK(bt_mic_start() == ESP_OK); until(&s_ev[TD_BT_MIC_FAILED], 1); bt_mic_stop(); settle(); s_unreachable = false;
    s_no_call = true; CHECK(bt_mic_start() == ESP_OK); until(&s_ev[TD_BT_MIC_FAILED], 2); bt_mic_stop(); settle(); s_no_call = false;

    /* REC and STOP faster than the stack can follow, ending either way */
    s_slow = 1;
    for (int i = 0; i < 25; i++) { CHECK(bt_mic_start() == ESP_OK); usleep((unsigned)(i * 3500)); bt_mic_stop(); usleep((unsigned)(i % 4 * 9000)); }
    s_slow = 0; settle(); CHECK(!s_up && !bt_mic_ready());
    int r = s_ev[TD_BT_MIC_READY];
    CHECK(bt_mic_start() == ESP_OK); bt_mic_stop(); CHECK(bt_mic_start() == ESP_OK);
    until(&s_ev[TD_BT_MIC_READY], r + 1); listen(10, true);
    bt_mic_stop(); settle(); CHECK(!s_up && !s_bufs);
    fprintf(stderr, "test_bt_mic OK\n");
    return 0;
}
