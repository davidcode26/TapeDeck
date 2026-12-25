#include "net/net_clock.h"
#include "netkit/net_hold.h"
#include "ui/ui.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stddef.h>

#define TRY_S   60
#define AGAIN_S (30 * 60)
#define GOOD_S  (24 * 60 * 60)

static esp_timer_handle_t s_timer;
static net_hold_t        *s_hold;           /* the timer's */
static atomic_bool        s_heard, s_now, s_none;

static void in(uint32_t ms) { esp_timer_stop(s_timer); esp_timer_start_once(s_timer, ms * 1000ull); }

static void on_net(bool available, void *arg)
{
    (void)arg;
    if (available) return;                  /* the time is asked for whenever there is a connection */
    s_none = true;
    in(1);
}

/* everything happens here, on the timer's task */
static void tick(void *arg)
{
    (void)arg;
    const bool heard = atomic_exchange(&s_heard, false), now = atomic_exchange(&s_now, false), none = atomic_exchange(&s_none, false);
    if (heard || (s_hold && (none || !now))) {              /* got it, can't have it, or the minute is over */
        net_release(s_hold);
        s_hold = NULL;
        in((heard ? GOOD_S : AGAIN_S) * 1000u);
    } else if (ui_is_dark()) in(AGAIN_S * 1000u);           /* it may be asleep */
    else {
        in(TRY_S * 1000u);
        if (!s_hold) s_hold = net_acquire(on_net, NULL);
    }
}

void net_clock_init(void)
{
    const esp_timer_create_args_t a = { .callback = tick, .name = "clock" };
    if (esp_timer_create(&a, &s_timer) != ESP_OK) { s_timer = NULL; return; }
    in(1);
}

void net_clock_now(void) { if (s_timer) { s_now = true; in(1); } }
void net_clock_heard(void) { if (s_timer) { s_heard = true; in(1); } }
