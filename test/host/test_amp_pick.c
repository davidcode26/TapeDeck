/* Which speaker the board's sound comes from (src/board/amp_pick.c): never both, and the internal one when the amplifier is silent */
#include "board/amp_pick.h"
#include "board/ma12070p.h"
#include "app/app_events.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static bool s_there, s_amp, s_internal;
static int s_starts, s_told;
bool ma12070p_start(uint32_t rate) { CHECK(rate == 48000 && !s_amp && !s_internal); s_starts++; return s_amp = s_there; }
void ma12070p_stop(void) { s_amp = false; }
bool ma12070p_write(const void *pcm, size_t n) { CHECK(s_amp && pcm && n == 16); if (!s_there) s_amp = false; return s_amp; }
esp_err_t td_post(td_event_id_t id, const void *d, size_t n) { CHECK(id == TD_EVT_AMP && !d && !n); s_told++; return ESP_OK; }
static void internal(bool on) { CHECK(!on || !s_amp); s_internal = on; }
static int16_t s_pcm[8];
static bool out(void)                       /* true: the amplifier has it, as it was; else it is mono */
{
    static const int16_t song[8] = { 100, 300, -32768, -32768, 32767, 32767, 0, -50 }, mono[8] = { 200, 200, -32768, -32768, 32767, 32767, -25, -25 };
    for (int i = 0; i < 8; i++) s_pcm[i] = song[i];
    const bool amp = amp_write(s_pcm, sizeof s_pcm, 48000, internal);
    for (int i = 0; i < 8; i++) CHECK(s_pcm[i] == (amp ? song : mono)[i]);
    CHECK(amp == s_amp && s_internal == !amp);
    return amp;
}
static void open_codec(void) { amp_opened(); s_internal = true; CHECK(!s_amp); }      /* opening it switches the internal one on */

int main(void)
{
    /* internal, at first and with the amplifier there: that isn't even asked */
    s_there = true; open_codec(); CHECK(!amp_external() && !out() && !out() && !s_starts && !s_told && !amp_missing());
    /* changed while it plays, there and back */
    amp_pick(true); CHECK(out() && out() && s_starts == 1 && amp_external());
    amp_pick(true); CHECK(out() && s_starts == 1);                          /* plays there already */
    amp_pick(false); CHECK(!out() && !s_amp && !s_told);
    /* closed and opened: as picked */
    amp_pick(true); amp_opened(); CHECK(!s_amp); open_codec(); CHECK(out() && s_starts == 2);
    /* it goes while it plays: the internal one at once, said once, not asked with every write */
    s_there = false; CHECK(!out() && !out() && amp_missing() && amp_external() && s_told == 1 && s_starts == 2);
    /* the next playing asks again; still nothing isn't said again */
    open_codec(); CHECK(!out() && s_starts == 3 && s_told == 1 && amp_missing());
    /* there again, and picked again */
    s_there = true; CHECK(!out()); amp_pick(true); CHECK(out() && !amp_missing() && s_starts == 4);
    /* or found by the next playing: that is said, for the volume and the name */
    s_there = false; CHECK(!out() && s_told == 2); s_there = true; open_codec(); CHECK(out() && !amp_missing() && s_told == 3);
    s_there = false; CHECK(!out()); amp_pick(false); CHECK(!amp_missing() && !out() && !amp_external());
    puts("test_amp_pick OK");
    return 0;
}
