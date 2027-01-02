#include "board/ma12070p.h"
#ifdef TD_AMP_MA12070P
#include "esp_log.h"
#include <stdio.h>

static const char *TAG = "MA12070P";

#define R_CLEAR     0x2D                    /* bit 2, up and down again, forgets the errors */
#define R_FORMAT    0x35
#define R_FRAME     0x36
#define R_VOL       0x40                    /* whole dB down from +24 */
#define R_VOL_PART  0x41                    /* and quarters of one */
#define R_ERR_ALL   0x6D                    /* since they were last cleared */
#define R_ERR       0x7C                    /* now */
#define FORMAT_I2S  0x08                    /* I2S, and through the volume control */
#define FRAME_64    0x01                    /* 64 clocks a frame, taken over at the rising edge */
#define FRAME_MUTE  0x80
#define CLEAR_OFF   0x10                    /* the register's own value */
#define CLEAR_ON    0x14

static ma12070p_io_t s_io;
static bool s_on, s_muted;
static float s_db = -96;
static uint8_t s_err;

static bool set_volume(void)
{
    float db = (s_db > 0 ? 0 : s_db) + TD_AMP_MAX_DB;
    if (db > 0) db = 0;
    if (db < -144) db = -144;
    const int q = 24 * 4 + (int)(-db * 4 + 0.5f);
    return s_io.put(R_VOL, (uint8_t)(q / 4)) && s_io.put(R_VOL_PART, (uint8_t)(q % 4));
}

/* Both ways: the pin may not be wired */
static bool set_mute(bool on)
{
    s_io.unmute(!on);
    return s_io.put(R_FRAME, on ? FRAME_64 | FRAME_MUTE : FRAME_64);
}

static void say(uint8_t e)
{
    static const char *const what[] = { "flying capacitor", "too much current, a short at a speaker?", "no usable clock", "supply too low",
                                        "hot", "too hot, off", "short between its pins", "DC on a speaker, off" };
    if (!e) ESP_LOGI(TAG, "no errors any more");
    for (int i = 0; i < 8; i++) if (e >> i & 1) ESP_LOGW(TAG, "error: %s", what[i]);
}

void ma12070p_init(const ma12070p_io_t *io)
{
    s_io = *io;
    s_io.enable(false);
    s_io.unmute(false);
}

bool ma12070p_on(void) { return s_on; }

/* The order is the datasheet's ("Start-up procedure"): its clock first, then on, set up, and only then sound */
bool ma12070p_start(uint32_t rate)
{
    if (s_on) return true;
    if ((rate != 44100 && rate != 48000) || !s_io.clock(rate)) return false;
    s_io.wait(10);
    s_io.enable(true);
    s_io.wait(20);
    s_on = true;
    s_err = 0;
    const bool ok = set_mute(true) && s_io.put(R_FORMAT, FORMAT_I2S) && set_volume() &&
                    s_io.put(R_CLEAR, CLEAR_OFF) && s_io.put(R_CLEAR, CLEAR_ON) && s_io.put(R_CLEAR, CLEAR_OFF) &&
                    ma12070p_check() && (s_muted || set_mute(false));
    if (ok) { ESP_LOGI(TAG, "on, %u Hz, at most %d dB", (unsigned)rate, TD_AMP_MAX_DB); return true; }
    ESP_LOGW(TAG, "doesn't answer at 0x%02X: no power, or not wired", MA12070P_ADDR);
    ma12070p_stop();
    return false;
}

void ma12070p_stop(void)
{
    if (!s_on) return;
    s_on = false;
    set_mute(true);
    s_io.wait(10);
    s_io.enable(false);
    s_io.clock(0);
}

void ma12070p_volume(float db)
{
    s_db = db;
    if (s_on) set_volume();
}

void ma12070p_mute(bool on)
{
    s_muted = on;
    if (s_on) set_mute(on);
}

/* Over-current and heat end by themselves. What it does about DC on a speaker lasts until the next start: not undone here, the speaker
 * would get it again */
bool ma12070p_check(void)
{
    uint8_t e;
    if (!s_io.get(R_ERR, &e)) return false;
    if (e != s_err) say(e);
    s_err = e;
    return true;
}

void ma12070p_look(char *out, size_t n)
{
    static const uint8_t regs[] = { R_FORMAT, R_FRAME, R_VOL, R_VOL_PART, R_ERR, R_ERR_ALL };
    size_t at = (size_t)snprintf(out, n, "MA12070P %s;", s_on ? "on" : "off");
    for (size_t i = 0; s_on && i < sizeof regs && at + 7 < n; i++) {
        uint8_t v;
        if (s_io.get(regs[i], &v)) at += (size_t)snprintf(out + at, n - at, " %02X %02X", regs[i], v);
        else at += (size_t)snprintf(out + at, n - at, " %02X ??", regs[i]);
    }
}
#endif
