#include "netkit/net_brain.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define JOIN_MS  25000u                     /* with an address */
#define LEAVE_MS 2000u
#define SCAN_MS  15000u
#define LOOK_MS  1000u                      /* between scans while somebody looks: for whoever else needs the antenna */
#define OWN_MS   600000u                    /* its own network, with nobody on it */
#define STEADY   8                          /* dB: less isn't a change */

static void timer_at(net_brain_t *b, int64_t at) { b->timer = true; b->at = at; }

static int book_find(const net_book_t *k, const char *ssid)
{
    for (int i = 0; i < k->n; i++) if (!strcmp(k->s[i].ssid, ssid)) return i;
    return -1;
}

static void book_forget(net_book_t *k, int i)
{
    memmove(&k->s[i], &k->s[i + 1], (size_t)(k->n - i - 1) * sizeof k->s[0]);
    memset(&k->s[--k->n], 0, sizeof k->s[0]);
}

/* to the front; true: that changed something */
static bool book_put(net_book_t *k, const net_saved_t *s)
{
    if (k->n && !strcmp(k->s[0].ssid, s->ssid) && !strcmp(k->s[0].pass, s->pass) && k->s[0].hidden == s->hidden) return false;
    const net_saved_t copy = *s;
    const int i = book_find(k, s->ssid);
    if (i >= 0) book_forget(k, i);
    else if (k->n == NET_SAVED) book_forget(k, NET_SAVED - 1);
    memmove(&k->s[1], &k->s[0], k->n * sizeof k->s[0]);
    k->s[0] = copy;
    k->n++;
    return true;
}

bool net_pass_ok(const char *p)
{
    const size_t l = strlen(p);
    if (l == 64) { for (; *p; p++) if (!isxdigit((unsigned char)*p)) return false; return true; }
    return l >= 8 && l <= 63;
}

bool net_book_ok(const net_book_t *k)
{
    if (k->n > NET_SAVED) return false;
    for (int i = 0; i < k->n; i++) {
        const net_saved_t *s = &k->s[i];
        if (!s->ssid[0] || !memchr(s->ssid, 0, sizeof s->ssid) || !memchr(s->pass, 0, sizeof s->pass)) return false;
        if (s->pass[0] && !net_pass_ok(s->pass)) return false;
    }
    return true;
}

static bool any(const net_brain_t *b) { return b->book.n || b->group.ssid[0]; }
bool nb_wants(const net_brain_t *b) { return !b->wire && !b->broken && (b->own || (b->on && (b->look || b->has_next || b->now_new || (b->need && (any(b) || b->spare.ssid[0]))))); }

/* whoever changes one of these gives a driver that wouldn't start another chance */
void nb_on(net_brain_t *b, bool on)
{
    b->on = on;
    b->broken = false;
    b->trouble = NET_FINE;
    if (!on) b->has_next = b->now_new = b->own = false;
}
void nb_group(net_brain_t *b, const net_saved_t *s)
{
    if (s ? !strcmp(s->ssid, b->group.ssid) : !b->group.ssid[0]) return;
    if ((b->phase == NP_JOINING || b->phase == NP_ONLINE) && b->group.ssid[0] && !strcmp(b->now.ssid, b->group.ssid) && book_find(&b->book, b->now.ssid) < 0) b->drop = true;
    b->own = false;
    if (s) b->group = *s; else memset(&b->group, 0, sizeof b->group);
}
void nb_spare(net_brain_t *b, const net_saved_t *s)
{
    if (s) b->spare = *s; else memset(&b->spare, 0, sizeof b->spare);
    if (!s && b->alone) b->own = b->alone = false;
}
void nb_own(net_brain_t *b, bool own)
{
    b->alone = false;
    b->kept = false;
    own = own && b->on && b->group.ssid[0] && !b->wire;
    if (own && !b->own) { b->broken = false; b->trouble = NET_FINE; b->has_next = b->now_new = false; }
    b->own = own;
}
void nb_own_stays(net_brain_t *b, bool stays) { b->kept = stays && b->own; }
void nb_wire(net_brain_t *b, bool in, bool address)
{
    if (!b->wire != !in) { b->own = b->alone = b->broken = false; b->trouble = NET_FINE; }     /* out: it starts afresh, and looks at once */
    b->wire = !in ? NW_OUT : address ? NW_ADDRESS : NW_IN;
}
void nb_guests(net_brain_t *b, uint8_t n) { b->guests = n; b->timer = false; }
void nb_need(net_brain_t *b, bool need, bool look)
{
    if ((need && !b->need) || (look && !b->look)) b->broken = false;
    if (look && !b->look) b->want_scan = true;
    b->need = need;
    b->look = look;
}

/* look, and join a saved one without waiting */
static void at_once(net_brain_t *b) { b->want_scan = true; b->rounds = 0; b->again = 0; }

bool nb_join(net_brain_t *b, const char *ssid, const char *pass, bool hidden)
{
    if (!ssid[0] || strlen(ssid) >= NET_SSID || (pass[0] && !net_pass_ok(pass))) return false;
    const int i = book_find(&b->book, ssid);
    if (i >= 0 && !pass[0]) b->next = b->book.s[i];
    else {
        memset(&b->next, 0, sizeof b->next);
        snprintf(b->next.ssid, sizeof b->next.ssid, "%s", ssid);
        snprintf(b->next.pass, sizeof b->next.pass, "%s", pass);
        b->next.hidden = hidden;
    }
    b->has_next = true;
    b->own = b->alone = false;
    b->trouble = NET_FINE;
    return true;
}

void nb_forget(net_brain_t *b, const char *ssid)
{
    if (!strcmp(b->trouble_with, ssid)) b->trouble = NET_FINE;
    if (b->has_next && !strcmp(b->next.ssid, ssid)) b->has_next = false;
    if ((b->phase == NP_JOINING || b->phase == NP_ONLINE) && !strcmp(b->now.ssid, ssid)) b->drop = true;
    const int i = book_find(&b->book, ssid);
    if (i < 0) return;
    book_forget(&b->book, i);
    b->tried = (b->tried & ((1u << i) - 1)) | (b->tried >> (i + 1) << i);
    b->save = true;
}

void nb_scanned(net_brain_t *b, const net_t *seen, int n)
{
    if (!b->scanning) return;
    b->scanning = false;
    if (b->phase == NP_IDLE || b->phase == NP_ONLINE) b->timer = false;
    if (n >= 0) {
        const int n_was = b->look ? b->n_air : 0;
        uint8_t missed[NET_AIR];
        memcpy(b->was, b->air, sizeof b->was);
        memcpy(missed, b->missed, sizeof missed);
        memset(b->missed, 0, sizeof b->missed);
        b->n_air = 0;
        for (int i = 0; i < n; i++) {
            if (!seen[i].ssid[0]) continue;                             /* a hidden one */
            int k = 0;
            while (k < b->n_air && strcmp(b->air[k].ssid, seen[i].ssid)) k++;
            if (k < b->n_air) {                                         /* the next access point of the same network */
                if (seen[i].rssi > b->air[k].rssi) { b->air[k].rssi = seen[i].rssi; b->air[k].chan = seen[i].chan; }
                if (b->air[k].lock != NET_LOCKED && seen[i].lock != NET_OPEN) b->air[k].lock = seen[i].lock;
            } else if (k < NET_AIR) b->air[b->n_air++] = seen[i];
        }
        /* a list somebody is reading keeps still: one scan misses some, and no two measure the same */
        for (int i = 0; i < n_was; i++) {
            int k = 0;
            while (k < b->n_air && strcmp(b->air[k].ssid, b->was[i].ssid)) k++;
            if (k < b->n_air) {
                const int d = b->air[k].rssi - b->was[i].rssi;
                if (d > -STEADY && d < STEADY) { b->air[k].rssi = b->was[i].rssi; b->air[k].chan = b->was[i].chan; }
            } else if (k < NET_AIR && missed[i] < 2) { b->air[k] = b->was[i]; b->missed[k] = missed[i] + 1; b->n_air++; }
        }
    }
    if (b->phase == NP_IDLE) b->round = true;
}

static void failed(net_brain_t *b, net_trouble_t why)
{
    /* what went wrong with the one just asked for is not covered up by trouble with the others */
    if (b->now_new || !b->trouble) {
        b->trouble = why;
        snprintf(b->trouble_with, sizeof b->trouble_with, "%s", b->now.ssid);
    }
    if (b->now_new) at_once(b);                                         /* back to those that are saved */
    else b->round = true;
    b->now_new = false;
}

void nb_lost(net_brain_t *b, net_trouble_t why)
{
    switch (b->phase) {
    case NP_IDLE:
    case NP_OWN:     return;
    case NP_LEAVING: break;
    case NP_JOINING: if (b->drop) at_once(b); else failed(b, why); break;
    case NP_ONLINE:  at_once(b); break;                         /* out of range, or the router restarts */
    }
    b->drop = false;
    b->phase = NP_IDLE;
    b->timer = false;
}

void nb_address(net_brain_t *b)
{
    if (b->phase != NP_JOINING) return;
    b->phase = NP_ONLINE;
    b->timer = false;
    b->round = false;
    b->rounds = 0;
    if (b->now_new || !strcmp(b->trouble_with, b->now.ssid)) b->trouble = NET_FINE;
    b->now_new = false;
    if (!b->drop && strcmp(b->now.ssid, b->group.ssid) && book_put(&b->book, &b->now)) b->save = true;
}

void nb_broken(net_brain_t *b)
{
    b->up = b->own = b->alone = false;
    b->phase = NP_IDLE;
    b->broken = true;
    b->trouble = NET_NO_MEMORY;
    b->trouble_with[0] = 0;
}

/* the strongest saved one in range that hasn't been tried; then those that don't show themselves */
static int pick(const net_brain_t *b)
{
    int best = -1, level = -1000;
    for (int i = 0; i < b->book.n; i++) {
        const net_saved_t *s = &b->book.s[i];
        if (b->tried & 1u << i) continue;
        for (int k = 0; k < b->n_air; k++) {
            const net_t *a = &b->air[k];
            /* an open network by the name of one with a password is somebody else's */
            if (strcmp(a->ssid, s->ssid) || a->lock != (s->pass[0] ? NET_LOCKED : NET_OPEN)) continue;
            if (a->rssi > level) { best = i; level = a->rssi; }
        }
    }
    if (best >= 0) return best;
    if (b->group.ssid[0] && !b->tried_group)
        for (int k = 0; k < b->n_air; k++) if (!strcmp(b->air[k].ssid, b->group.ssid) && b->air[k].lock == NET_LOCKED) return NET_SAVED;
    for (int i = 0; i < b->book.n; i++) if (b->book.s[i].hidden && !(b->tried & 1u << i)) return i;
    return -1;
}

static uint32_t pause_ms(uint8_t rounds)
{
    static const uint16_t s[] = { 5, 15, 30, 60, 120, 300 };
    return s[rounds < 6 ? rounds : 5] * 1000u;
}

static net_act_t leave(net_brain_t *b, int64_t now)
{
    if (b->drop) at_once(b);
    b->drop = false;
    b->phase = NP_LEAVING;
    timer_at(b, now + LEAVE_MS);
    return NA_LEAVE;
}

static net_act_t join(net_brain_t *b, const net_saved_t *s, bool asked, int64_t now)
{
    b->now = *s;
    b->now_new = asked;
    b->drop = false;
    b->phase = NP_JOINING;
    timer_at(b, now + JOIN_MS);
    return NA_JOIN;
}

static net_act_t scan(net_brain_t *b, int64_t now)
{
    b->want_scan = false;
    b->scanning = true;
    timer_at(b, now + SCAN_MS);
    return NA_SCAN;
}

net_act_t nb_next(net_brain_t *b, int64_t now)
{
    if (b->up && b->phase == NP_OWN && !b->guests) {
        if (!b->timer || (b->kept && now >= b->at)) timer_at(b, now + OWN_MS);
        else if (now >= b->at) b->own = b->alone = false;       /* the spare one: it looks for the saved ones again, and comes back if none is there */
    }
    if (!nb_wants(b) || (b->up && b->own != (b->phase == NP_OWN))) {
        if (!b->up) return NA_NONE;
        b->up = b->scanning = b->timer = b->round = b->drop = false;
        b->phase = NP_IDLE;
        return NA_STOP;
    }
    if (!b->up) {
        b->up = true;
        if (b->own) {
            b->phase = NP_OWN;
            b->now = b->alone ? b->spare : b->group;
            b->now_new = false;
            b->guests = 0;
            timer_at(b, now + OWN_MS);
            return NA_START_OWN;
        }
        b->phase = NP_IDLE;
        at_once(b);
        b->trouble = NET_FINE;
        return NA_START;
    }
    if (b->phase == NP_OWN) return NA_NONE;
    const bool due = b->timer && now >= b->at;
    if (due) b->timer = false;

    switch (b->phase) {
    case NP_ONLINE:
        if (due && b->scanning) nb_scanned(b, NULL, -1);
        else if (due) b->want_scan = b->look;
        if (b->has_next && !strcmp(b->next.ssid, b->now.ssid) && !strcmp(b->next.pass, b->now.pass)) b->has_next = false;
        if (b->has_next || b->drop) return leave(b, now);
        if (b->scanning) return NA_NONE;
        if (b->want_scan) return scan(b, now);
        if (b->look && !b->timer) timer_at(b, now + LOOK_MS);
        return NA_NONE;
    case NP_JOINING:
        if (due) failed(b, NET_NO_ADDRESS);
        return due || b->has_next || b->drop ? leave(b, now) : NA_NONE;
    case NP_LEAVING:
        if (!due) return NA_NONE;
        b->phase = NP_IDLE;
        break;
    case NP_OWN: break;
    case NP_IDLE:
        if (due && b->scanning) nb_scanned(b, NULL, -1);
        else if (due) b->want_scan = true;                              /* time to look again */
        break;
    }

    if (b->scanning) { if (!b->timer) timer_at(b, now + SCAN_MS); return NA_NONE; }
    if (b->has_next) { b->has_next = false; return join(b, &b->next, true, now); }
    if (b->want_scan) { b->tried = 0; b->tried_group = false; b->round = false; return scan(b, now); }
    if (b->round && now >= b->again) {
        const int i = pick(b);
        if (i == NET_SAVED) { b->tried_group = true; return join(b, &b->group, false, now); }
        if (i >= 0) { b->tried |= 1u << i; return join(b, &b->book.s[i], false, now); }
        if (b->tried || b->tried_group || !b->look) { b->again = now + pause_ms(b->rounds); if (b->rounds < 5) b->rounds++; }
        /* looked, and nothing to join: its own network, so that somebody can get to it and say which one */
        if (b->spare.ssid[0] && b->need && !b->look) { b->own = b->alone = true; b->round = false; return nb_next(b, now); }
    }
    b->round = false;
    if (!b->timer && b->look) timer_at(b, now + LOOK_MS);
    else if (!b->timer && any(b)) timer_at(b, b->again);
    return NA_NONE;
}

int64_t nb_wait_ms(const net_brain_t *b, int64_t now)
{
    if (!b->timer) return INT64_MAX;
    return b->at > now ? b->at - now : 0;
}

net_state_t nb_state(const net_brain_t *b)
{
    if (b->wire) return b->wire == NW_ADDRESS ? NET_ONLINE : NET_LOOKING;
    if (b->phase == NP_OWN) return NET_ONLINE;
    if (b->own) return NET_JOINING;
    if (!b->on) return NET_OFF;
    if (b->has_next || b->phase == NP_JOINING) return NET_JOINING;
    if (b->phase == NP_ONLINE) return NET_ONLINE;
    if (!b->up && !nb_wants(b)) return NET_IDLE;
    return b->scanning || b->want_scan || b->round ? NET_LOOKING : NET_IDLE;
}

bool nb_asked(const net_brain_t *b, const char **ssid)
{
    *ssid = b->has_next ? b->next.ssid : b->now.ssid;
    return b->has_next || (b->phase == NP_JOINING && b->now_new);
}

int nb_list(const net_brain_t *b, net_t out[NET_LIST])
{
    int n = 0;
    for (int pass = 0; pass < 2; pass++) {
        const int from = n;
        for (int i = 0; i < b->n_air; i++) {
            net_t t = b->air[i];
            t.saved = book_find(&b->book, t.ssid) >= 0;
            t.near = true;
            if (t.saved != !pass) continue;
            int k = n++;
            for (; k > from && out[k - 1].rssi < t.rssi; k--) out[k] = out[k - 1];
            out[k] = t;
        }
    }
    for (int i = 0; i < b->book.n; i++) {
        int k = 0;
        while (k < b->n_air && strcmp(b->air[k].ssid, b->book.s[i].ssid)) k++;
        if (k < b->n_air) continue;
        net_t t = { .rssi = -127, .lock = b->book.s[i].pass[0] ? NET_LOCKED : NET_OPEN, .saved = true };
        memcpy(t.ssid, b->book.s[i].ssid, sizeof t.ssid);
        out[n++] = t;
    }
    return n;
}
