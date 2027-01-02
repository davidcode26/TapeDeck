#include "board/amp_pick.h"
#ifdef TD_AMP_MA12070P
#include "app/app_events.h"
#include "board/ma12070p.h"
#include <stdatomic.h>

static atomic_int s_want;                   /* bit 0: external. Each new pick is another number */
static _Atomic bool s_missing;
static int s_is = -1;                       /* the pick that is carried out; -1: none yet */
static bool s_on;                           /* the amplifier plays */

void amp_pick(bool external)
{
    const int was = s_want;
    if ((was & 1) == external && !s_missing) return;
    s_missing = false;
    s_want = ((was | 1) + 1) | external;
}
bool amp_external(void) { return s_want & 1; }
bool amp_missing(void) { return s_missing; }

static void missing(bool is)
{
    if (s_want == s_is && atomic_exchange(&s_missing, is) != is) td_post(TD_EVT_AMP, NULL, 0);
}

void amp_opened(void)
{
    ma12070p_stop();
    s_on = false;
    s_is = -1;
}

bool amp_write(int16_t *pcm, size_t bytes, uint32_t rate, void (*internal)(bool on))
{
    const int want = s_want;
    if (want != s_is) {
        s_is = want;
        if (want & 1) internal(false);      /* never both */
        else ma12070p_stop();
        s_on = (want & 1) && ma12070p_start(rate);
        if (!s_on) internal(true);
        missing((want & 1) && !s_on);
    }
    if (s_on) {
        if (ma12070p_write(pcm, bytes)) return true;
        s_on = false;
        internal(true);
        missing(true);
    }
    for (size_t i = 0; i < bytes / 4; i++) pcm[2 * i] = pcm[2 * i + 1] = (int16_t)((pcm[2 * i] + pcm[2 * i + 1]) / 2);
    return false;
}
#endif
