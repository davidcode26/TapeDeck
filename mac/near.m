/*
 * The apps' half of net/near.h, with CoreBluetooth: finds boards in the air, gives one the group's code, has them turn their Wi-Fi on.
 *
 * The system asks the user about Bluetooth as soon as a CBCentralManager is made, so that happens only when ADD A BOARD was tapped, or
 * when it was allowed before. Then it listens 4 s of every 30, for as long as somebody wants to know. While the iPhone app isn't in front, iOS listens for it,
 * as often as it likes, and wakes the app for each address it hasn't told it of: a board takes a new one when it has something new.
 */
#import <CoreBluetooth/CoreBluetooth.h>
#include <TargetConditionals.h>
#include "net/near.h"
#include "app/app_events.h"
#include "net/group.h"
#include "esp_log.h"
#include <stdatomic.h>

static const char *TAG = "near";
#define MOST      16
#define LISTEN_S  4
#define EVERY_S   30
#define GONE_S    75                         /* not heard for two rounds */
#define ASKED_S   120                        /* somebody wanted to know so lately */
#define WAKE_S    12
#define FIND_S    20                         /* the board shows its code, so it is near */
#define UUID(s)   [CBUUID UUIDWithString:@s]

@interface Seen : NSObject
@property (strong) CBPeripheral *p;
@property (strong) NSData *air;
@property CFAbsoluteTime at;
@property bool old;                          /* and that was said */
@end
@implementation Seen
@end

@interface Near : NSObject <CBCentralManagerDelegate, CBPeripheralDelegate>
@property (strong) CBCentralManager *central;
@property (strong) NSMutableDictionary<NSUUID *, Seen *> *seen;      /* the dictionary: under @synchronized(self); the rest is the queue's */
@property (strong) CBPeripheral *with;       /* connected to, or trying to be */
@property (strong) CBCharacteristic *ask;
@property (copy) void (^done)(BOOL);
@property (strong) NSData *once;             /* gives a board the group's code: the key from its QR code */
@property wake_ask_t what;
@property uint8_t minutes;
@property bool aging;                        /* the timer of age runs. Under @synchronized, too */
@property unsigned turn;                     /* which connection: a late timeout is of an earlier one */
@end

static Near *s_near;
static dispatch_queue_t s_q;
static _Atomic bool s_look;                  /* the page with the list is open */
static _Atomic near_state_t s_state;
static _Atomic double s_asked;

static _Atomic bool s_away;                  /* the iPhone app isn't in front */
#if TARGET_OS_IPHONE
void near_away(bool away);
void ios_visit(void);
#endif

static bool allowed(void) { return CBManager.authorization == CBManagerAuthorizationAllowedAlways; }
static void news(void) { td_post(TD_EVT_GROUP, &(uint8_t){ 0 }, 1); }

@implementation Near
- (void)listen
{
    if (self.central.state != CBManagerStatePoweredOn) return;
    if (s_away) {                            /* each time anew, or what is there already wouldn't be told again */
        [self.central stopScan];
        [self.central scanForPeripheralsWithServices:@[ UUID(WAKE_SERVICE) ] options:nil];
        return;
    }
    const bool wanted = s_look || CFAbsoluteTimeGetCurrent() - s_asked < ASKED_S;
    if (!wanted) return;
    [self.central scanForPeripheralsWithServices:@[ UUID(WAKE_SERVICE) ] options:@{ CBCentralManagerScanOptionAllowDuplicatesKey: @YES }];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, LISTEN_S * NSEC_PER_SEC), s_q, ^{ if (!s_look && !s_away) [self.central stopScan]; });
}
/* What was heard gets too old: one timer, for the one that does so first. Whoever shows it is told then */
- (void)age
{
    const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    CFAbsoluteTime next = 0;
    bool gone = false;
    @synchronized (self) {
        for (Seen *s in self.seen.allValues) {
            if (s.old) continue;
            if (now - s.at >= GONE_S) s.old = gone = true;
            else if (!next || s.at + GONE_S < next) next = s.at + GONE_S;
        }
        self.aging = next != 0;
    }
    if (gone) news();
    if (next) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((next - now + .1) * NSEC_PER_SEC)), s_q, ^{ [self age]; });
}
- (void)every
{
    const double since = CFAbsoluteTimeGetCurrent() - s_asked;
    if (since > ASKED_S / 2 && since < ASKED_S) news();      /* whoever still shows one asks again, and it goes on listening */
    [self listen]; dispatch_after(dispatch_time(DISPATCH_TIME_NOW, EVERY_S * NSEC_PER_SEC), s_q, ^{ [self every]; });
}
#if TARGET_OS_IPHONE
- (void)centralManager:(CBCentralManager *)c willRestoreState:(NSDictionary<NSString *, id> *)d { (void)c; (void)d; }       /* it listens anew, that is enough */
#endif
- (void)centralManagerDidUpdateState:(CBCentralManager *)c
{
    if (c.state == CBManagerStatePoweredOn) { if (s_look && s_state != NEAR_JOINING) s_state = NEAR_LOOKING; [self listen]; }
    else if (c.state != CBManagerStateUnknown && c.state != CBManagerStateResetting) {
        if (s_look) s_state = NEAR_NO_BLUETOOTH;
        [self end:NO];
    }
    news();
}
- (void)centralManager:(CBCentralManager *)c didDiscoverPeripheral:(CBPeripheral *)p advertisementData:(NSDictionary<NSString *, id> *)d RSSI:(NSNumber *)rssi
{
    (void)c; (void)rssi;
    NSData *air = d[CBAdvertisementDataManufacturerDataKey];
    bool new = false, age;
    @synchronized (self) {
        Seen *s = self.seen[p.identifier];
        if (!s) {
            if (!air) return;
            if (self.seen.count >= MOST) {   /* the one longest gone makes room */
                NSUUID *old = nil;
                for (NSUUID *k in self.seen) if (!old || self.seen[k].at < self.seen[old].at) old = k;
                [self.seen removeObjectForKey:old];
            }
            s = self.seen[p.identifier] = [Seen new];
            s.p = p;
            new = true;
        }
        if (air) { new |= ![air isEqualToData:s.air]; s.air = air; }
        new |= s.old;                        /* it is back */
        s.old = false;
        s.at = CFAbsoluteTimeGetCurrent();
        age = !self.aging;
    }
    if (age) [self age];
    if (new) news();
#if TARGET_OS_IPHONE
    static CFAbsoluteTime last;
    if (!s_away || CFAbsoluteTimeGetCurrent() - last < 60) return;
    const int is = group_air(air.bytes, air.length);
    if (is < 0 || !(is & GROUP_AIR_WANTS)) return;                             /* nothing to tell each other */
    last = CFAbsoluteTimeGetCurrent();
    ESP_LOGI(TAG, "a board is near, and one of us has something new");
    if (!(is & WAKE_ONLINE)) near_ask(WAKE_USUAL, 3, true, NULL);
    ios_visit();
#endif
}

/* ---- one connection at a time ---- */
- (void)with:(CBPeripheral *)p for:(int)seconds then:(void (^)(BOOL))done
{
    if (self.with || self.central.state != CBManagerStatePoweredOn) { done(NO); return; }
    self.with = p;
    self.done = done;
    self.ask = nil;
    const unsigned turn = ++self.turn;
    p.delegate = self;
    [self.central connectPeripheral:p options:nil];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, seconds * NSEC_PER_SEC), s_q, ^{ if (self.turn == turn) [self end:NO]; });
}
- (void)end:(BOOL)well
{
    CBPeripheral *p = self.with;
    void (^done)(BOOL) = self.done;
    if (!p) return;
    self.with = nil;
    self.done = nil;
    self.ask = nil;
    self.turn++;
    if (self.central.state == CBManagerStatePoweredOn) [self.central cancelPeripheralConnection:p];
    if (done) done(well);
}
- (void)centralManager:(CBCentralManager *)c didConnectPeripheral:(CBPeripheral *)p { (void)c; if (p == self.with) [p discoverServices:@[ UUID(WAKE_SERVICE) ]]; }
- (void)centralManager:(CBCentralManager *)c didFailToConnectPeripheral:(CBPeripheral *)p error:(NSError *)e { (void)c; (void)e; if (p == self.with) [self end:NO]; }
- (void)centralManager:(CBCentralManager *)c didDisconnectPeripheral:(CBPeripheral *)p error:(NSError *)e { (void)c; (void)e; if (p == self.with) [self end:NO]; }
- (void)peripheral:(CBPeripheral *)p didDiscoverServices:(NSError *)e
{
    if (p != self.with) return;
    if (e || !p.services.count) { [self end:NO]; return; }
    [p discoverCharacteristics:self.once ? @[ UUID(WAKE_JOIN) ] : @[ UUID(WAKE_STATE), UUID(WAKE_ASK) ] forService:p.services[0]];
}
- (void)peripheral:(CBPeripheral *)p didDiscoverCharacteristicsForService:(CBService *)s error:(NSError *)e
{
    if (p != self.with) return;
    CBCharacteristic *state = nil, *join = nil;
    for (CBCharacteristic *c in s.characteristics) {
        if ([c.UUID isEqual:UUID(WAKE_STATE)]) state = c;
        if ([c.UUID isEqual:UUID(WAKE_ASK)]) self.ask = c;
        if ([c.UUID isEqual:UUID(WAKE_JOIN)]) join = c;
    }
    group_info_t g;
    group_info(&g);
    if (e || g.state == GROUP_NONE || (self.once ? !join : !state || !self.ask)) { [self end:NO]; return; }
    if (!self.once) { [p readValueForCharacteristic:state]; return; }
    uint8_t by[WAKE_NO], out[WAKE_GIVES];
    arc4random_buf(by, sizeof by);
    wake_give(self.once.bytes, by, g.code, out);
    [p writeValue:[NSData dataWithBytes:out length:sizeof out] forCharacteristic:join type:CBCharacteristicWriteWithResponse];
}
- (void)peripheral:(CBPeripheral *)p didUpdateValueForCharacteristic:(CBCharacteristic *)c error:(NSError *)e
{
    if (p != self.with) return;
    NSData *d = c.value;
    uint8_t key[SEAL_KEY], flags, out[WAKE_ASKS];
    char me[40];
    if (e || !group_key(key, me) || !wake_heard(key, d.bytes, d.length, &flags) || flags & WAKE_BUSY) { [self end:NO]; return; }
    wake_ask(key, d.bytes, self.what, self.minutes, out);
    [p writeValue:[NSData dataWithBytes:out length:sizeof out] forCharacteristic:self.ask type:CBCharacteristicWriteWithResponse];
}
- (void)peripheral:(CBPeripheral *)p didWriteValueForCharacteristic:(CBCharacteristic *)c error:(NSError *)e
{
    (void)c;
    if (p != self.with) return;
    if (e) ESP_LOGW(TAG, "the board says no: %ld", (long)e.code);
    [self end:!e];
}
@end

static Near *begin(bool ask_user)            /* nil: Bluetooth isn't allowed, or nobody has been asked */
{
    static dispatch_once_t once;
    if (!ask_user && !allowed()) return nil;
    dispatch_once(&once, ^{
        s_q = dispatch_queue_create("near", DISPATCH_QUEUE_SERIAL);
        Near *n = [Near new];
        n.seen = [NSMutableDictionary new];
        s_near = n;
        dispatch_async(s_q, ^{
            NSMutableDictionary *o = [@{ CBCentralManagerOptionShowPowerAlertKey: @NO } mutableCopy];
#if TARGET_OS_IPHONE
            o[CBCentralManagerOptionRestoreIdentifierKey] = @"boards";           /* iOS goes on listening after it has ended the app, and starts it for a board */
#endif
            n.central = [[CBCentralManager alloc] initWithDelegate:n queue:s_q options:o];
            [n every];
        });
    });
    return s_near;
}

/* those heard lately that fit, the last heard first: a board that has a new address is in it twice for a while */
static NSArray<Seen *> *heard(bool (^fits)(Seen *))
{
    Near *n = s_near;
    NSMutableArray<Seen *> *a = [NSMutableArray new];
    if (!n) return a;
    const CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
    @synchronized (n) { for (Seen *s in n.seen.allValues) if (now - s.at < GONE_S && fits(s)) [a addObject:s]; }
    [a sortUsingComparator:^(Seen *x, Seen *y) { return x.at > y.at ? NSOrderedAscending : x.at < y.at ? NSOrderedDescending : NSOrderedSame; }];
    return a;
}
static NSArray<Seen *> *ours(const char *name)
{
    uint8_t k[SEAL_KEY];
    char me[40];
    if (!group_key(k, me)) return @[];
    NSData *key = [NSData dataWithBytes:k length:sizeof k];
    return heard(^bool(Seen *s) {
        uint8_t h, f;
        return name ? wake_is(s.air.bytes, s.air.length, key.bytes, name) : wake_ours(s.air.bytes, s.air.length, key.bytes, &h, &f);
    });
}

#if TARGET_OS_IPHONE
void near_away(bool away)
{
    s_away = away;
    Near *n = begin(false);
    if (n) dispatch_async(s_q, ^{ [n.central stopScan]; [n listen]; });
}
#endif

bool near_board(void) { return false; }
void near_look(bool on)
{
    s_look = on;
    if (!on) { s_state = NEAR_OFF; return; }
    Near *n = begin(true);
    const CBManagerAuthorization a = CBManager.authorization;
    s_state = a == CBManagerAuthorizationDenied || a == CBManagerAuthorizationRestricted ? NEAR_NO_BLUETOOTH : NEAR_LOOKING;
    dispatch_async(s_q, ^{
        const CBManagerState st = n.central.state;
        if (st != CBManagerStatePoweredOn && st != CBManagerStateUnknown && st != CBManagerStateResetting) s_state = NEAR_NO_BLUETOOTH;
        [n listen];
    });
}
near_state_t near_state(void) { return s_state; }
void near_add(const char *code)
{
    uint8_t k[SEAL_KEY];
    char tidy[SHARE_CODE];
    if (!share_code_read(code, k, tidy) || s_state == NEAR_JOINING) return;
    NSData *once = [NSData dataWithBytes:k length:sizeof k];
    near_look(true);
    if (s_state == NEAR_NO_BLUETOOTH) return;
    s_state = NEAR_JOINING;
    news();
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        Near *n = s_near;
        Seen *s = nil;                       /* it began to be in the air when it showed the code */
        for (int i = 0; i < FIND_S * 5 && s_look && s_state == NEAR_JOINING; i++) {
            s = heard(^bool(Seen *x) { uint8_t h, f; return wake_ours(x.air.bytes, x.air.length, once.bytes, &h, &f) && f & WAKE_PAIR; }).firstObject;
            if (s) break;
            usleep(200000);
        }
        if (!s) { if (s_state == NEAR_JOINING) s_state = NEAR_FAILED; news(); return; }
        dispatch_async(s_q, ^{
            if (n.with) { s_state = NEAR_FAILED; news(); return; }
            n.once = once;
            [n with:s.p for:WAKE_S then:^(BOOL well) { s_state = well ? NEAR_JOINED : NEAR_FAILED; if (well) group_now(); news(); }];
        });
    });
}

bool near_there(const char *name)
{
    s_asked = CFAbsoluteTimeGetCurrent();
    return begin(false) && ours(name).count;
}
static bool wake_them(const char *name, wake_ask_t what, uint8_t minutes, bool only, bool (*go_on)(void *), void *arg)
{
    Near *n = begin(false);
    bool any = false;
    if (!n) return false;
    s_asked = CFAbsoluteTimeGetCurrent();
    for (Seen *s in ours(name)) {
        const int is = group_air(s.air.bytes, s.air.length);
        if (!name && what == WAKE_USUAL && (is < 0 || is & WAKE_ONLINE || (only && !(is & GROUP_AIR_WANTS)))) continue;     /* it is there already */
        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        __block BOOL yes = NO;
        CBPeripheral *p = s.p;
        dispatch_async(s_q, ^{
            if (n.with) { dispatch_semaphore_signal(sem); return; }
            n.once = nil;
            n.what = what;
            n.minutes = minutes;
            [n with:p for:WAKE_S then:^(BOOL well) { yes = well; dispatch_semaphore_signal(sem); }];
        });
        while (dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC)))
            if (go_on && !go_on(arg)) {      /* waits all the same until the queue is done with it */
                dispatch_async(s_q, ^{ if (n.with == p && !n.once) [n end:NO]; });
                dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, (WAKE_S + 2) * NSEC_PER_SEC));
                return any;
            }
        any |= yes;
        if (yes && (name || what == WAKE_MAKE)) break;                         /* one network is enough */
    }
    ESP_LOGI(TAG, "%s", any ? "woke a board" : "no board to wake");
    return any;
}
bool near_wake(const char *name, wake_ask_t what, uint8_t minutes, bool (*go_on)(void *), void *arg) { return wake_them(name, what, minutes, false, go_on, arg); }
int near_boards(void)
{
    int all = 0;
    s_asked = CFAbsoluteTimeGetCurrent();
    if (!begin(false)) return 0;
    for (Seen *s in ours(NULL)) {
        if (CFAbsoluteTimeGetCurrent() - s.at > EVERY_S + LISTEN_S + 2) break;     /* perhaps under an old address */
        const int is = group_air(s.air.bytes, s.air.length);
        if (is > 0 && is & GROUP_AIR_WANTS) all |= NEAR_WANTS | (is & WAKE_ONLINE ? 0 : NEAR_ASLEEP);
    }
    return all;
}
void near_ask(wake_ask_t what, uint8_t minutes, bool only, void (*then)(bool))
{
    if (!begin(false)) { if (then) then(false); return; }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ const bool yes = wake_them(NULL, what, minutes, only, NULL, NULL); if (then) then(yes); });
}

/* the boards' half */
void near_keep(void) {}
bool near_due(void) { return false; }
void near_pair(bool on) { (void)on; }
int near_pair_s(void) { return 0; }
void near_pair_code(char out[SHARE_CODE]) { out[0] = 0; }
