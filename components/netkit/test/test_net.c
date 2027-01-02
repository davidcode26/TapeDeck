/* Wi-Fi without a radio: a pretend driver that does what net_brain says and the handles from several tasks. */
#include "netkit/net_brain.h"
#include "netkit/net_hold.h"
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

typedef struct { net_t t; const char *pass; bool hidden, mute; } ap_t;       /* mute: gives no address */
static ap_t  air[8];
static int   n_air;
static bool  own; static int owns;
static bool  up, scanning, joining, joined;
static int64_t now, scan_done, join_done;
static int   starts, scans, joins;
static char  with[NET_SSID];

static net_trouble_t reach(const net_saved_t *s)
{
    for (int i = 0; i < n_air; i++) if (!strcmp(air[i].t.ssid, s->ssid)) return strcmp(air[i].pass, s->pass) ? NET_WRONG_PASSWORD : air[i].mute ? NET_NO_ADDRESS : NET_FINE;
    return NET_NOT_FOUND;
}

static void act(net_brain_t *b)
{
    for (int guard = 0;; guard++) {
        CHECK(guard < 20);
        const net_act_t a = nb_next(b, now);
        if (a == NA_NONE) break;
        switch (a) {
        case NA_START: CHECK(!up); up = true; starts++; break;
        case NA_START_OWN: CHECK(!up && b->own && !strcmp(b->now.ssid, b->alone ? "Tape Deck" : "Tape Deck 1234")); up = own = true; owns++; break;
        case NA_STOP:  CHECK(up); own = up = scanning = joining = joined = false; break;
        case NA_SCAN:  CHECK(up && !own && !scanning && !joining); scanning = true; scan_done = now + 3000; scans++; break;
        case NA_JOIN:  CHECK(up && !own && !scanning && !joining && !joined); joining = true; join_done = now + 4000; joins++; snprintf(with, sizeof with, "%s", b->now.ssid); break;
        case NA_LEAVE: CHECK(up); if (joining || joined) { joining = joined = false; nb_lost(b, NET_FAILED); } break;
        default: CHECK(0);
        }
    }
    CHECK(up == b->up && up == nb_wants(b));
    CHECK(net_book_ok(&b->book));
}

/* second by second, as the task would: it isn't called before it asked to be, unless something happens */
static void run(net_brain_t *b, int64_t sec)
{
    act(b);
    for (const int64_t end = now + sec * 1000; now < end;) {
        int64_t w = nb_wait_ms(b, now);
        CHECK(w >= 0);
        int64_t next = w > end - now ? end : now + w;
        if (scanning && scan_done < next) next = scan_done;
        if (joining && join_done < next) next = join_done;
        now = next > now ? next : now;
        if (scanning && now >= scan_done) {
            net_t seen[8]; int n = 0;
            for (int i = 0; i < n_air; i++) { seen[n] = air[i].t; if (air[i].hidden) seen[n].ssid[0] = 0; n++; }
            scanning = false;
            nb_scanned(b, seen, n);
        } else if (joining && now >= join_done) {
            const net_trouble_t t = reach(&b->now);
            if (t == NET_NO_ADDRESS) join_done = INT64_MAX;
            else if (t) { joining = false; nb_lost(b, t); }
            else { joining = false; joined = true; nb_address(b); }
        }
        act(b);
    }
}

static void ap(const char *ssid, int rssi, net_lock_t l, const char *pass)
{
    ap_t *a = &air[n_air++];
    memset(a, 0, sizeof *a);
    snprintf(a->t.ssid, sizeof a->t.ssid, "%s", ssid);
    a->t.rssi = (int8_t)rssi; a->t.chan = (uint8_t)(1 + -rssi % 13); a->t.lock = l; a->pass = pass;
}
static ap_t *find(const char *s) { for (int i = 0; i < n_air; i++) if (!strcmp(air[i].t.ssid, s)) return &air[i]; return NULL; }

/* ---- the cable ---- */
static void wired(void)
{
    static net_brain_t b;
    memset(&b, 0, sizeof b);
    n_air = starts = owns = joins = 0;
    up = own = joined = joining = scanning = false;
    ap("Home", -50, NET_LOCKED, "passpass");
    /* in from the start: the radio never comes on, whoever needs a network, and whether or not the cable leads to one */
    nb_wire(&b, true, false); nb_on(&b, true); nb_need(&b, true, false); nb_join(&b, "Home", "passpass", false);
    run(&b, 5000); CHECK(!starts && nb_state(&b) == NET_LOOKING);
    nb_wire(&b, true, true); run(&b, 5000); CHECK(!starts && nb_state(&b) == NET_ONLINE);
    nb_need(&b, true, true); run(&b, 60); CHECK(!starts);               /* nor for the list of networks */
    nb_need(&b, true, false); nb_wire(&b, true, false); run(&b, 60); CHECK(!starts && nb_state(&b) == NET_LOOKING);      /* the address went */
    /* out: Wi-Fi at once, and the network that was asked for meanwhile. In: off at once, address or not */
    nb_wire(&b, false, false); run(&b, 8); CHECK(joined && nb_state(&b) == NET_ONLINE && b.book.n == 1);
    nb_wire(&b, true, false); act(&b); CHECK(!up && nb_state(&b) == NET_LOOKING);
    nb_wire(&b, false, false); act(&b); CHECK(up); run(&b, 8); CHECK(joined && !strcmp(with, "Home"));
    for (int i = 0; i < 12; i++) { nb_wire(&b, true, i & 1); run(&b, i); CHECK(!up); nb_wire(&b, false, false); run(&b, i); CHECK(up); }        /* in the middle of a scan, of joining */
    /* switched off it stays off, cable or not; the cable works all the same */
    nb_on(&b, false); act(&b); CHECK(!up && nb_state(&b) == NET_OFF);
    nb_wire(&b, true, true); run(&b, 60); CHECK(!up && nb_state(&b) == NET_ONLINE);
    nb_wire(&b, false, false); run(&b, 60); CHECK(!up && nb_state(&b) == NET_OFF);
    /* its own network goes, too, and isn't made while the cable is in */
    static const net_saved_t spare = { .ssid = "Tape Deck" }, group = { .ssid = "Tape Deck 1234", .pass = "abcd-efgh-ijkm" };
    nb_on(&b, true); nb_forget(&b, "Home"); nb_spare(&b, &spare); nb_group(&b, &group); n_air = 0;
    run(&b, 60); CHECK(own && b.alone);
    nb_wire(&b, true, true); act(&b); CHECK(!up && !b.own && nb_state(&b) == NET_ONLINE);
    nb_own(&b, true); run(&b, 60); CHECK(!up && !b.own);
    nb_wire(&b, false, false); run(&b, 60); CHECK(own && b.alone);      /* still no other: its own again */
    nb_own(&b, true); run(&b, 1); CHECK(own && !b.alone); nb_wire(&b, true, false); act(&b); CHECK(!up);
    /* a driver that wouldn't start gets another chance */
    nb_wire(&b, false, false); nb_broken(&b); up = own = false; nb_wire(&b, true, false); act(&b); nb_wire(&b, false, false); act(&b); CHECK(up);
}

/* ---- the handles ---- */
static atomic_int poked;
void net_holds_changed(void) { poked++; }
static char said[200];
static net_hold_t *s_self;
static void say(bool a, void *arg) { char *c = arg; size_t l = strlen(said); said[l] = a ? *c : (char)(*c + 32); said[l + 1] = 0; }
static void once(bool a, void *arg) { say(a, arg); net_release(s_self); s_self = NULL; }

static atomic_bool stop;
static void *teller(void *arg) { (void)arg; for (unsigned i = 0; !stop; i++) net_tell(net_wanted(), (net_avail_t)(i % 3)); return NULL; }
static void touch(bool a, void *arg) { (void)a; int *n = arg; CHECK(*n >= 0); ++*n; }
static void *holder(void *arg)              /* its number is gone as soon as it has let go: no call may come after that */
{
    (void)arg;
    for (int i = 0; i < 20000; i++) {
        int *n = calloc(1, sizeof *n);
        net_hold_t *h = net_acquire(touch, n);
        if (h && i % 8 == 0) sched_yield();
        net_release(h);
        *n = -1;
        free(n);
    }
    return NULL;
}

static void holds(void)
{
    net_wanted_t w = net_wanted();
    CHECK(!w.need && !w.look);
    net_hold_t *a = net_acquire(say, "A"), *l = net_acquire_list(say, "L");
    CHECK(poked == 2);
    w = net_wanted(); CHECK(w.need && w.look);
    net_tell(w, NET_PERHAPS); CHECK(!said[0]);
    net_hold_t *late = net_acquire(say, "Z");
    net_tell(w, NET_NO); CHECK(!strcmp(said, "al"));                    /* the one who came later isn't given up on */
    net_tell(net_wanted(), NET_PERHAPS); net_tell(net_wanted(), NET_YES); net_tell(net_wanted(), NET_YES); CHECK(!strcmp(said, "alALZ"));
    net_release(l); net_tell(net_wanted(), NET_PERHAPS); net_tell(net_wanted(), NET_NO); CHECK(!strcmp(said, "alALZaz") && !net_wanted().look);
    said[0] = 0; s_self = net_acquire(once, "S"); net_tell(net_wanted(), NET_YES); net_tell(net_wanted(), NET_NO); CHECK(!strcmp(said, "SAZaz") || !strcmp(said, "ASZaz"));
    net_release(a); net_release(late); net_release(NULL); CHECK(!net_wanted().need);
    net_hold_t *all[NET_HOLDS];
    for (int i = 0; i < NET_HOLDS; i++) CHECK((all[i] = net_acquire(NULL, NULL)));
    CHECK(!net_acquire(NULL, NULL)); net_tell(net_wanted(), NET_YES);
    for (int i = 0; i < NET_HOLDS; i++) net_release(all[i]);
    pthread_t t, h[4];
    pthread_create(&t, NULL, teller, NULL);
    for (int i = 0; i < 4; i++) pthread_create(&h[i], NULL, holder, NULL);
    for (int i = 0; i < 4; i++) pthread_join(h[i], NULL);
    stop = true; pthread_join(t, NULL);
    CHECK(!net_wanted().need);
}

/* the network that a deck of the group makes */
static const net_saved_t OWN = { .ssid = "Tape Deck 1234", .pass = "abcd-efgh-ijkm" };
static void own_net(void)
{
    static net_brain_t b;
    const char *ssid;
    memset(&b, 0, sizeof b);
    n_air = owns = joins = 0;
    up = own = joined = joining = scanning = false;
    nb_on(&b, true);
    nb_own(&b, true); act(&b); CHECK(!up);                                     /* in no group: it has no name for one */
    nb_group(&b, &OWN); act(&b); CHECK(!up);
    /* makes it, whoever needs a network or not, and it goes off by itself after ten minutes; not while somebody is on it */
    nb_own(&b, true); run(&b, 1); CHECK(own && nb_state(&b) == NET_ONLINE && (nb_asked(&b, &ssid), !strcmp(ssid, OWN.ssid)));
    run(&b, 598); CHECK(own); run(&b, 3); CHECK(!up && !b.own && nb_state(&b) == NET_IDLE);
    nb_own(&b, true); run(&b, 300); nb_guests(&b, 1); run(&b, 5000); CHECK(own); nb_guests(&b, 0); run(&b, 595); CHECK(own); run(&b, 10); CHECK(!up);
    /* from a usual network and back to it, which isn't forgotten; the group's isn't saved */
    ap("Home", -50, NET_LOCKED, "passpass");
    nb_join(&b, "Home", "passpass", false); nb_need(&b, true, false); run(&b, 20); CHECK(joined && b.book.n == 1);
    nb_own(&b, true); run(&b, 2); CHECK(own && !joined); nb_own(&b, false); run(&b, 20); CHECK(!own && joined && !strcmp(with, "Home"));
    nb_own(&b, true); run(&b, 2); nb_join(&b, "Home", "", false); run(&b, 20); CHECK(!own && joined);       /* the user wants another one */
    /* another deck's: joined where there is no saved one, and left with the group */
    n_air = 0; joined = false; nb_lost(&b, NET_FAILED); ap("Tape Deck 1234", -60, NET_LOCKED, "abcd-efgh-ijkm"); run(&b, 60);
    CHECK(joined && !strcmp(with, OWN.ssid) && b.book.n == 1 && !strcmp(b.book.s[0].ssid, "Home"));
    ap("Home", -80, NET_LOCKED, "passpass"); joined = false; nb_lost(&b, NET_FAILED); run(&b, 60); CHECK(joined && !strcmp(with, "Home"));      /* the usual one first */
    n_air = 0; joined = false; nb_lost(&b, NET_FAILED); ap("Tape Deck 1234", -60, NET_LOCKED, "abcd-efgh-ijkm"); run(&b, 60); CHECK(joined);
    nb_group(&b, NULL); run(&b, 60); CHECK(!joined && nb_state(&b) != NET_ONLINE);
    /* switched off altogether: then none can be made */
    nb_group(&b, &OWN); nb_own(&b, true); run(&b, 2); CHECK(own); nb_on(&b, false); run(&b, 2); CHECK(!up);
    nb_own(&b, true); run(&b, 2); CHECK(!up && nb_state(&b) == NET_OFF);
    /* on again, and nobody on it: over after ten minutes, unless it is to stay */
    nb_on(&b, true); nb_need(&b, false, false); nb_own(&b, true); run(&b, 2); CHECK(own && nb_state(&b) == NET_ONLINE); run(&b, 700); CHECK(!up);
    const int made = owns; nb_own(&b, true); nb_own_stays(&b, true); run(&b, 3000); CHECK(own && owns == made + 1);
    nb_own_stays(&b, false); run(&b, 700); CHECK(!up); nb_own(&b, true); nb_own_stays(&b, true); nb_own(&b, false); run(&b, 2); CHECK(!up);
    CHECK(owns == 7);
    n_air = 0;
}

/* the network a deck without a screen makes when it can join none */
static void spare_net(void)
{
    static net_brain_t b;
    const char *ssid;
    memset(&b, 0, sizeof b);
    n_air = owns = joins = 0;
    up = own = joined = joining = scanning = false;
    nb_on(&b, true);
    nb_spare(&b, &(net_saved_t){ .ssid = "Tape Deck" });
    run(&b, 60); CHECK(!up);                                                   /* nobody needs a network: none is made */
    /* none saved, somebody needs one: it looks once, then makes its own, an open one */
    nb_need(&b, true, false); run(&b, 30);
    CHECK(own && b.alone && !b.now.pass[0] && nb_state(&b) == NET_ONLINE && (nb_asked(&b, &ssid), !strcmp(ssid, "Tape Deck")));
    /* with somebody on it, it stays; ten minutes after the last has left it looks again, and comes back */
    nb_guests(&b, 1); run(&b, 3000); CHECK(own); nb_guests(&b, 0);
    const int before = owns; run(&b, 700); CHECK(own && owns == before + 1);
    /* a network named over it is joined, and saved; the deck's own is over */
    ap("Home", -50, NET_LOCKED, "passpass");
    nb_join(&b, "Home", "passpass", true); run(&b, 30); CHECK(!own && joined && !strcmp(with, "Home") && b.book.n == 1);
    /* that one gone: its own again; back, and the ten minutes over: joined again */
    n_air = 0; joined = false; nb_lost(&b, NET_FAILED); run(&b, 60); CHECK(own && !joined);
    ap("Home", -50, NET_LOCKED, "passpass"); run(&b, 700); CHECK(!own && joined);
    /* a wrong password: back to its own, and nothing is saved */
    memset(&b, 0, sizeof b); up = own = joined = joining = scanning = false;
    nb_on(&b, true); nb_spare(&b, &(net_saved_t){ .ssid = "Tape Deck" }); nb_need(&b, true, false); run(&b, 30); CHECK(own);
    nb_join(&b, "Home", "wrongwrong", true); run(&b, 120); CHECK(own && !joined && !b.book.n);
    /* no spare any more: it stops */
    nb_spare(&b, NULL); run(&b, 5); CHECK(!up);
    n_air = 0;
}

int main(void)
{
    CHECK(!net_pass_ok("1234567") && net_pass_ok("12345678") && !net_pass_ok("") );
    char p[70]; memset(p, 'a', 64); p[64] = 0; CHECK(net_pass_ok(p)); p[5] = 'z'; CHECK(!net_pass_ok(p)); p[63] = 0; CHECK(net_pass_ok(p)); p[63] = 'a'; p[64] = 'a'; p[65] = 0; CHECK(!net_pass_ok(p));

    static net_brain_t b;
    ap("Home", -60, NET_LOCKED, "homehome"); ap("Home", -40, NET_LOCKED, "homehome"); ap("Cafe", -50, NET_OPEN, ""); ap("Office", -70, NET_CANT, "x");
    /* switched off, whatever is asked: silence */
    nb_need(&b, true, true); run(&b, 100); CHECK(!starts && nb_wait_ms(&b, now) == INT64_MAX);
    /* on, with the page open: the list, each name once, nothing joined */
    nb_on(&b, true); run(&b, 10);
    net_t l[NET_LIST];
    CHECK(starts == 1 && !joins && nb_list(&b, l) == 3 && !strcmp(l[0].ssid, "Home") && l[0].rssi == -40 && l[0].chan == 2 && !strcmp(l[1].ssid, "Cafe") && l[2].lock == NET_CANT);
    /* it scans for as long as the page is open, with a moment between; one missed scan or a little less signal changes nothing */
    scans = 0; run(&b, 40); CHECK(scans == 10 && !joins && starts == 1);
    air[2].t.rssi = -53; n_air = 3; run(&b, 5); CHECK(nb_list(&b, l) == 3 && l[1].rssi == -50 && l[2].lock == NET_CANT); run(&b, 12); CHECK(nb_list(&b, l) == 2);
    n_air = 4; air[2].t.rssi = -30; run(&b, 5); CHECK(!strcmp(l[0].ssid, "Home") && nb_list(&b, l) == 3 && !strcmp(l[0].ssid, "Cafe")); air[2].t.rssi = -50;
    /* a wrong password isn't saved, the right one is */
    CHECK(!nb_join(&b, "Home", "short", false) && nb_join(&b, "Home", "wrongwrong", false)); run(&b, 20);
    CHECK(b.trouble == NET_WRONG_PASSWORD && !strcmp(b.trouble_with, "Home") && !b.book.n && (nb_state(&b) == NET_IDLE || nb_state(&b) == NET_LOOKING));
    nb_join(&b, "Home", "homehome", false); CHECK(b.trouble == NET_FINE); run(&b, 10);
    CHECK(joined && b.save && b.book.n == 1 && nb_state(&b) == NET_ONLINE && b.trouble == NET_FINE);
    scans = 0; run(&b, 40); CHECK(joined && scans == 10); nb_need(&b, true, false); run(&b, 5); scans = 0; run(&b, 3600); CHECK(joined && !scans); nb_need(&b, true, true);
    b.save = false;
    /* a second; the trouble with a third doesn't disturb, and it goes back to a saved one */
    nb_join(&b, "Cafe", "", false); run(&b, 10); CHECK(joined && !strcmp(with, "Cafe") && b.book.n == 2 && b.save);
    nb_join(&b, "Gone", "gonegone", false); run(&b, 30);
    CHECK(joined && !strcmp(with, "Home") && b.trouble == NET_NOT_FOUND && !strcmp(b.trouble_with, "Gone") && b.book.n == 2);
    /* the page closes: off, and nothing to come back for */
    nb_need(&b, false, false); run(&b, 1); CHECK(!up); starts = 0; run(&b, 86400); CHECK(!starts && nb_wait_ms(&b, now) == INT64_MAX);
    /* the strongest saved one; the next if it won't; none if someone else's open one has its name */
    find("Home")->pass = "changed1"; air[1].pass = "changed1"; nb_need(&b, true, false); joins = 0; run(&b, 20);
    CHECK(joined && !strcmp(with, "Cafe") && joins == 2 && b.trouble == NET_WRONG_PASSWORD);
    find("Cafe")->t.lock = NET_LOCKED; air[0].t.lock = air[1].t.lock = NET_OPEN; joins = 0; joined = false; nb_lost(&b, NET_FAILED); run(&b, 60); CHECK(!joins && up);
    find("Cafe")->t.lock = NET_OPEN; run(&b, 130); CHECK(joined);
    air[0].t.lock = air[1].t.lock = NET_LOCKED; air[0].pass = air[1].pass = "homehome";
    /* asked for, and the page closed at once: still joined and saved, and then off */
    nb_need(&b, false, false); run(&b, 1); CHECK(!up);
    ap("Phone", -30, NET_LOCKED, "hotspot1"); nb_need(&b, true, true); run(&b, 1); nb_join(&b, "Phone", "hotspot1", false); nb_need(&b, false, false); run(&b, 20);
    CHECK(!up && b.book.n == 3 && !strcmp(b.book.s[0].ssid, "Phone"));
    /* a hidden one: found only by its name */
    ap("Attic", -20, NET_LOCKED, "atticattic"); find("Attic")->hidden = true; nb_need(&b, true, true); nb_join(&b, "Attic", "atticattic", true); run(&b, 20); CHECK(joined && !strcmp(with, "Attic"));
    CHECK(nb_list(&b, l) == 5 && l[4].saved && !l[4].near && !strcmp(l[4].ssid, "Attic"));
    /* no address: given up, another one instead. Forgotten while joined: another one, and not that again */
    find("Phone")->mute = true; nb_forget(&b, "Attic"); run(&b, 60); CHECK(joined && b.book.n == 3 && strcmp(with, "Attic") && strcmp(with, "Phone")); CHECK(b.trouble == NET_NO_ADDRESS);
    nb_forget(&b, with); run(&b, 60); CHECK(joined && b.book.n == 2);
    /* a driver that won't start is asked again only when something changes */
    nb_need(&b, false, false); act(&b); nb_need(&b, true, true); CHECK(nb_next(&b, now) == NA_START); nb_broken(&b); CHECK(nb_next(&b, now) == NA_NONE && b.trouble == NET_NO_MEMORY && nb_state(&b) == NET_IDLE);
    nb_on(&b, false); nb_on(&b, true); up = false; run(&b, 40); CHECK(joined);
    /* a saved one that won't: not tried after every scan, but one that comes into range is joined at the next */
    n_air = 0; joined = false; nb_forget(&b, "Home"); nb_forget(&b, "Cafe"); nb_forget(&b, "Phone"); run(&b, 5); while (b.book.n) nb_forget(&b, b.book.s[0].ssid);
    ap("Barn", -50, NET_LOCKED, "barnbarn"); nb_join(&b, "Barn", "barnbarn", false); run(&b, 20); CHECK(joined);
    air[0].pass = "otherpass"; joined = false; nb_lost(&b, NET_FAILED); joins = scans = 0; run(&b, 100); CHECK(joins >= 3 && joins <= 5 && scans > 15);
    air[0].pass = "barnbarn"; run(&b, 120); CHECK(joined); n_air = 0; joined = false; nb_lost(&b, NET_FAILED); run(&b, 600); n_air = 1; run(&b, 9); CHECK(joined);
    /* a full book forgets the one not joined for longest */
    for (int i = 0; i < NET_SAVED + 3; i++) { char s[20]; snprintf(s, sizeof s, "N%d", i); n_air = 0; ap(s, -50, NET_LOCKED, "passpass"); nb_join(&b, s, "passpass", false); run(&b, 15); CHECK(joined); }
    CHECK(b.book.n == NET_SAVED && !strcmp(b.book.s[0].ssid, "N18") && !strcmp(b.book.s[NET_SAVED - 1].ssid, "N3"));

    /* anything at any time: the pretend driver's checks hold, and left alone it always settles */
    srand(7);
    for (int i = 0; i < 200000; i++) {
        char s[8]; snprintf(s, sizeof s, "N%d", rand() % 24);
        switch (rand() % 17) {
        case 16: nb_wire(&b, !(rand() % 3), rand() & 1); break;
        case 14: nb_own(&b, rand() & 1); break;
        case 15: if (rand() & 1) nb_guests(&b, (uint8_t)(rand() % 3)); else nb_group(&b, rand() & 1 ? &OWN : NULL); break;
        case 0: nb_on(&b, rand() % 4); break;
        case 1: case 2: case 3: nb_need(&b, rand() & 1, !(rand() & 3)); break;
        case 4: nb_join(&b, s, rand() & 1 ? "passpass" : rand() & 1 ? "" : "wrongwrong", rand() & 1); break;
        case 5: nb_forget(&b, s); break;
        case 8: if (joined) { joined = false; nb_lost(&b, NET_FAILED); } break;
        case 9: n_air = 0; for (int k = rand() % 8; k; k--) { static char nm[8][8]; snprintf(nm[k], 8, "N%d", rand() % 24); ap(nm[k], -30 - rand() % 60, NET_LOCKED, "passpass"); } break;
        default: run(&b, rand() % 30);
        }
        act(&b);
    }
    nb_wire(&b, false, false); nb_need(&b, false, false); nb_on(&b, true); nb_group(&b, NULL); run(&b, 300); CHECK(!up);
    own_net();
    spare_net();
    wired();
    holds();

    puts("wifi OK");
    return 0;
}
