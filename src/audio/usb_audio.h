#pragma once
/*
 * What a USB microphone can do, read from its configuration descriptor: USB Audio Class 1.0 and 2.0,
 * full and high speed. Portable C; the device is untrusted, so every length is checked.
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
} ua_alt_t;

/* PCM microphone settings found, at most max. Class 2.0 ones have no rates yet: see ua_add_ranges. */
int  ua_parse(const uint8_t *cfg, size_t len, ua_alt_t *out, int max);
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
