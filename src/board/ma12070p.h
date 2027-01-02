#pragma once
/*
 * Infineon MA12070P, a stereo class D amplifier with a digital input, as on InnoMaker's AMP Pro and AMP Pro Mini hats ("2x80W").
 * Only built with TD_AMP_MA12070P (platformio.ini, env:coreboard1-amp). Wiring: docs/BRINGUP.md, "An amplifier on the header".
 *   ma12070p.c        the chip: what it wants to be told, in which order. Knows nothing of the board (test/host/test_ma12070p.c)
 *   ma12070p_wire.c   the wires to it: I2C, I2S and two pins
 */
#ifdef TD_AMP_MA12070P
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* How loud full volume is, in dB below all it can do. With 24 V and 8 ohms that would be some 36 W, enough to ruin a small speaker:
 * -12 dB is a sixteenth of it. Say 0 (-DTD_AMP_MAX_DB=0) for speakers that can take it */
#ifndef TD_AMP_MAX_DB
#define TD_AMP_MAX_DB (-12)
#endif
#define MA12070P_ADDR 0x20                  /* AD0 and AD1 low, as Raspberry Pi's driver has it for this hat */

/* ---- the chip ---- */
typedef struct {
    bool (*put)(uint8_t reg, uint8_t v);    /* over I2C. False: no answer */
    bool (*get)(uint8_t reg, uint8_t *v);
    bool (*clock)(uint32_t rate);           /* the I2S clocks, 64 a frame; 0 = stop them */
    void (*enable)(bool on);                /* /ENABLE, which is low when it is on */
    void (*unmute)(bool on);                /* /MUTE, which is high when it plays */
    void (*wait)(uint32_t ms);
} ma12070p_io_t;

void ma12070p_init(const ma12070p_io_t *io);
bool ma12070p_start(uint32_t rate);         /* 44100 or 48000. False: it doesn't answer, it has no power or isn't there */
void ma12070p_stop(void);
bool ma12070p_on(void);
void ma12070p_volume(float db);             /* 0 = as loud as TD_AMP_MAX_DB lets it. This and mute are kept for the next start */
void ma12070p_mute(bool on);
bool ma12070p_check(void);                  /* logs what is wrong with it, when that changes. False: it answers nothing any more */
void ma12070p_look(char *out, size_t n);    /* for the console: what it is set to and what it complains about */

/* ---- the wires ---- */
typedef struct {
    int bclk, ws, dout;
    int sda, scl;
    int enable, mute;
    int i2s_port, i2c_port;
} ma12070p_pins_t;

void ma12070p_wire(const ma12070p_pins_t *p);           /* keeps it off and silent; takes no memory until the first start */
bool ma12070p_write(const void *pcm, size_t bytes);     /* 16 bits, stereo. False: it is gone, and off */
#endif
