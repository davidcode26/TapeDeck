#include "app/power_rule.h"

pr_do_t pr_next(pr_t *r, const pr_in_t *in, uint32_t now)
{
    if (!in->dark || !in->on_battery || (in->held && !in->waiting)) { r->quiet = false; return PR_AWAKE; }
    if (!r->quiet) { r->quiet = true; r->since = now; }
    const uint32_t t = now - r->since;
    if (in->waiting) return t >= PR_LET_GO_MS ? PR_LET_GO : PR_AWAKE;       /* whoever else holds it */
    if (t < PR_SETTLE_MS) return PR_AWAKE;
    return in->radio ? PR_RADIO_OFF : PR_SLEEP;
}

bool pr_on_battery(bool before, bool known, bool discharging, bool charging, bool dark)
{
    if (!known || charging) return false;
    return discharging || (dark && before);
}
