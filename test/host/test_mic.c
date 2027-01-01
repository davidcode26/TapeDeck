/* Microphones to .opus files: the real recorder.c and mic.c on fake hardware (fake/fake.h). The
 * fake microphone counts blocks, so a lost, repeated or reordered block shows up in the file. */
#ifndef __APPLE__
#define _GNU_SOURCE                     /* strptime */
#endif
#include "audiofiles/flac_file.h"
#include "fake.h"
#include "audio/mic.h"
#include "audio/usb_mic.h"
#include "audio/monitor.h"
#include "audio/vu.h"
#include "bt/bt_mic.h"
#include "rec/recorder.h"
#include "audiofiles/media_read.h"
#include <dirent.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

#include "fake_ring.h"

/* codecs */
/* a phone's AAC, decoded: as many channels as the frame's first byte says, whatever was agreed */
static _Atomic bool s_phone;
esp_audio_err_t esp_aac_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; CHECK(s_phone); *h = malloc(1); return 0; }
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f)
{ (void)h; const int ch = i->buffer[0]; CHECK(i->len && o->len >= 1024u * 2 * (unsigned)ch); memset(o->buffer, 1, 1024u * 2 * (unsigned)ch); o->decoded_size = 1024u * 2 * (unsigned)ch; f->sample_rate = 48000; f->channel = (uint8_t)ch; f->bits_per_sample = 16; i->consumed = i->len; return 0; }
esp_audio_err_t esp_aac_dec_close(void *h) { free(h); return 0; }
static _Atomic int s_enc_open; static _Atomic bool s_voice_enc;
esp_audio_err_t esp_opus_enc_open(void *c, uint32_t n, void **h)
{ esp_opus_enc_config_t *e = c; (void)n; bool v = e->channel == 1; if (s_phone) v = false; CHECK(v ? e->sample_rate == 16000 && e->bitrate == 32000 : s_phone ? e->channel == 1 || e->channel == 2 : e->sample_rate == 48000 && e->channel == 2 && e->bitrate == 160000); s_voice_enc = v; s_enc_open++; *h = malloc(1); return 0; }
esp_audio_err_t esp_opus_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o)
{ (void)h; CHECK(s_phone || i->len == (s_voice_enc ? 640 : 960 * 4)); o->buffer[0] = 0xfc; memcpy(o->buffer + 1, i->buffer, 4); o->encoded_bytes = 5; return 0; }
esp_audio_err_t esp_opus_enc_get_info(void *h, esp_audio_enc_info_t *i) { (void)h; (void)i; return -1; }
esp_audio_err_t esp_opus_enc_get_frame_size(void *h, int *in, int *out) { (void)h; *in = 3840; *out = 1500; return 0; }
void esp_opus_enc_close(void *h) { s_enc_open--; free(h); }

/* the codec chip: 100x faster than life; block n carries n on the left, -n on the right */
static int s_reg[256], s_opened; static float s_gain; static _Atomic int s_block; static _Atomic bool s_go = true, s_loud, s_dead;
int esp_codec_dev_open(esp_codec_dev_handle_t d, esp_codec_dev_sample_info_t *fs) { (void)d; CHECK(fs->sample_rate == 48000 && fs->channel == 2 && fs->bits_per_sample == 16); s_opened++; return 0; }
int esp_codec_dev_close(esp_codec_dev_handle_t d) { (void)d; s_opened--; return 0; }
int esp_codec_dev_read(esp_codec_dev_handle_t d, void *p, int n)
{
    (void)d; CHECK(n == 3840);
    if (s_dead) return -1;
    while (!s_go) usleep(100);
    usleep(200);
    int16_t *s = p; int b = ++s_block;
    for (int i = 0; i < 960; i++) { s[2 * i] = (int16_t)b; s[2 * i + 1] = (int16_t)-b; }
    if (s_loud) s[100] = 32767;
    return 0;
}
int esp_codec_dev_write_reg(esp_codec_dev_handle_t d, int r, int v) { (void)d; CHECK(v >= 0 && v < 256); s_reg[r] = v; return 0; }
int esp_codec_dev_set_in_gain(esp_codec_dev_handle_t d, float db) { (void)d; s_gain = db; return 0; }
esp_codec_dev_handle_t board_codec(void) { static int x; return &x; }
static int s_amp_off; void board_amp_off(void) { s_amp_off++; }
static _Atomic unsigned s_vu; void vu_feed(const int16_t *p, size_t n, uint8_t ch, uint32_t r, uint32_t in) { (void)p; (void)n; (void)ch; (void)r; (void)in; s_vu++; }
static _Atomic unsigned s_vu_aac; void vu_feed_aac(const uint8_t *a, size_t l, uint32_t r, uint8_t c, uint32_t i, void (*to)(const int16_t *, size_t, uint8_t, uint32_t)) { (void)a; (void)l; (void)r; (void)c; (void)i; CHECK(!to); s_vu_aac++; }
void monitor_feed(const int16_t *p, size_t n, uint8_t c, uint32_t r) { (void)p; (void)n; (void)c; (void)r; }
static _Atomic monitor_t s_mon;
monitor_t monitor_on(void) { return s_mon; }
static _Atomic unsigned s_mon_aac, s_mon_sbc; bool monitor_feed_phone(bool sbc, const uint8_t *a, size_t n, uint8_t c, uint32_t r) { if (!s_mon) return false; CHECK(a && n && c == 2 && r); if (sbc) s_mon_sbc++; else s_mon_aac++; return true; }
void monitor_feed_raw(const void *p, size_t n, const wav_fmt_t *f) { (void)p; (void)n; (void)f; }
void vu_reset(void) {}

/* the other microphones have tests of their own (test_usb_mic, test_bt_mic); here a USB one stands in */
static int s_usb_on, s_usb_level; static _Atomic bool s_usb_gone;
esp_err_t usb_mic_start(void) { s_usb_on++; return 0; }
void usb_mic_stop(void) { s_usb_on--; }
void usb_mic_set_level(bool a, int l) { s_usb_level = a ? -1 : l; }
esp_err_t usb_mic_read(int16_t *o, size_t n, bool *clip) { CHECK(n == 960); if (s_usb_gone) { usleep(1000); return -1; } int e = esp_codec_dev_read(NULL, o, 3840); if (s_loud) *clip = true; return e; }
/* or, raw: 6 channels of 24 bit at 96 kHz; every sample carries its block and channel */
static _Atomic unsigned s_rblock; static wav_fmt_t s_rfmt = { 96000, 6, 24, false };
esp_err_t usb_mic_start_raw(uint32_t max, wav_fmt_t *f) { CHECK(max == 96000); s_usb_on++; *f = s_rfmt; return 0; }
esp_err_t usb_mic_read_raw(void *o)
{
    while (!s_go) usleep(100);
    usleep(200); s_block++;
    uint8_t *p = o; unsigned b = ++s_rblock;
    for (int i = 0; i < 960; i++) for (int c = 0; c < 6; c++) { *p++ = (uint8_t)b; *p++ = (uint8_t)(b >> 8); *p++ = (uint8_t)c; }
    if (s_loud) p[-1] = 0x7f, p[-2] = 0xff;
    return 0;
}
esp_err_t bt_mic_start(void) { return -1; }
void bt_mic_stop(void) {}
void bt_mic_set_level(bool a, int l) { (void)a; (void)l; }
esp_err_t bt_mic_read(int16_t *o, size_t n, bool *clip) { (void)o; (void)n; (void)clip; return -1; }

/* the app */
static deck_settings_t s_set = { .opus_bitrate_kbps = 160, .auto_split_tracks = true };
deck_settings_t *app_settings(void) { return &s_set; }
static td_saved_track_t s_saved[32], s_disc; static _Atomic int s_nsaved, s_ndisc, s_nerr, s_lasterr = -1;
static _Atomic bool s_slow, s_away;          /* a card that takes its time as a song is finished */
esp_err_t td_post(td_event_id_t id, const void *d, size_t n)
{
    (void)n;
    if (id == TD_EVT_REC_TRACK_SAVED && s_slow) { s_away = true; usleep(400000); s_away = false; }
    if (id == TD_EVT_REC_TRACK_SAVED) { CHECK(s_nsaved < 32); s_saved[s_nsaved] = *(const td_saved_track_t *)d; s_nsaved++; }
    if (id == TD_EVT_REC_DISCARDED) { s_disc = *(const td_saved_track_t *)d; s_ndisc++; }
    if (id == TD_EVT_REC_ERROR) { s_nerr++; s_lasterr = *(const td_rec_error_t *)d; }
    return 0;
}

static _Atomic uint64_t s_free = 50000000000ull; static _Atomic uint64_t s_eat;           /* the card, and what each look at it costs */
bool board_sd_space(uint64_t *a, uint64_t *f) { *a = 64000000000ull; *f = s_free; s_free -= s_free < s_eat ? s_free : s_eat; return true; }

/* An error is reported, however slow this computer is, and no second one after it */
static bool one_error(void) { for (int i = 0; i < 1500 && !s_nerr; i++) usleep(10000); usleep(400000); return s_nerr == 1; }
static void blocks(int n) { int to = s_block + n; s_go = true; while (s_block < to) usleep(50); s_go = false; usleep(3000); }

static wav_info_t slurp(const char *path, uint8_t **d, size_t *n)
{
    bf_t *f = bf_open(path, BF_READ); wav_info_t w;
    CHECK(f && wav_parse(f, &w) == 0);
    *n = (size_t)w.frames * wav_frame_bytes(&w.fmt); *d = malloc(*n);
    CHECK(bf_seek(f, w.data_off) == 0 && bf_read(f, *d, *n) == *n); bf_close(f);
    return w;
}

/* audio/ear listens in: no meters, no recorder, no monitor, and it gives way */
static _Atomic int s_taps;
static void tap(const int16_t *pcm, size_t frames) { (void)pcm; CHECK(frames == 960 || frames == 480); s_taps++; }
static void ear(void)
{
    const int off = s_amp_off;
    CHECK(mic_ear(tap) == 0 && mic_ear_on() && s_opened == 1 && s_amp_off == off + 1 && mic_ear(tap) != 0);
    s_loud = true; blocks(20); s_loud = false;
    CHECK(s_taps >= 19 && !s_vu && !mic_clipped());
    s_go = true; mic_stop(); CHECK(mic_ear_on());                             /* whoever stops recording doesn't mean the ear */
    mic_ear(NULL); mic_ear(NULL); CHECK(!mic_ear_on() && !s_opened);
    CHECK(mic_ear(tap) == 0 && mic_start(MIC_BOARD, 0) == 0 && !mic_ear_on() && s_opened == 1);
    const int n = s_taps; s_go = false; usleep(3000); blocks(20); CHECK(s_taps == n && mic_ear(tap) != 0 && !mic_ear_on());
    mic_ear(NULL); CHECK(s_opened == 1);
    s_go = true; mic_stop(); CHECK(!s_opened);
    s_go = false; s_amp_off = 0; s_vu = 0;
}

uint32_t mac_in_late_ms(void) { return 0; }
int main(void)
{
    s_go = false;
    CHECK(recorder_init() == 0);

#ifdef BIGFILE_MAX
    /* a card whose format allows only small files: the recording goes on in the next one by itself */
    mic_set_level(true, 0);
    CHECK(mic_start(MIC_BOARD, 0) == 0 && recorder_start(REC_IN_MIC, NULL, false) == 0);
    for (int i = 0; i < 4; i++) { blocks(100); usleep(1000000); }     /* files are named to the second */
    recorder_stop();
    s_go = true;                                       /* mic_stop waits for the block being read */
    mic_stop();
    CHECK(s_nerr == 0 && s_ndisc == 0 && s_nsaved >= 3);
    for (int i = 0; i < s_nsaved; i++) printf("%s\n", s_saved[i].path);
    fprintf(stderr, "test_mic (small files) OK: %d files\n", s_nsaved);
    return 0;
#endif

    ear();
    /* ready to record: meters move, nothing is written, the level can be set either way */
    mic_set_level(true, 0);
    CHECK(mic_start(MIC_BOARD, 0) == 0 && s_opened == 1 && s_amp_off == 1);
    CHECK(s_reg[0x2b] == 0xF7 && (s_reg[0x2c] & 31) == 15 && (s_reg[0x2d] & 31) == 24 && s_gain == 18.5f);
    mic_set_level(false, 99); CHECK(s_reg[0x2b] == 0 && s_gain == 36.5f);
    mic_set_level(false, -1); CHECK(s_gain == 3.5f);
    s_loud = true; blocks(5); s_loud = false;
    CHECK(s_vu >= 5 && mic_clipped() && !mic_clipped() && s_nsaved == 0);

    /* record 3 s, pause (dropped), 1 s more, cut, 2 s, stop. A phone's last song must not leak in. */
    td_track_meta_t phone = { .title = "Phone Song", .artist = "Phone Artist" };
    recorder_push_meta(&phone);
    recorder_note_position(60000);
    recorder_set_source("Zoom H4n");
    recorder_new_tape();
    CHECK(recorder_start(REC_IN_MIC, NULL, false) == 0);
    blocks(150);
    recorder_pause(true); blocks(40); recorder_pause(false);
    blocks(50);
    usleep(1100000);                                   /* clips are named to the second */
    recorder_split_now();
    blocks(100);
    for (int i = 0; i < 3000 && recorder_elapsed_ms() < 5900; i++) usleep(1000);       /* the recorder may be behind the microphone on a busy computer */
    uint32_t total = recorder_elapsed_ms();
    recorder_stop();
    if (total < 5900 || total > 6100) fprintf(stderr, "recorded %u ms\n", (unsigned)total);
    CHECK(s_nsaved == 2 && s_ndisc == 0 && s_nerr == 0 && s_enc_open == 0);
    CHECK(total >= 5900 && total <= 6100);
    CHECK(s_saved[0].duration_ms >= 3960 && s_saved[0].duration_ms <= 4040 && s_saved[1].duration_ms >= 1960 && s_saved[1].duration_ms <= 2040);
    CHECK(!s_saved[0].partial && !strcmp(s_saved[0].artist, "Microphones") && strcmp(s_saved[0].title, s_saved[1].title));
    CHECK(strlen(s_saved[0].title) == 19 && strstr(s_saved[0].path, "/Library/Recorded/Microphones/Tape 01/") && strstr(s_saved[0].path, ".opus"));

    /* a slip of the finger is dropped, 1.5 s is not (the 20 s rule is for songs) */
    CHECK(recorder_start(REC_IN_MIC, NULL, false) == 0); blocks(20); recorder_stop();
    CHECK(s_ndisc == 1 && s_nsaved == 2);
    CHECK(recorder_start(REC_IN_MIC, NULL, false) == 0); blocks(75); recorder_stop();
    CHECK(s_nsaved == 3);

    /* noise reduction: 16 kHz mono, and the clock still right */
    mic_set_voice(true);
    blocks(5);
    CHECK(recorder_start(REC_IN_VOICE, NULL, false) == 0); blocks(100); recorder_stop();
    CHECK(s_nsaved == 4 && s_voice_enc && s_saved[3].duration_ms >= 1960 && s_saved[3].duration_ms <= 2040);
    mic_set_voice(false);
    blocks(5);

    /* microphones that stop answering are reported once */
    s_dead = true; s_go = true;
    CHECK(one_error() && s_lasterr == TD_REC_ERR_MIC);
    mic_stop();
    CHECK(s_opened == 0);

    /* a USB microphone: same path, the codec chip stays closed; a headset that can't start leaves nothing held */
    s_dead = false; s_go = false; s_nerr = 0;
    mic_set_level(false, 7);
    int regs = s_reg[0x2b];
    CHECK(mic_start(MIC_USB, 0) == 0 && s_usb_on == 1 && s_opened == 0 && s_usb_level == 7 && s_reg[0x2b] == regs);
    CHECK(recorder_start(REC_IN_MIC, NULL, false) == 0); blocks(100); recorder_stop();
    CHECK(s_nsaved == 5 && s_saved[4].duration_ms >= 1960 && s_saved[4].duration_ms <= 2040);
    s_loud = true; blocks(3); s_loud = false; CHECK(mic_clipped());
    s_usb_gone = true; s_go = true; CHECK(one_error());
    mic_stop(); CHECK(s_usb_on == 0);
    CHECK(mic_start(MIC_HEADSET, 0) != 0);
    int opus = s_nsaved;

    /* to WAV: the same 48 kHz stereo or 16 kHz mono; clips split without a gap; nothing encoded */
    s_dead = false; s_nerr = 0; s_go = false;
    const wav_fmt_t w48 = { 48000, 2, 16, false }, w16 = { 16000, 1, 16, false };
    CHECK(mic_start(MIC_BOARD, 0) == 0);
    blocks(5);
    CHECK(recorder_start(REC_IN_MIC, &w48, false) == 0); blocks(75); usleep(1100000); recorder_split_now(); blocks(75); recorder_stop();
    CHECK(s_nsaved == opus + 2 && s_enc_open == 0 && strstr(s_saved[opus].path, ".wav") && s_saved[opus].duration_ms % 20 == 0);
    uint8_t *a, *b; size_t an, bn;
    wav_info_t wi = slurp(s_saved[opus].path, &a, &an), wj = slurp(s_saved[opus + 1].path, &b, &bn);
    CHECK(wi.fmt.rate == 48000 && wi.fmt.channels == 2 && !strcmp(wi.artist, "Microphones") && wi.frames * 1000 / 48000 == s_saved[opus].duration_ms && wj.frames);
    CHECK(((int16_t *)(void *)b)[0] == ((int16_t *)(void *)a)[an / 2 - 2] + 1);
    for (size_t i = 0; i + 3840 < an; i += 3840) CHECK(((int16_t *)(void *)(a + i + 3840))[0] == ((int16_t *)(void *)(a + i))[0] + 1);
    free(a); free(b);
    mic_set_voice(true); blocks(5);
    CHECK(recorder_start(REC_IN_VOICE, &w16, false) == 0); blocks(75); recorder_stop();
    CHECK(s_nsaved == opus + 3 && s_saved[opus + 2].duration_ms >= 1400 && s_saved[opus + 2].duration_ms <= 1600);
    mic_set_voice(false);
    s_go = true; mic_stop(); s_go = false;

    /* a microphone with many channels: every bit of every one, in order, with a pause */
    CHECK(mic_start(MIC_USB, 96000) == 0);
    wav_fmt_t rf = mic_raw_format();
    CHECK(rf.channels == 6 && rf.rate == 96000);
    unsigned vu = s_vu; s_loud = true; blocks(5); s_loud = false; CHECK(s_vu >= vu + 5 && mic_clipped());
    for (int flac = 0; flac < 2; flac++) {
        CHECK(recorder_start(REC_IN_MIC, &rf, flac) == 0);
        blocks(150); recorder_pause(true); blocks(10); recorder_pause(false); blocks(150);
        recorder_stop();
        const char *p = s_saved[opus + 3 + flac].path;
        CHECK(s_nsaved == opus + 4 + flac && s_nerr == 0 && s_saved[opus + 3 + flac].duration_ms >= 2980 && s_saved[opus + 3 + flac].duration_ms <= 3020 && strstr(p, flac ? ".flac" : ".wav"));
        if (flac) {
            bf_t *f = bf_open(p, BF_READ); flac_info_t fi; CHECK(flac_parse(f, &fi) == 0 && fi.tags_len);
            flac_reader_t *r = flac_reader(f, &fi); wi.fmt = fi.fmt; an = (size_t)fi.frames * wav_frame_bytes(&fi.fmt); a = malloc(an);
            CHECK(flac_read(r, a, (size_t)fi.frames) == fi.frames); flac_reader_free(r); bf_close(f);
        } else wi = slurp(p, &a, &an);
        CHECK(wi.fmt.channels == 6 && wi.fmt.bits == 24 && wi.fmt.rate == 96000);
        unsigned was = 0, jumps = 0;
        for (size_t i = 0; i < an; i += 3) {
            unsigned bl = a[i] | a[i + 1] << 8;
            CHECK(a[i + 2] == i / 3 % 6);
            if (i % (960 * 18) == 0) { if (i && bl != was + 1) jumps++; } else CHECK(bl == was);
            was = bl;
        }
        CHECK(jumps == 1);
        free(a);
    }
    s_go = true; mic_stop();

    /* ready, and the last second is kept: it is at the start of the tape, and the clip is named after when that was. The
     * microphone goes on while PLAY is pressed, and not one block is lost or doubled where the two meet. */
    s_go = false;
    CHECK(mic_start(MIC_BOARD, 0) == 0);
    for (int i = 0; i < 12; i++) {
        const int k = s_nsaved, ms = i ? 1000 : 5000;
        recorder_ready(REC_IN_MIC, &w48, (unsigned)ms); blocks(i == 1 ? 20 : ms / 20 + 30);
        const int have = i == 1 ? 20 : ms / 20;
        CHECK(recorder_ready_ms() >= (unsigned)have * 20 && recorder_ready_ms() <= (unsigned)have * 20 + (i == 1 ? 40 : 0));
        recorder_push_meta(&phone); recorder_split_now();                    /* not for this tape */
        if (i > 1) { s_go = true; usleep((useconds_t)(rand() % 3000)); }
        const int at = s_block; const time_t now = time(NULL);
        CHECK(recorder_start(REC_IN_MIC, &w48, i & 1) == 0 && recorder_ready_ms() == 0);
        blocks(75); recorder_stop();
        CHECK(s_nsaved == k + 1 && s_nerr == 0 && !strcmp(s_saved[k].artist, "Microphones"));
        if (i & 1) {
            bf_t *f = bf_open(s_saved[k].path, BF_READ); flac_info_t fi; CHECK(flac_parse(f, &fi) == 0); flac_reader_t *r = flac_reader(f, &fi);
            an = (size_t)fi.frames * 4; a = malloc(an); CHECK(flac_read(r, a, (size_t)fi.frames) == fi.frames); flac_reader_free(r); bf_close(f);
        } else slurp(s_saved[k].path, &a, &an);
        const int first = ((int16_t *)(void *)a)[0];
        CHECK(first >= at - have && first <= at - have + 4 && an / 3840 >= (size_t)have + 72);
        for (size_t b2 = 0; b2 < an / 3840; b2++) CHECK(((int16_t *)(void *)(a + b2 * 3840))[0] == (int16_t)(first + (int)b2));
        free(a);
        struct tm tm = { .tm_isdst = -1 };
        if (!i) { CHECK(strptime(s_saved[k].title, "%Y-%m-%d %H.%M.%S", &tm)); const double ago = difftime(now, mktime(&tm)); CHECK(ago >= 4 && ago <= 6); }
    }
    /* what was heard before the microphone went away is not joined to what comes after; nor is another format's */
    int k = s_nsaved;
    recorder_ready(REC_IN_MIC, &w48, 1000); blocks(60); usleep(700000); blocks(10);
    CHECK(recorder_ready_ms() >= 200 && recorder_ready_ms() <= 240);
    usleep(700000); CHECK(recorder_start(REC_IN_MIC, &w48, false) == 0); blocks(75); recorder_stop();
    CHECK(s_nsaved == k + 1 && s_saved[k].duration_ms <= 1560);
    recorder_ready(REC_IN_MIC, &w48, 1000); blocks(60);
    CHECK(recorder_start(REC_IN_MIC, NULL, false) == 0); blocks(75); recorder_stop();
    CHECK(s_nsaved == k + 2 && s_saved[k + 1].duration_ms <= 1560 && s_nerr == 0);
    recorder_ready(REC_IN_MIC, NULL, 1000); blocks(60); recorder_unready(); CHECK(recorder_ready_ms() == 0);
    recorder_ready(REC_IN_MIC, NULL, 0); blocks(10); CHECK(recorder_ready_ms() == 0);
    /* speech, to Opus */
    mic_set_voice(true); blocks(5); recorder_ready(REC_IN_VOICE, NULL, 1000); blocks(60);
    CHECK(recorder_start(REC_IN_VOICE, NULL, false) == 0); blocks(75); recorder_stop();
    CHECK(s_nsaved == k + 3 && s_saved[k + 2].duration_ms >= 2440 && s_saved[k + 2].duration_ms <= 2560 && s_nerr == 0);
    mic_set_voice(false); s_go = true; mic_stop(); s_go = false;
    /* many channels: as much as fits, and still room for more */
    CHECK(mic_start(MIC_USB, 96000) == 0); recorder_ready(REC_IN_MIC, &rf, 5000); blocks(300);
    CHECK(recorder_ready_ms() >= 1180 && recorder_ready_ms() <= 1220);
    CHECK(recorder_start(REC_IN_MIC, &rf, false) == 0); blocks(100); recorder_stop();
    CHECK(s_nsaved == k + 4 && s_nerr == 0); slurp(s_saved[k + 3].path, &a, &an);
    for (size_t i = 0, was = 0; i < an; i += 960 * 18) { const size_t bl = a[i] | (size_t)a[i + 1] << 8; CHECK(!i || bl == was + 1); was = bl; }
    CHECK(an / (960 * 18) >= 210); free(a);
    s_go = true; mic_stop();

    for (int i = 0; i < opus; i++) printf("%s\n", s_saved[i].path);

#ifndef BIGFILE_MAX                                                    /* once is enough */
    /* ---- a radio station: its frames as they come, a file for each song, named by the station ---- */
    static uint8_t fr[2000]; media_info_t mi;
    s_nsaved = 0; s_ndisc = 0;
    #define MP3(n) for (int i = 0; i < (n); i++) { memcpy(fr, "\xFF\xFB\x90\x64", 4); for (int q = 4; q < 417; q++) fr[q] = (uint8_t)(rand() % 200); CHECK(recorder_radio_frame(fr, 417) == 0); }
    const td_codec_info_t mp3 = { .codec = TD_CODEC_MP3, .sample_rate = 44100, .channels = 2 }, plus = { .codec = TD_CODEC_AAC, .sample_rate = 24000, .channels = 2, .plus = true };
    CHECK(!recorder_radio());
    recorder_radio_station("KEXP 90.3 Seattle", "https://kexp.streamguys1.com/kexp160.aac?a=b");
    CHECK(recorder_start(REC_IN_RADIO, NULL, false) == 0);
    const uint32_t no = recorder_radio(); CHECK(no);
    recorder_radio_codec(&mp3); recorder_radio_song("Bj\xc3\xb6rk", "J\xc3\xb3ga", true); MP3(400);
    recorder_radio_song("", "News at ten", false); MP3(200); recorder_pause(true); CHECK(recorder_radio_frame(fr, 417) != 0); recorder_pause(false); MP3(100);
    recorder_radio_song("", "", false); MP3(100);
    recorder_radio_codec(&plus); for (int i = 0; i < 100; i++) { memset(fr, 0x21, 300); fr[1] = (uint8_t)i; CHECK(recorder_radio_frame(fr, 300) == 0); }
    recorder_stop(); CHECK(!recorder_radio());
    CHECK(s_nsaved == 4 && !s_ndisc && !s_nerr);
    CHECK(media_probe(s_saved[0].path, &mi) == 0 && mi.from == FROM_RADIO && strstr(s_saved[0].path, "/KEXP 90.3 Seattle/") && strstr(s_saved[0].path, ".mp3") && mi.frame_count == 400 && mi.ours && mi.partial && !strcmp(mi.title, "J\xc3\xb3ga") && !strcmp(mi.artist, "Bj\xc3\xb6rk") && !strcmp(mi.album, "KEXP 90.3 Seattle") && !strcmp(mi.source, "KEXP 90.3 Seattle"));
    CHECK(media_probe(s_saved[1].path, &mi) == 0 && mi.frame_count == 300 && !mi.partial && !strcmp(mi.title, "News at ten") && !strcmp(mi.artist, "KEXP 90.3 Seattle"));
    CHECK(media_probe(s_saved[2].path, &mi) == 0 && strlen(mi.title) == 19 && mi.title[4] == '-');
    CHECK(media_probe(s_saved[3].path, &mi) == 0 && mi.fmt == MF_M4A && mi.frame_count == 100 && mi.sample_rate == 24000 && mi.asc_len == 5 && mi.aac_object == 2 && mi.asc[2] == 0x56 && mi.asc[3] == 0xE5 && mi.asc[4] == 0x98);
    for (int i = 0; i < 4; i++) CHECK(s_saved[i].duration_ms && s_saved[i].heard_ms == s_saved[i].duration_ms);           /* the radio is always heard */
    { FILE *f = fopen(s_saved[0].path, "rb"); static char h[4097]; CHECK(fread(h, 1, 4096, f) == 4096); fclose(f); bool u = false; for (int i = 0; i < 4050; i++) u = u || !memcmp(h + i, "https://kexp.streamguys1.com/kexp160.aac?a=b", 44); CHECK(u); }
    { FILE *f = fopen(s_saved[3].path, "rb"); static char h[60000]; const size_t n = fread(h, 1, sizeof h, f); fclose(f); bool u = false; for (size_t i = 0; i + 44 <= n; i++) u = u || !memcmp(h + i, "https://kexp.streamguys1.com/kexp160.aac?a=b", 44); CHECK(u); }
    /* titles that come too soon don't make files of their own: the song keeps the file, under the newest name */
    s_nsaved = 0; CHECK(recorder_start(REC_IN_RADIO, NULL, false) == 0);
    recorder_radio_codec(&mp3); recorder_radio_song("A", "B", true);
    for (int i = 0; i < 14; i++) { char q[8]; snprintf(q, sizeof q, "T%d", i); recorder_radio_song("X", q, false); MP3(5); }
    MP3(800); recorder_radio_song("Y", "Next", false); MP3(800); recorder_stop();
    CHECK(s_nsaved == 2 && media_probe(s_saved[0].path, &mi) == 0 && mi.frame_count == 870 && !strcmp(mi.title, "T13") && media_probe(s_saved[1].path, &mi) == 0 && !strcmp(mi.title, "Next"));
    /* a phone that says mono and sends stereo, and the other way round, and packets with nothing in them */
    for (int say = 1; say <= 2; say++) {
        const td_codec_info_t c = { .codec = TD_CODEC_SBC, .sample_rate = 48000, .channels = (uint8_t)say, .bits_per_sample = 16 };
        uint8_t au[8] = { (uint8_t)(3 - say) };
        s_phone = true; recorder_set_input_codec(&c); CHECK(recorder_start(REC_IN_PHONE, NULL, false) == 0);
        CHECK(recorder_push_encoded(au, 0, 1, 0) != 0);
        for (int i = 0; i < 300; i++) { au[0] = (uint8_t)(1 + (i + say) % 2); recorder_push_encoded(au, 8, 1, (uint32_t)i * 1024); usleep(300); }
        recorder_stop(); s_phone = false;
    }
    /* a card that takes 0.4 s between two songs: the monitor has each packet as it comes all the same, and nobody else decodes it */
    for (int sbc = 0; sbc < 2; sbc++) {
        const td_codec_info_t c = { .codec = sbc ? TD_CODEC_SBC : TD_CODEC_AAC, .sample_rate = 48000, .channels = 2, .bits_per_sample = 16 };
        uint8_t au[8] = { 2 };
        _Atomic unsigned *mon = sbc ? &s_mon_sbc : &s_mon_aac;
        s_set.keep_partial_tracks = true; s_nsaved = s_ndisc = 0; s_mon_aac = s_mon_sbc = s_vu_aac = s_vu = 0; s_slow = s_phone = true; s_mon = MON_BOARD;
        recorder_set_input_codec(&c); CHECK(recorder_start(REC_IN_PHONE, NULL, false) == 0);
        unsigned away = 0, sent = 0;
        for (int i = 0; i < 1200; i++) {
            if (i == 600) recorder_mark_track_boundary();
            CHECK(recorder_push_encoded(au, 8, 1, 0) == 0 && *mon == ++sent);
            if (s_away) away++;
            usleep(1000);
        }
        CHECK(away > 50);                                    /* it was away while they came */
        CHECK(recorder_push_encoded(au, 0, 1, 0) != 0 && *mon == sent);
        recorder_pause(true); CHECK(recorder_push_encoded(au, 8, 1, 0) != 0 && *mon == sent); recorder_pause(false);
        recorder_stop(); s_slow = s_phone = false; s_mon = MON_OFF; s_set.keep_partial_tracks = false;
        if (sbc) CHECK(!s_vu && !s_mon_aac && s_nsaved == 2 && abs((int)s_saved[0].duration_ms - 12800) <= 40 && abs((int)s_saved[1].duration_ms - 12800) <= 40 && s_saved[1].heard_ms + 40 >= s_saved[1].duration_ms);
        else CHECK(!s_vu_aac && s_nsaved == 2 && s_saved[0].duration_ms == 12800 && s_saved[1].duration_ms == 12800 && s_saved[1].heard_ms + 1 >= 12800);
        s_nsaved = s_ndisc = 0;
    }
    /* a phone's songs get the first free number of their album, whatever number the phone says; what was skipped takes none */
    for (int sbc = 0; sbc < 2; sbc++) {
        const td_codec_info_t c = { .codec = sbc ? TD_CODEC_SBC : TD_CODEC_AAC, .sample_rate = 48000, .channels = 2, .bits_per_sample = 16 };
        uint8_t au[8] = { 2 };
        char gap[400] = "";
        s_set.keep_partial_tracks = true; s_phone = true; recorder_set_input_codec(&c);
        for (int round = 0; round < 2; round++) {
            s_nsaved = s_ndisc = 0;
            CHECK(recorder_start(REC_IN_PHONE, NULL, false) == 0);
            static const char *const SONG[2][4] = { { "One", "Skipped", "Two", "Three" }, { "Two again", "Four", NULL, NULL } };
            for (int k = 0; k < 4 && SONG[round][k]; k++) {
                td_track_meta_t m = { .track_no = (uint16_t)(40 + k) };
                strcpy(m.title, SONG[round][k]); strcpy(m.artist, "Numbers"); strcpy(m.album, sbc ? "By Opus" : "By AAC");
                if (k) recorder_mark_track_boundary();
                recorder_push_meta(&m);
                for (int i = 0; i < (k == 1 && !round ? 100 : 600); i++) { recorder_push_encoded(au, 8, 1, 0); usleep(300); }
            }
            recorder_stop();
            static const char *const FILE_OF[2][3] = { { "/01 One.", "/02 Two.", "/03 Three." }, { "/02 Two again.", "/04 Four.", NULL } };
            CHECK(s_nsaved == 3 - round && s_ndisc == !round);
            for (int k = 0; k < s_nsaved; k++) {
                if (!strstr(s_saved[k].path, FILE_OF[round][k])) fprintf(stderr, "%s\n", s_saved[k].path);
                CHECK(strstr(s_saved[k].path, FILE_OF[round][k]) && media_probe(s_saved[k].path, &mi) == 0 && mi.track_no == atoi(FILE_OF[round][k] + 1));
            }
            if (!round) { strcpy(gap, s_saved[1].path); CHECK(remove(gap) == 0); }          /* and the number of one that was deleted is free again */
        }
        s_phone = false; s_set.keep_partial_tracks = false; s_nsaved = s_ndisc = 0;
    }
    /* how much of a phone's song was heard: what came while the monitor was on */
    for (int kind = 0; kind < 3; kind++) {
        const td_codec_info_t c = { .codec = TD_CODEC_AAC, .sample_rate = 48000, .channels = 2, .bits_per_sample = 16 };
        uint8_t au[8] = { 2 };
        const int packets = kind == 2 ? 400 : 500;           /* 8.5 s: too short to keep, and 10.7 s */
        s_set.keep_partial_tracks = true; s_nsaved = s_ndisc = 0;
        s_phone = true; s_mon = MON_OFF; recorder_set_input_codec(&c); CHECK(recorder_start(REC_IN_PHONE, NULL, false) == 0);
        for (int i = 0; i < packets; i++) { if (i == packets / 2 && kind) { usleep(300000); s_mon = MON_BOARD; } recorder_push_encoded(au, 8, 1, (uint32_t)i * 1024); usleep(300); }
        usleep(300000); s_mon = MON_OFF; recorder_stop(); s_phone = false; s_set.keep_partial_tracks = false;
        const td_saved_track_t *e = kind == 2 ? &s_disc : &s_saved[0];
        if (s_ndisc != (kind == 2) || s_nsaved != (kind != 2)) fprintf(stderr, "kind %d: %d saved, %d discarded, %d errors, last %d, %u ms\n", kind, (int)s_nsaved, (int)s_ndisc, (int)s_nerr, (int)s_lasterr, (unsigned)s_disc.duration_ms);
        CHECK(kind == 2 ? s_ndisc == 1 && !s_nsaved : s_nsaved == 1 && !s_ndisc);
        if (e->duration_ms < 8000 || (kind ? e->heard_ms < e->duration_ms * 45 / 100 || e->heard_ms > e->duration_ms * 55 / 100 : e->heard_ms)) { fprintf(stderr, "kind %d: %u ms, heard %u\n", kind, (unsigned)e->duration_ms, (unsigned)e->heard_ms); CHECK(0); }
    }
    s_nsaved = s_ndisc = 0; s_nerr = 0;
    /* "a file for each song" switched off: one, named after when it began */
    s_set.auto_split_tracks = false; s_nsaved = 0;
    CHECK(recorder_start(REC_IN_RADIO, NULL, false) == 0 && recorder_radio() == no + 2);
    recorder_radio_codec(&mp3); recorder_radio_song("A", "B", true); MP3(100); recorder_radio_song("C", "D", false); MP3(100); recorder_stop();
    CHECK(s_nsaved == 1 && media_probe(s_saved[0].path, &mi) == 0 && mi.frame_count == 200 && mi.title[4] == '-' && !strcmp(mi.artist, "KEXP 90.3 Seattle"));
    s_set.auto_split_tracks = true;

    /* ---- the card fills up: whatever is recorded, the tape ends by itself while there is room, and is whole ---- */
    for (int kind = 0; kind < 5; kind++) {
        s_nsaved = 0; s_nerr = 0; s_lasterr = -1; s_go = false; s_free = 100ull << 20; s_eat = 40ull << 20;
        const bool radio = kind < 2;
        CHECK(!recorder_full());
        if (radio) { CHECK(recorder_start(REC_IN_RADIO, NULL, false) == 0); recorder_radio_codec(kind ? &plus : &mp3); recorder_radio_song("A", "B", true); }
        else { CHECK(mic_start(MIC_BOARD, 0) == 0 && recorder_start(REC_IN_MIC, kind == 2 ? NULL : &w48, kind == 4) == 0); }
        for (int t = 0; t < 800 && !s_nerr; t++) { if (kind == 0) { MP3(1); } else if (kind == 1) recorder_radio_frame(fr, 300); else blocks(1); usleep(10000); }
        if (s_nerr != 1 || s_nsaved != 1 || s_lasterr != TD_REC_ERR_SD_FULL) fprintf(stderr, "kind %d: %d errors, last %d, %d saved, %llu free\n", kind, s_nerr, s_lasterr, s_nsaved, (unsigned long long)s_free);
        CHECK(s_nerr == 1 && s_lasterr == TD_REC_ERR_SD_FULL && s_nsaved == 1 && recorder_full() && s_saved[0].duration_ms > 1000);
        s_eat = 0; recorder_stop(); CHECK(s_nsaved == 1 && s_nerr == 1);
        CHECK(media_probe(s_saved[0].path, &mi) == 0 && mi.from == (radio ? FROM_RADIO : FROM_LIVE) && mi.duration_ms + 30 > s_saved[0].duration_ms && mi.duration_ms < s_saved[0].duration_ms + 30);
        if (!radio) { s_go = true; mic_stop(); }
    }
    /* ---- writing fails in the middle: said once, nothing hangs, and at the next start all of it that was written is saved, with its name ---- */
    signal(SIGXFSZ, SIG_IGN); s_free = 50000000000ull;
    struct rlimit was, small; getrlimit(RLIMIT_FSIZE, &was); small = was;
    for (int kind = 0; kind < 5; kind++) {
        s_nsaved = 0; s_nerr = 0; s_lasterr = -1; s_go = false;
        const bool radio = kind < 2;
        if (radio) { CHECK(recorder_start(REC_IN_RADIO, NULL, false) == 0); recorder_radio_codec(kind ? &plus : &mp3); recorder_radio_song("Artist", "Title", true); }
        else { CHECK(mic_start(MIC_BOARD, 0) == 0 && recorder_start(REC_IN_MIC, kind == 2 ? NULL : &w48, kind == 4) == 0); }
        small.rlim_cur = kind == 2 ? 12000 : kind == 3 ? 600000 : 150000; CHECK(setrlimit(RLIMIT_FSIZE, &small) == 0);
        for (int t = 0; t < 20000 && !s_nerr; t++) { if (kind == 0) { MP3(1); } else if (kind == 1) recorder_radio_frame(fr, 300); else blocks(1); if (radio && !(t % 20)) usleep(1000); }
        CHECK(s_nerr == 1 && s_lasterr == TD_REC_ERR_SD_WRITE);
        if (kind == 0) { MP3(5); } else if (kind > 1) blocks(5);
        recorder_stop(); CHECK(s_nerr == 1);
        CHECK(setrlimit(RLIMIT_FSIZE, &was) == 0);
        const int before = s_nsaved;
        CHECK(recorder_init() == 0);                                   /* the next start */
        if (s_nsaved != 1 || before) fprintf(stderr, "kind %d: %d saved at once, %d in all\n", kind, before, s_nsaved);
        CHECK(s_nsaved == 1 && media_probe(s_saved[0].path, &mi) == 0 && mi.duration_ms > 1000 && mi.from == (radio ? FROM_RADIO : FROM_LIVE) && !strcmp(mi.artist, radio ? "Artist" : "Microphones"));
        if (!radio) { s_go = true; mic_stop(); }
    }
    { DIR *d = opendir(TD_REC_DIR); struct dirent *e; while ((e = readdir(d))) CHECK(e->d_name[0] == '.'); closedir(d); }           /* nothing is left lying about */
    /* ---- and it says so some minutes before ---- */
    s_nsaved = 0; s_nerr = 0; s_lasterr = -1; s_free = 400ull << 20; s_eat = 3ull << 20;
    CHECK(recorder_start(REC_IN_RADIO, NULL, false) == 0); recorder_radio_codec(&mp3); recorder_radio_song("A", "B", true);
    for (int t = 0; t < 1200 && !s_nerr; t++) { MP3(1); usleep(10000); }
    CHECK(s_nerr == 1 && s_lasterr == TD_REC_NOTE_SD_LOW && !s_nsaved);
    for (int t = 0; t < 300; t++) { MP3(1); usleep(10000); }
    CHECK(s_nerr == 1); recorder_stop(); CHECK(s_nsaved == 1);
#endif
    fprintf(stderr, "test_mic OK\n");
    return 0;
}
