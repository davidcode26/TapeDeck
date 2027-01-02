/* The MA12070P (src/board/ma12070p.c) against a chip that insists on its datasheet: the clock before it is switched on, no sound before it is
 * set up, silent before it is switched off */
#include "board/ma12070p.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static bool s_power, s_enabled = true, s_unmuted = true;                    /* until it is told otherwise */
static uint32_t s_rate, s_cleared, s_waited;
static uint8_t s_reg[128];
static bool sounds(void) { return s_power && s_enabled && s_unmuted && !(s_reg[0x36] & 0x80); }
static bool set_up(void) { return s_rate && s_reg[0x35] == 0x08 && (s_reg[0x36] & 0x7F) == 0x01; }
static bool put(uint8_t r, uint8_t v)
{
    CHECK(r <= 80);                                                         /* the rest can only be read */
    if (!s_power || !s_enabled || s_waited < 1) return false;
    if (r == 0x2D && (s_reg[r] & 4) && !(v & 4)) { s_cleared++; s_reg[0x6D] = 0; }
    s_reg[r] = v;
    if (sounds()) CHECK(set_up());
    return true;
}
static bool get(uint8_t r, uint8_t *v) { if (s_power && s_enabled) *v = s_reg[r]; return s_power && s_enabled; }
static bool run_clock(uint32_t rate) { CHECK(!rate != !s_rate); if (!rate) CHECK(!s_enabled); s_rate = rate; return true; }
static void enable(bool on)
{
    if (on) { CHECK(s_rate && !s_enabled); memset(s_reg, 0, sizeof s_reg); s_reg[0x35] = s_reg[0x36] = 1; s_reg[0x40] = 0x18; s_reg[0x2D] = 0x10; }
    else CHECK(!sounds());
    s_enabled = on;
    s_waited = 0;
}
static void unmute(bool on) { s_unmuted = on; if (sounds()) CHECK(set_up()); }
static void pause_ms(uint32_t ms) { s_waited += ms; }
static bool off(void) { return !s_enabled && !s_unmuted && !s_rate; }
static int quarters(void) { return s_reg[0x40] * 4 + s_reg[0x41]; }         /* 96 = 0 dB, one more = 0.25 dB less */
#define FULL (96 - 4 * TD_AMP_MAX_DB)

int main(void)
{
    const ma12070p_io_t io = { put, get, run_clock, enable, unmute, pause_ms };
    char m[120];
    ma12070p_init(&io); CHECK(off());
    ma12070p_stop(); CHECK(off() && !ma12070p_on());                        /* never started */
    CHECK(!ma12070p_start(48000) && off());                                 /* no power */
    s_power = true;
    CHECK(!ma12070p_start(16000) && off());                                 /* a rate it can't do */
    /* the power came later: the next start finds it. What the volume was set to before counts */
    ma12070p_volume(-20.25f);
    CHECK(ma12070p_start(48000) && ma12070p_on() && sounds() && s_rate == 48000 && s_cleared == 1 && quarters() == FULL + 81);
    CHECK(ma12070p_start(48000) && s_cleared == 1);                         /* is on */
    ma12070p_volume(0); CHECK(quarters() == FULL);
    ma12070p_volume(12); CHECK(quarters() == FULL);                         /* never louder than allowed */
    ma12070p_volume(-96); CHECK(quarters() == FULL + 384);
    ma12070p_volume(-500); CHECK(quarters() == 168 * 4);
    ma12070p_look(m, sizeof m); CHECK(!strcmp(m, "MA12070P on; 35 08 36 01 40 A8 41 00 7C 00 6D 00"));
    ma12070p_look(m, 20); CHECK(strlen(m) < 20);
    /* muted, also over a new start */
    ma12070p_mute(true); CHECK(!sounds() && !s_unmuted && s_reg[0x36] == 0x81);
    ma12070p_stop(); CHECK(off()); CHECK(ma12070p_start(44100) && !sounds() && s_rate == 44100);
    ma12070p_mute(false); CHECK(sounds());
    /* it says that it is hot, and plays on */
    s_reg[0x7C] = 0x10; CHECK(ma12070p_check() && sounds()); s_reg[0x7C] = 0; CHECK(ma12070p_check());
    ma12070p_stop(); CHECK(off());
    ma12070p_look(m, sizeof m); CHECK(!strcmp(m, "MA12070P off;"));
    /* its power goes while it plays */
    CHECK(ma12070p_start(48000)); s_power = false; CHECK(!ma12070p_check()); ma12070p_stop(); CHECK(off());
    puts("test_ma12070p OK");
    return 0;
}
