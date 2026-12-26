/* Through mac/codecs.c: tones from 25 Hz up to Opus and back. Each has to be as loud as it was, and what comes out has to be what went in, at its place. */
#include "chip.h"
#include "decoder/impl/esp_opus_dec.h"
#include "encoder/impl/esp_opus_enc.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
void chip_log(char level, const char *tag, const char *fmt, ...) { va_list a; va_start(a, fmt); fprintf(stderr, "%c %s: ", level, tag); vfprintf(stderr, fmt, a); fputc('\n', stderr); va_end(a); }

#define SEC 6
static const double hz[] = { 25, 32, 48, 70, 200, 1000 };
enum { TONES = sizeof hz / sizeof *hz };
static int16_t in[SEC * 48000 * 2], out[SEC * 48000 * 2];

static double loud(const int16_t *p, int ch, int n, double w)
{
    double a = 0, b = 0;
    for (int i = 0; i < n; i++) { a += p[i * ch] * cos(w * i); b += p[i * ch] * sin(w * i); }
    return hypot(a, b);
}

static void go(int rate, int ch, int kbps, bool speech)
{
    const int n = SEC * rate, one = rate / 50;
    for (int i = 0; i < n; i++) for (int c = 0; c < ch; c++) {
        double s = 0;
        for (int k = 0; k < TONES; k++) s += 3000 * sin(2 * M_PI * hz[k] * i / rate + k + c);
        in[i * ch + c] = (int16_t)lrint(s);
    }
    esp_opus_enc_config_t ec = ESP_OPUS_ENC_CONFIG_DEFAULT();
    ec.sample_rate = rate;
    ec.channel = ch;
    ec.bitrate = kbps * 1000;
    ec.application_mode = speech ? ESP_OPUS_ENC_APPLICATION_VOIP : ESP_OPUS_ENC_APPLICATION_AUDIO;
    ec.enable_vbr = true;
    esp_opus_dec_cfg_t dc = ESP_OPUS_DEC_CONFIG_DEFAULT();
    dc.sample_rate = rate;
    dc.channel = ch;
    void *e, *d;
    CHECK(!esp_opus_enc_open(&ec, sizeof ec, &e) && !esp_opus_dec_open(&dc, sizeof dc, &d));
    int in_sz, out_sz;
    CHECK(!esp_opus_enc_get_frame_size(e, &in_sz, &out_sz) && in_sz == one * 2 * ch);
    esp_audio_enc_info_t info = { 0 };
    CHECK(!esp_opus_enc_get_info(e, &info) && info.spec_info_len >= 12 && !memcmp(info.codec_spec_info, "OpusHead", 8));
    const int skip = (info.codec_spec_info[10] | info.codec_spec_info[11] << 8) * rate / 48000;
    static uint8_t pk[8000];
    CHECK(out_sz <= (int)sizeof pk);
    int at = 0;
    size_t bytes = 0;
    for (int i = 0; i + one <= n; i += one) {
        esp_audio_enc_in_frame_t f = { .buffer = (uint8_t *)(in + i * ch), .len = (uint32_t)in_sz };
        esp_audio_enc_out_frame_t p = { .buffer = pk, .len = (uint32_t)out_sz };
        CHECK(!esp_opus_enc_process(e, &f, &p) && p.encoded_bytes);
        bytes += p.encoded_bytes;
        esp_audio_dec_in_raw_t r = { .buffer = pk, .len = p.encoded_bytes };
        esp_audio_dec_out_frame_t o = { .buffer = (uint8_t *)(out + at * ch), .len = in_sz };
        esp_audio_dec_info_t di = { 0 };
        CHECK(!esp_opus_dec_decode(d, &r, &o, &di));
        at += (int)o.decoded_size / (2 * ch);
    }
    esp_opus_enc_close(e);
    esp_opus_dec_close(d);
    CHECK(at == n);                                                /* none is held back or dropped */
    printf("%5d Hz, %d ch, %s, %3.0f kbps:", rate, ch, speech ? "speech" : "music ", bytes * 8.0 / SEC / 1000);
    const int from = rate, len = 4 * rate;                         /* whole turns of every tone */
    double lost[TONES], es = 0, en = 0;
    for (int k = 0; k < TONES; k++) {
        const double w = 2 * M_PI * hz[k] / rate;
        lost[k] = 20 * log10(loud(out + (from + skip) * ch, ch, len, w) / loud(in + from * ch, ch, len, w));
        printf(" %.0f Hz %+.1f dB", hz[k], lost[k]);
    }
    for (int i = from * ch; i < (from + len) * ch; i++) { const double x = in[i], y = out[i + skip * ch] - x; es += x * x; en += y * y; }
    printf(", off by %.0f dB\n", 10 * log10(en / es));
    if (speech) return;                                            /* that is meant to take the deep ones away */
    for (int k = 0; k < TONES; k++) CHECK(fabs(lost[k]) < 1);
    CHECK(en < es / 100);
}

int main(void)
{
    go(48000, 2, 160, false);
    go(48000, 2, 96, false);
    go(48000, 1, 80, false);
    go(16000, 1, 32, false);
    go(16000, 1, 32, true);
    puts("opus: ok");
}
