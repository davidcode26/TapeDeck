#pragma once
/*
 * What a USB microphone or speaker can do, read from its configuration descriptor: USB Audio Class 1.0
 * and 2.0, full and high speed. Portable C; the device is untrusted, so every length is checked.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UA_RATES 16

typedef struct {
    uint8_t  ver;                   /* 1 or 2 */
    uint8_t  iface, alt;            /* the streaming interface and the setting that turns it on */
    uint8_t  ac_iface;              /* the control interface: class 2.0 clock requests go there */
    uint8_t  ep, interval;          /* endpoint; bInterval: a packet every 2^(n-1) (micro)frames */
    uint16_t mps;                   /* most bytes in a packet */
    bool     multi;                 /* more than one packet per microframe: the host library can't */
    uint8_t  channels, bytes, bits; /* bytes per sample on the wire, the bits used are the top ones */
    uint8_t  clock, selector;       /* class 2.0 entities; selector 0: none */
    bool     rate_ctl;              /* class 1.0: the endpoint takes a rate */
    uint8_t  nrates;                /* 0: anything from rate_min to rate_max */
    uint32_t rates[UA_RATES], rate_min, rate_max;
    uint8_t  terminal;              /* where the sound enters the device, or leaves it */
    /* speakers only */
    uint32_t mask;                  /* which speaker each channel is, as in a WAV file; 0: it doesn't say */
    bool     async;                 /* it plays at its own clock's speed … */
    uint8_t  fb_ep, fb_interval;    /* … and says how fast that is here (0: it doesn't) */
    uint16_t fb_mps;
} ua_alt_t;

/* PCM microphone settings found, at most max. Class 2.0 ones have no rates yet: see ua_add_ranges. */
int  ua_parse(const uint8_t *cfg, size_t len, ua_alt_t *out, int max);
int  ua_parse_out(const uint8_t *cfg, size_t len, ua_alt_t *out, int max);      /* the same for speakers */
/* the clock behind input pin (from 1) of a clock selector, or 0 */
uint8_t ua_selector_pin(const uint8_t *cfg, size_t len, uint8_t ac_iface, uint8_t selector, uint8_t pin);
/* the answer to a class 2.0 "range" request for the clock's rate */
void ua_add_ranges(ua_alt_t *a, const uint8_t *data, size_t len);

typedef enum { UA_OK, UA_NONE, UA_MANY_CHANNELS } ua_fit_t;
/* The best setting for the recorder: mono or stereo, 16 bit or more, up to 48 kHz. */
ua_fit_t ua_choose(const ua_alt_t *a, int n, bool high_speed, int *idx, uint32_t *rate);
/* The best one for a WAV file that keeps everything: most channels, then over 16 bit, then the
 * highest rate up to max_rate. UA_OK or UA_NONE. */
#define UA_RAW_CH 32
ua_fit_t ua_choose_raw(const ua_alt_t *a, int n, bool high_speed, uint32_t max_rate, int *idx, uint32_t *rate);
/* The best one to play to: most channels, then the rate: 48 kHz, 44.1, higher
 * ones, lower ones; then over 16 bit. max_mps: the
 * largest packet the host can send. */
ua_fit_t ua_choose_out(const ua_alt_t *a, int n, bool high_speed, uint16_t max_mps, int *idx, uint32_t *rate);

/* The volume control on the way from terminal to the speakers. False: there is none. */
typedef struct { uint8_t unit; uint32_t mute, volume; } ua_feature_t;    /* bits: 0 all channels together, 1 the first, … */
bool ua_feature(const uint8_t *cfg, size_t len, uint8_t ver, uint8_t ac_iface, uint8_t terminal, ua_feature_t *f);
/* The one next to a microphone stream's terminal. Not past a mixer or a selector: the channels there may be others. */
bool ua_feature_in(const uint8_t *cfg, size_t len, uint8_t ver, uint8_t ac_iface, uint8_t terminal, ua_feature_t *f);

/* A feedback packet: frames wanted per (micro)frame, 16.16. nominal: what the rate comes to. Devices
 * disagree about the format, so it is told by the size of the number. 0: nonsense. */
uint32_t ua_feedback(const uint8_t *p, size_t n, uint32_t nominal);
