/* Espressif's codec library for the apps: AAC, ALAC and MP3 with Apple's own codecs (Android has them elsewhere), Opus and Vorbis with libopus and libvorbis. SBC isn't among them, and only Bluetooth needs it. */
#include "chip.h"
#include "decoder/impl/esp_aac_dec.h"
#include "decoder/impl/esp_alac_dec.h"
#include "decoder/impl/esp_mp3_dec.h"
#include "decoder/impl/esp_opus_dec.h"
#include "decoder/impl/esp_sbc_dec.h"
#include "decoder/impl/esp_vorbis_dec.h"
#include "encoder/impl/esp_aac_enc.h"
#include "encoder/impl/esp_opus_enc.h"
#include "encoder/impl/esp_sbc_enc.h"
#ifdef __APPLE__
#include <AudioToolbox/AudioToolbox.h>
#endif
#include <math.h>
#include <opus.h>
#include <vorbis/codec.h>

#ifdef __APPLE__
#define NO_MORE 1                                       /* from the callback: the rest comes with the next call */

typedef struct {
    AudioConverterRef c;
    uint32_t id, rate, frames;                          /* of what comes out; a packet's frames */
    uint8_t ch;
    bool plus;
    const uint8_t *p;                                   /* what is to go in, for one call */
    uint32_t len;
    AudioStreamPacketDescription d;
    uint8_t *told;                                      /* ALAC: the file's own */
    uint32_t told_len;
    uint8_t bytes;                                      /* ALAC: of a sample; 0: 2, as all the others */
} co_t;

static AudioStreamBasicDescription deep(uint32_t rate, uint8_t ch, uint8_t bytes)      /* of a sample */
{
    return (AudioStreamBasicDescription){ .mSampleRate = rate, .mFormatID = kAudioFormatLinearPCM, .mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
                                          .mBytesPerPacket = (uint32_t)bytes * ch, .mFramesPerPacket = 1, .mBytesPerFrame = (uint32_t)bytes * ch, .mChannelsPerFrame = ch, .mBitsPerChannel = 8u * bytes };
}
static AudioStreamBasicDescription pcm(uint32_t rate, uint8_t ch) { return deep(rate, ch, 2); }

/* ---- decoding ---- */
static OSStatus one_packet(AudioConverterRef c, UInt32 *n, AudioBufferList *b, AudioStreamPacketDescription **d, void *arg)
{
    (void)c;
    co_t *o = arg;
    if (!o->len) { *n = 0; return NO_MORE; }
    *n = 1;
    b->mBuffers[0].mData = (void *)(uintptr_t)o->p;
    b->mBuffers[0].mDataByteSize = o->len;
    o->d = (AudioStreamPacketDescription){ .mDataByteSize = o->len };
    if (d) *d = &o->d;
    o->len = 0;
    return noErr;
}

/* What an AAC file has in its "esds". For AAC+: the hidden half is there, at twice the rate. One channel can have both sides
 * hidden in it as well (version 2); if it hasn't, both come out the same. */
static size_t aac_cookie(uint8_t *o, uint32_t rate, uint8_t ch, bool plus)
{
    static const uint32_t rates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000 };
    unsigned i = 0, j = 0;
    while (i < 11 && rates[i] != rate) i++;
    while (j < 11 && rates[j] != 2 * rate) j++;
    uint8_t asc[4];
    size_t n = 2;
    if (plus) {
        const uint32_t v = (ch == 1 ? 29u : 5u) << 27 | i << 23 | (uint32_t)ch << 19 | j << 15 | 2u << 10;
        for (int k = 0; k < 4; k++) asc[k] = (uint8_t)(v >> (24 - 8 * k));
        n = 4;
    } else { asc[0] = (uint8_t)(2 << 3 | i >> 1); asc[1] = (uint8_t)(i << 7 | ch << 3); }
    const uint8_t head[] = { 3, (uint8_t)(23 + n), 0, 0, 0, 4, (uint8_t)(15 + n), 0x40, 0x15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, (uint8_t)n };
    memcpy(o, head, sizeof head);
    memcpy(o + sizeof head, asc, n);
    memcpy(o + sizeof head + n, (const uint8_t[]){ 6, 1, 2 }, 3);
    return sizeof head + n + 3;
}

static bool dec_make(co_t *o)
{
    if (o->c) AudioConverterDispose(o->c);
    o->c = NULL;
    const AudioStreamBasicDescription in = { .mSampleRate = o->rate, .mFormatID = o->id, .mFramesPerPacket = o->frames, .mChannelsPerFrame = o->ch }, out = deep(o->rate, o->ch, o->bytes ? o->bytes : 2);
    OSStatus e = AudioConverterNew(&in, &out, &o->c);
    if (!e && o->told) e = AudioConverterSetProperty(o->c, kAudioConverterDecompressionMagicCookie, o->told_len, o->told);
    else if (!e && o->id != kAudioFormatMPEGLayer3) {
        uint8_t k[40];
        const size_t n = aac_cookie(k, o->plus ? o->rate / 2 : o->rate, o->id == kAudioFormatMPEG4AAC_HE_V2 ? 1 : o->ch, o->plus);
        e = AudioConverterSetProperty(o->c, kAudioConverterDecompressionMagicCookie, (UInt32)n, k);
    }
    if (e) chip_log('W', "codecs", "no decoder for '%.4s' %u Hz %u ch: %d", (char *)&(uint32_t){ htonl(o->id) }, o->rate, o->ch, (int)e);
    if (e && o->c) { AudioConverterDispose(o->c); o->c = NULL; }
    return !e;
}

static esp_audio_err_t dec_run(co_t *o, esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *out, esp_audio_dec_info_t *info)
{
    const uint32_t size = (o->bytes ? o->bytes : 2u) * o->ch;
    in->consumed = in->len;
    out->decoded_size = 0;
    if (!o->c) return ESP_AUDIO_ERR_FAIL;
    o->p = in->buffer;
    o->len = in->len;
    UInt32 n = out->len / size;
    AudioBufferList b = { 1, { { o->ch, out->len, out->buffer } } };
    const OSStatus e = AudioConverterFillComplexBuffer(o->c, one_packet, o, &n, &b, NULL);
    if (e && e != NO_MORE) { AudioConverterReset(o->c); return ESP_AUDIO_ERR_FAIL; }
    out->decoded_size = n * size;
    info->sample_rate = o->rate;
    info->channel = o->ch;
    info->bits_per_sample = 16;
    return ESP_AUDIO_ERR_OK;
}
static esp_audio_err_t co_close(void *h) { co_t *o = h; if (o) { if (o->c) AudioConverterDispose(o->c); free(o->told); free(o); } return ESP_AUDIO_ERR_OK; }
static esp_audio_err_t co_reset(void *h) { co_t *o = h; if (o->c) AudioConverterReset(o->c); return ESP_AUDIO_ERR_OK; }

esp_audio_err_t esp_aac_dec_open(void *cfg, uint32_t sz, void **h)
{
    (void)sz;
    const esp_aac_dec_cfg_t *c = cfg;
    co_t *o = calloc(1, sizeof *o);
    o->plus = c->aac_plus_enable;
    o->id = !o->plus ? kAudioFormatMPEG4AAC : c->channel == 1 ? kAudioFormatMPEG4AAC_HE_V2 : kAudioFormatMPEG4AAC_HE;
    o->rate = (uint32_t)c->sample_rate * (o->plus ? 2 : 1);
    o->frames = o->plus ? 2048 : 1024;
    o->ch = o->id == kAudioFormatMPEG4AAC_HE_V2 ? 2 : c->channel;
    if (!dec_make(o)) { free(o); return ESP_AUDIO_ERR_NOT_SUPPORT; }
    *h = o;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_aac_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f) { return dec_run(h, i, o, f); }
esp_audio_err_t esp_aac_dec_close(void *h) { return co_close(h); }

esp_audio_err_t esp_mp3_dec_open(void *cfg, uint32_t sz, void **h) { (void)cfg; (void)sz; co_t *o = calloc(1, sizeof *o); o->id = kAudioFormatMPEGLayer3; *h = o; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_mp3_dec_decode(void *h, esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *out, esp_audio_dec_info_t *info)
{
    co_t *o = h;
    const uint8_t *p = in->buffer;
    if (in->len < 4 || p[0] != 0xFF || (p[1] & 0xE0) != 0xE0) return ESP_AUDIO_ERR_FAIL;
    static const uint32_t rates[] = { 44100, 48000, 32000 };
    const int v = p[1] >> 3 & 3, r = p[2] >> 2 & 3;                      /* 3: MPEG 1, 2: 2, 0: 2.5 */
    if (r == 3 || v == 1) return ESP_AUDIO_ERR_FAIL;
    const uint32_t rate = rates[r] >> (v == 3 ? 0 : v == 2 ? 1 : 2), frames = v == 3 ? 1152 : 576;
    const uint8_t ch = p[3] >> 6 == 3 ? 1 : 2;
    if (!o->c || rate != o->rate || ch != o->ch) { o->rate = rate; o->ch = ch; o->frames = frames; if (!dec_make(o)) return ESP_AUDIO_ERR_FAIL; }
    return dec_run(o, in, out, info);
}
esp_audio_err_t esp_mp3_dec_reset(void *h) { return co_reset(h); }
esp_audio_err_t esp_mp3_dec_close(void *h) { return co_close(h); }

/* As Espressif's: 16 bits as they are, 20 and 24 in 3 bytes, 32 in 4; and what it says is always 16 */
esp_audio_err_t esp_alac_dec_open(void *cfg, uint32_t sz, void **h)
{
    (void)sz;
    const esp_alac_dec_cfg_t *c = cfg;
    const uint8_t *k = c->codec_spec_info;
    if (!k || c->spec_info_len < 24) return ESP_AUDIO_ERR_INVALID_PARAMETER;
    co_t *o = calloc(1, sizeof *o);
    *o = (co_t){ .id = kAudioFormatAppleLossless, .rate = (uint32_t)k[20] << 24 | k[21] << 16 | k[22] << 8 | k[23], .ch = k[9],
                 .frames = (uint32_t)k[0] << 24 | k[1] << 16 | k[2] << 8 | k[3], .told = malloc(24), .told_len = 24, .bytes = k[5] == 20 ? 3 : k[5] / 8 };
    memcpy(o->told, k, 24);
    if (!dec_make(o)) { co_close(o); return ESP_AUDIO_ERR_NOT_SUPPORT; }
    *h = o;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_alac_dec_decode(void *h, esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *out, esp_audio_dec_info_t *info)
{
    co_t *o = h;
    const uint32_t need = o->frames * o->bytes * o->ch;
    if (need > out->len) { out->needed_size = need; return ESP_AUDIO_ERR_BUFF_NOT_ENOUGH; }
    return dec_run(o, in, out, info);
}
esp_audio_err_t esp_alac_dec_reset(void *h) { return co_reset(h); }
esp_audio_err_t esp_alac_dec_close(void *h) { return co_close(h); }
#endif

/* ---- Vorbis ---- libvorbis: iOS has no decoder for it, only the Mac has */
typedef struct { vorbis_info i; vorbis_dsp_state d; vorbis_block b; bool runs; } vo_t;
static bool vo_head(vo_t *o, vorbis_comment *c, uint8_t kind, const uint8_t *p, size_t n)       /* a header without its first 7 bytes */
{
    uint8_t *b = malloc(7 + n);
    b[0] = kind;
    memcpy(b + 1, "vorbis", 6);
    memcpy(b + 7, p, n);
    ogg_packet k = { .packet = b, .bytes = (long)(7 + n), .b_o_s = kind == 1 };
    const int e = vorbis_synthesis_headerin(&o->i, c, &k);
    free(b);
    return !e;
}
esp_audio_err_t esp_vorbis_dec_close(void *h)
{
    vo_t *o = h;
    if (!o) return ESP_AUDIO_ERR_OK;
    if (o->runs) { vorbis_block_clear(&o->b); vorbis_dsp_clear(&o->d); }
    vorbis_info_clear(&o->i);
    free(o);
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_vorbis_dec_open(void *cfg, uint32_t sz, void **h)
{
    (void)sz;
    const esp_vorbis_dec_cfg_t *c = cfg;
    static const uint8_t none[9] = { [8] = 1 };                              /* no comments */
    vo_t *o = calloc(1, sizeof *o);
    vorbis_comment said;
    vorbis_info_init(&o->i);
    vorbis_comment_init(&said);
    const bool ok = vo_head(o, &said, 1, c->info_header, c->info_size) && vo_head(o, &said, 3, none, sizeof none) && vo_head(o, &said, 5, c->setup_header, c->setup_size);
    vorbis_comment_clear(&said);
    if (ok && !vorbis_synthesis_init(&o->d, &o->i)) { vorbis_block_init(&o->d, &o->b); o->runs = true; }
    if (!o->runs) { chip_log('W', "codecs", "not Vorbis that can be decoded"); esp_vorbis_dec_close(o); return ESP_AUDIO_ERR_NOT_SUPPORT; }
    *h = o;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_vorbis_dec_decode(void *h, esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *out, esp_audio_dec_info_t *info)
{
    vo_t *o = h;
    const int ch = o->i.channels;
    const uint32_t most = (uint32_t)vorbis_info_blocksize(&o->i, 1) / 2 * 2 * (uint32_t)ch;
    out->decoded_size = 0;
    if (most > out->len) { out->needed_size = most; return ESP_AUDIO_ERR_BUFF_NOT_ENOUGH; }
    in->consumed = in->len;
    ogg_packet k = { .packet = in->buffer, .bytes = in->len, .granulepos = -1 };
    if (vorbis_synthesis(&o->b, &k) || vorbis_synthesis_blockin(&o->d, &o->b)) return ESP_AUDIO_ERR_FAIL;
    int16_t *to = (int16_t *)out->buffer;
    float **pcm_;
    for (int n; (n = vorbis_synthesis_pcmout(&o->d, &pcm_)) > 0; vorbis_synthesis_read(&o->d, n)) {     /* none for the first packet: it takes two */
        for (int i = 0; i < n; i++) for (int c = 0; c < ch; c++) *to++ = (int16_t)lrintf(fmaxf(-32768, fminf(32767, pcm_[c][i] * 32768)));
    }
    out->decoded_size = (uint32_t)((uint8_t *)to - out->buffer);
    info->sample_rate = (int)o->i.rate;
    info->channel = (uint8_t)ch;
    info->bits_per_sample = 16;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_vorbis_dec_reset(void *h) { vorbis_synthesis_restart(&((vo_t *)h)->d); return ESP_AUDIO_ERR_OK; }

/* ---- Opus ---- libopus, as on a board. Apple's encoder is always in the mode for speech, which takes away what is below 70 Hz (5 dB at
 * 48 Hz, 11 at 32), and can't be told otherwise; Apple's decoder drops the first 2.5 ms, which the player counts on. */
typedef struct { OpusEncoder *e; OpusDecoder *d; uint32_t rate; uint8_t ch, head[19]; } op_t;
static void op_close(op_t *o) { if (!o) return; if (o->e) opus_encoder_destroy(o->e); if (o->d) opus_decoder_destroy(o->d); free(o); }

esp_audio_err_t esp_opus_dec_open(void *cfg, uint32_t sz, void **h)
{
    (void)sz;
    const esp_opus_dec_cfg_t *c = cfg;
    op_t *o = calloc(1, sizeof *o);
    *o = (op_t){ .d = opus_decoder_create((opus_int32)c->sample_rate, c->channel, NULL), .rate = c->sample_rate, .ch = c->channel };
    if (!o->d) { op_close(o); return ESP_AUDIO_ERR_NOT_SUPPORT; }
    *h = o;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_opus_dec_decode(void *h, esp_audio_dec_in_raw_t *in, esp_audio_dec_out_frame_t *out, esp_audio_dec_info_t *info)
{
    op_t *o = h;
    in->consumed = in->len;
    out->decoded_size = 0;
    const int n = in->len ? opus_decoder_get_nb_samples(o->d, in->buffer, (opus_int32)in->len) : 0;
    if (n <= 0) return ESP_AUDIO_ERR_FAIL;
    const uint32_t size = (uint32_t)n * 2 * o->ch;
    if (size > out->len) { out->needed_size = size; return ESP_AUDIO_ERR_BUFF_NOT_ENOUGH; }
    const int got = opus_decode(o->d, in->buffer, (opus_int32)in->len, (opus_int16 *)out->buffer, n, 0);
    if (got <= 0) return ESP_AUDIO_ERR_FAIL;
    out->decoded_size = (uint32_t)got * 2 * o->ch;
    info->sample_rate = o->rate;
    info->channel = o->ch;
    info->bits_per_sample = 16;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_opus_dec_reset(void *h) { op_t *o = h; opus_decoder_ctl(o->d, OPUS_RESET_STATE); return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_opus_dec_close(void *h) { op_close(h); return ESP_AUDIO_ERR_OK; }

/* ---- encoding ---- */
#ifdef __APPLE__
static OSStatus some_pcm(AudioConverterRef c, UInt32 *n, AudioBufferList *b, AudioStreamPacketDescription **d, void *arg)
{
    (void)c; (void)d;
    co_t *o = arg;
    if (!o->len) { *n = 0; return NO_MORE; }
    *n = o->len / (2u * o->ch);
    b->mBuffers[0].mData = (void *)(uintptr_t)o->p;
    b->mBuffers[0].mDataByteSize = o->len;
    o->len = 0;
    return noErr;
}
static esp_audio_err_t enc_open(uint32_t id, uint32_t rate, uint8_t ch, uint32_t frames, uint32_t bps, void **h)
{
    co_t *o = calloc(1, sizeof *o);
    *o = (co_t){ .id = id, .rate = rate, .ch = ch, .frames = frames };
    const AudioStreamBasicDescription in = pcm(rate, ch), out = { .mSampleRate = rate, .mFormatID = id, .mFramesPerPacket = frames, .mChannelsPerFrame = ch };
    const OSStatus e = AudioConverterNew(&in, &out, &o->c);
    if (e) { chip_log('E', "codecs", "no encoder for %u Hz %u ch: %d", rate, ch, (int)e); free(o); return ESP_AUDIO_ERR_NOT_SUPPORT; }
    if (bps && AudioConverterSetProperty(o->c, kAudioConverterEncodeBitRate, sizeof bps, &bps)) chip_log('W', "codecs", "%u bps: the encoder picks its own", bps);
    *h = o;
    return ESP_AUDIO_ERR_OK;
}
static esp_audio_err_t enc_run(co_t *o, esp_audio_enc_in_frame_t *in, esp_audio_enc_out_frame_t *out)
{
    o->p = in->buffer;
    o->len = in->len;
    out->encoded_bytes = 0;
    UInt32 n = 1;
    AudioBufferList b = { 1, { { o->ch, out->len, out->buffer } } };
    AudioStreamPacketDescription d;
    const OSStatus e = AudioConverterFillComplexBuffer(o->c, some_pcm, o, &n, &b, &d);
    if (e && e != NO_MORE) return ESP_AUDIO_ERR_FAIL;
    if (n) out->encoded_bytes = d.mDataByteSize;                             /* none: it still looks ahead */
    return ESP_AUDIO_ERR_OK;
}
static esp_audio_err_t enc_size(co_t *o, int *in, int *out) { *in = (int)(o->frames * 2 * o->ch); *out = 768 * o->ch; return ESP_AUDIO_ERR_OK; }
#endif

esp_audio_err_t esp_opus_enc_open(void *cfg, uint32_t sz, void **h)
{
    (void)sz;
    const esp_opus_enc_config_t *c = cfg;
    int e = OPUS_OK;
    op_t *o = calloc(1, sizeof *o);
    *o = (op_t){ .rate = (uint32_t)c->sample_rate, .ch = (uint8_t)c->channel };
    o->e = opus_encoder_create(c->sample_rate, c->channel, c->application_mode == ESP_OPUS_ENC_APPLICATION_VOIP ? OPUS_APPLICATION_VOIP : OPUS_APPLICATION_AUDIO, &e);
    if (!o->e || opus_encoder_ctl(o->e, OPUS_SET_BITRATE(c->bitrate)) != OPUS_OK) {
        chip_log('E', "codecs", "no Opus encoder for %d Hz %d ch, %d bps: %d", c->sample_rate, c->channel, c->bitrate, e);
        op_close(o);
        return ESP_AUDIO_ERR_NOT_SUPPORT;
    }
    opus_encoder_ctl(o->e, OPUS_SET_COMPLEXITY(10));                         /* what the deck asks for is what a board can do */
    opus_encoder_ctl(o->e, OPUS_SET_VBR(c->enable_vbr));
    opus_int32 ahead = 0;
    opus_encoder_ctl(o->e, OPUS_GET_LOOKAHEAD(&ahead));
    const uint32_t skip = (uint32_t)ahead * (48000 / o->rate);
    memcpy(o->head, "OpusHead\1", 9);
    o->head[9] = o->ch;
    o->head[10] = (uint8_t)skip;
    o->head[11] = (uint8_t)(skip >> 8);
    *h = o;
    return ESP_AUDIO_ERR_OK;
}
esp_audio_err_t esp_opus_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *out)
{
    op_t *o = h;
    const int n = opus_encode(o->e, (const opus_int16 *)i->buffer, (int)(i->len / (2u * o->ch)), out->buffer, (opus_int32)out->len);
    out->encoded_bytes = n > 0 ? (uint32_t)n : 0;
    return n > 0 ? ESP_AUDIO_ERR_OK : ESP_AUDIO_ERR_FAIL;
}
esp_audio_err_t esp_opus_enc_get_frame_size(void *h, int *in, int *out) { const op_t *o = h; *in = (int)(o->rate / 50 * 2 * o->ch); *out = 1500 * o->ch; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_opus_enc_get_info(void *h, esp_audio_enc_info_t *i) { op_t *o = h; i->codec_spec_info = o->head; i->spec_info_len = sizeof o->head; return ESP_AUDIO_ERR_OK; }
void esp_opus_enc_close(void *h) { op_close(h); }

#ifdef __APPLE__
esp_audio_err_t esp_aac_enc_open(void *cfg, uint32_t sz, void **h)
{
    (void)sz;
    const esp_aac_enc_config_t *c = cfg;
    return enc_open(kAudioFormatMPEG4AAC, (uint32_t)c->sample_rate, (uint8_t)c->channel, 1024, (uint32_t)c->bitrate, h);
}
esp_audio_err_t esp_aac_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o) { return enc_run(h, i, o); }
esp_audio_err_t esp_aac_enc_get_frame_size(void *h, int *in, int *out) { return enc_size(h, in, out); }
void esp_aac_enc_close(void *h) { co_close(h); }
#endif

/* ---- SBC ---- */
esp_audio_err_t esp_sbc_dec_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = NULL; return ESP_AUDIO_ERR_NOT_SUPPORT; }
esp_audio_err_t esp_sbc_dec_decode(void *h, esp_audio_dec_in_raw_t *i, esp_audio_dec_out_frame_t *o, esp_audio_dec_info_t *f) { (void)h; (void)i; (void)o; (void)f; return ESP_AUDIO_ERR_NOT_SUPPORT; }
esp_audio_err_t esp_sbc_dec_close(void *h) { (void)h; return ESP_AUDIO_ERR_OK; }
esp_audio_err_t esp_sbc_enc_open(void *c, uint32_t n, void **h) { (void)c; (void)n; *h = NULL; return ESP_AUDIO_ERR_NOT_SUPPORT; }
esp_audio_err_t esp_sbc_enc_process(void *h, esp_audio_enc_in_frame_t *i, esp_audio_enc_out_frame_t *o) { (void)h; (void)i; (void)o; return ESP_AUDIO_ERR_NOT_SUPPORT; }
esp_audio_err_t esp_sbc_enc_get_frame_size(void *h, int *in, int *out) { (void)h; *in = *out = 0; return ESP_AUDIO_ERR_NOT_SUPPORT; }
void esp_sbc_enc_close(void *h) { (void)h; }
