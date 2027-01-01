/* Tape Deck for the iPhone: the display, the finger. The deck runs in threads of its own, app_main() as on
 * the board. What the phone's screen is longer than the board's, the deck's pages use. */
#import <CoreSpotlight/CoreSpotlight.h>
#import <AVKit/AVKit.h>
#import <MediaPlayer/MediaPlayer.h>
#import <UIKit/UIKit.h>
#include "app/app_state.h"
#include "rec/recorder.h"
#include "audio/ear.h"
#include "net/group.h"
#include "net/near.h"
#include "app/app_events.h"
#include "ios.h"
#include "backup.h"
#include "voice.h"
#include "mac.h"
#include "board/board.h"
#include "ui/ui.h"
#include "ui/ui_about.h"
#include "ui/ui_find.h"
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <sys/sysctl.h>

int ui_width = 800, ui_tall = 800, ui_own_keys = 320;
_Atomic bool mac_ready;
void app_main(void);

@interface DeckView : UIView <UIKeyInput>              /* what is typed on iOS's keyboard goes into the deck's own field */
@property(nonatomic) UITextAutocorrectionType autocorrectionType;
@property(nonatomic) UITextAutocapitalizationType autocapitalizationType;
@property(nonatomic) UITextSpellCheckingType spellCheckingType;
@property(nonatomic) UITextSmartQuotesType smartQuotesType;
@property(nonatomic) UITextSmartDashesType smartDashesType;
@property(nonatomic) UIKeyboardAppearance keyboardAppearance;
@property(nonatomic) UIReturnKeyType returnKeyType;
@property(nonatomic, getter=isSecureTextEntry) BOOL secureTextEntry;
@end
@interface Deck : UIViewController
@end
static DeckView *s_view;
static _Atomic bool s_away = true;                      /* not in front: iOS ends apps that go on drawing there */

/* iOS stops the whole app soon after it has left the screen, unless it has sound going in or out. Until then it stays in its group: what it
 * wrote last has some seconds to get to the others. Then it says goodbye, or they would go on calling it. Once a second, on the main thread */
static int quiet;                                       /* s without a reason to stay */
/* A visit: iOS has woken the app because a board of the group is near (mac/near.m), and gives it half a minute at most */
#define VISIT_S 26
static int s_visit;                                     /* s left; 0: none. All of it the main thread's */
static UIBackgroundTaskIdentifier s_visit_task;
static bool s_for_a_board;                              /* iOS has started the app for it, there is no screen */
static void visit_over(void)
{
    if (!s_visit) return;
    s_visit = 0;
    if (s_away) group_rest(true);
    [UIApplication.sharedApplication endBackgroundTask:s_visit_task];
}
void near_away(bool away);
void ios_visit(void);
void ios_visit(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!mac_ready || !s_away || s_visit || quiet < 12) return;      /* it isn't resting: it syncs anyway */
        s_visit = VISIT_S;
        s_visit_task = [UIApplication.sharedApplication beginBackgroundTaskWithExpirationHandler:^{ visit_over(); }];
        group_rest(false);
    });
}
static void visit_goes_on(void)
{
    group_info_t g;
    group_info(&g);
    const int gone = VISIT_S - s_visit;
    if (--s_visit == 0) { s_visit = 1; visit_over(); return; }
    if (gone > 2 && !g.waits_near && g.ago_s < (uint32_t)gone) { ESP_LOGI("near", "synced in %d s, in the background", gone); visit_over(); return; }
    if (gone % 4 == 3) group_now();                     /* the board may just have joined the Wi-Fi */
}
uint32_t ios_nearby_song(void);                         /* nearby.m */
bool ios_importing(void);                               /* import.m */
static void group_look_out(void)
{
    static UIBackgroundTaskIdentifier more;
    static bool has;
    void (^enough)(void) = ^{ if (has) { has = false; [UIApplication.sharedApplication endBackgroundTask:more]; } };
    if (!mac_ready) return;
    /* While the ear button is on the screen stays on, or iOS would lock it, and the listening would be over: for as long as a song is known, else for 3 minutes */
    static int ear_s;
    ear_s = ear_listening() ? ear_s + 1 : 0;
    if (ios_nearby_song() != LIB_NONE) ear_s = 1;
    static bool bright;
    if (bright != (ear_s && ear_s < 180)) { bright = !bright; if (!ios_importing()) UIApplication.sharedApplication.idleTimerDisabled = bright; }
    const deck_state_t st = app_state_get();
    if (!s_away || st == DECK_PLAYING || st == DECK_RECORDING || recorder_radio() || ear_listening()) { quiet = 0; visit_over(); group_rest(false); enough(); return; }
    if (s_for_a_board) { s_for_a_board = false; quiet = 12; ios_visit(); return; }
    if (s_visit) { visit_goes_on(); return; }
    if (++quiet == 1) {
        has = true;
        more = [UIApplication.sharedApplication beginBackgroundTaskWithExpirationHandler:^{ group_rest(true); enough(); }];
    }
    if (quiet == 12) group_rest(true);
    if (quiet == 14) enough();
}

/* The deck runs once, whoever wants it first: the screen, or Siri while there is none. Then it is as wide as it was the last time */
static void start_deck(void)
{
    static bool started;                                /* on the main thread only */
    if (started) return;
    started = true;
    pthread_t id;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 1 << 20);
    pthread_create(&id, &a, (void *(*)(void *))(void *)app_main, NULL);
    [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *t) {
        if (!mac_ready) return;
        [t invalidate];
        if (s_away) ui_away(true);
        [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *each) { (void)each; group_look_out(); }];
    }];
}
/* How high the upright screen is: all of the phone but the camera's end and, below, the strip for going home */
static int tall_for(CGFloat length, CGFloat breadth, CGFloat camera)
{
    const int t = (int)(UI_UP_W * (length - camera - 34) / breadth) & ~1;
    return t < 800 ? 800 : t > LCD_MOST ? LCD_MOST : t;
}
static bool s_wide;                                     /* its width is settled */
/* On an iPad the app has a window that can be moved and resized, to any shape. iPadOS chooses the first one, as tall as an iPhone, and remembers what is
 * made of it; limits (UISceneSizeRestrictions) change neither. The deck is made for the window as it is when the app starts, and is in the middle of any other.
 * iOS says that this is an iPhone, as the app is made for that */
static bool on_a_pad(void)
{
    static int is = -1;
    if (is < 0) {
        char m[64] = "";
        size_t n = sizeof m;
        const char *sim = getenv("SIMULATOR_MODEL_IDENTIFIER");
        if (sim) strlcpy(m, sim, sizeof m); else sysctlbyname("hw.machine", m, &n, NULL, 0);
        is = !strncmp(m, "iPad", 4);
    }
    return is;
}
void ios_start(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!s_wide) {
            const NSInteger w = [NSUserDefaults.standardUserDefaults integerForKey:@"wide"];
            if (w >= 800 && w <= LCD_MOST) ui_width = (int)w;
            ui_find_follows = true;
            const CGSize s = UIScreen.mainScreen.bounds.size;        /* which way it is held, nobody knows yet */
            const CGFloat l = MAX(s.width, s.height), b = MIN(s.width, s.height);
            ui_tall = tall_for(l, b, (l - ui_width * b / 480) / 2);
            s_wide = true;
        }
        start_deck();
    });
}

@implementation DeckView { CALayer *_mid, *_left, *_right; bool _started; UITouch *_finger; CGPoint _from; }
- (instancetype)initWithFrame:(CGRect)r
{
    self = [super initWithFrame:r];
    self.backgroundColor = UIColor.blackColor;
    const NSInteger high = [NSUserDefaults.standardUserDefaults integerForKey:@"keys"];
    if (high >= 40 && high <= 600) ui_own_keys = (int)high;
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(keysCome:) name:UIKeyboardWillShowNotification object:nil];
    CALayer *__strong *all[] = { &_left, &_right, &_mid };
    for (int i = 0; i < 3; i++) {
        *all[i] = [CALayer layer];
        (*all[i]).actions = @{ @"contents": NSNull.null, @"backgroundColor": NSNull.null, @"bounds": NSNull.null, @"position": NSNull.null };
        [self.layer addSublayer:*all[i]];
    }
    return self;
}
/* The deck is as high as the screen, and as wide as there is room beside the camera. Beyond that, its outermost pixels go on to
 * the edge: the bars and what lies behind the pages do anyway. */
- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGSize s = self.bounds.size;
    if ((s.width <= s.height) != mac_up && !on_a_pad()) return;        /* it is still being turned */
    const UIEdgeInsets in = self.safeAreaInsets;
    if (!s_wide) {                                      /* the first time, which is upright: what there will be lying on its side, too */
        const CGFloat length = MAX(s.width, s.height), breadth = MIN(s.width, s.height), camera = mac_up ? in.top : MAX(in.left, in.right);
        const int w = (int)(480 * (length - 2 * camera) / breadth) & ~1;
        ui_tall = tall_for(length, breadth, camera);
        ui_width = w < 800 ? 800 : w > LCD_MOST ? LCD_MOST : w;
        if (on_a_pad()) ui_width = 800;                 /* from the window's shape nothing follows for the other way */
        s_wide = true;
        [NSUserDefaults.standardUserDefaults setInteger:ui_width forKey:@"wide"];
        fprintf(stderr, "screen: %.0f x %.0f points, %.0f of them beside the camera; the deck is %d wide, and %d high when it is upright\n", length, breadth, camera, ui_width, ui_tall);
    }
    [self begin];
    if (mac_up) {                                       /* the same upright: as wide as the screen, and above and below its outermost lines go on */
        const CGFloat room = s.height - in.top - in.bottom, k = MIN(s.width / LCD_W, room / LCD_H), w = LCD_W * k, h = LCD_H * k, x = (s.width - w) / 2, y = in.top + (room - h) / 2;
        _mid.frame = CGRectMake(x, y, w, h);
        _left.frame = CGRectMake(x, 0, w, y);
        _right.frame = CGRectMake(x, y + h, w, s.height - y - h);
        _left.contentsRect = CGRectMake(0, 0, 1, 1.0 / LCD_H);
        _right.contentsRect = CGRectMake(0, 1 - 1.0 / LCD_H, 1, 1.0 / LCD_H);
        return;
    }
    const CGFloat room = s.width - 2 * MAX(in.left, in.right);
    const CGFloat k = MIN(s.height / LCD_H, room / ui_width), w = ui_width * k, h = LCD_H * k, x = (s.width - w) / 2, y = (s.height - h) / 2;
    _mid.frame = CGRectMake(x, y, w, h);
    _left.frame = CGRectMake(0, y, x, h);
    _right.frame = CGRectMake(x + w, y, s.width - x - w, h);
    _left.contentsRect = CGRectMake(0, 0, 1.0 / ui_width, 1);
    _right.contentsRect = CGRectMake(1 - 1.0 / ui_width, 0, 1.0 / ui_width, 1);
}
- (void)begin
{
    if (_started) return;
    _started = true;
    CADisplayLink *l = [CADisplayLink displayLinkWithTarget:self selector:@selector(frame:)];
    l.preferredFrameRateRange = CAFrameRateRangeMake(60, 60, 60);
    [l addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    start_deck();
    if (!ios_new) return;                               /* the first time, what this is */
    [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t) {
        if (!mac_ready) return;
        [t invalidate];
        board_display_lock(0);
        ui_about_open(lv_screen_active(), mac_project_page, mac_guide_page);
        board_display_unlock();
    }];
}
- (void)frame:(CADisplayLink *)l { (void)l; mac_frame(); }
- (void)show
{
    static bool lit;
    if (lit != mac_lit) { lit = mac_lit; if (on_a_pad()) self.backgroundColor = lit ? [UIColor colorWithRed:0x1A / 255.0 green:0x19 / 255.0 blue:0x1D / 255.0 alpha:1] : UIColor.blackColor; [self.window.rootViewController setNeedsStatusBarAppearanceUpdate]; }
    id i = nil;
    if ((self.bounds.size.width <= self.bounds.size.height) != mac_up && !on_a_pad()) { _mid.contents = _left.contents = _right.contents = nil; return; }     /* iOS turns it just now */
    if (mac_lit) {
        CGColorSpaceRef s = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CFDataRef d = CFDataCreate(NULL, (const UInt8 *)mac_screen, LCD_W * LCD_H * 4);
        CGDataProviderRef p = CGDataProviderCreateWithCFData(d);
        i = CFBridgingRelease(CGImageCreate((size_t)LCD_W, (size_t)LCD_H, 8, 32, (size_t)LCD_W * 4, s, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, p, NULL, false, kCGRenderingIntentDefault));
        CGDataProviderRelease(p); CFRelease(d); CGColorSpaceRelease(s);
    }
    _mid.contents = i;
    if (mac_up) {                                       /* above and below it is the color of the corner: a line that text crosses, drawn on downwards, is a smear */
        const uint32_t c[2] = { mac_lit ? mac_screen[0] : 0, mac_lit ? mac_screen[(size_t)(LCD_H - 1) * LCD_W] : 0 };
        CALayer *both[2] = { _left, _right };
        for (int k = 0; k < 2; k++) {
            both[k].contents = nil;
            both[k].backgroundColor = [UIColor colorWithRed:(c[k] >> 16 & 255) / 255.0 green:(c[k] >> 8 & 255) / 255.0 blue:(c[k] & 255) / 255.0 alpha:1].CGColor;
        }
        return;
    }
    _left.backgroundColor = _right.backgroundColor = NULL;
    _left.contents = _right.contents = i;
}
/* ---- iOS's keyboard ---- */
static int s_keys;                                      /* OWN_...: what the deck wants. The main thread's */
- (BOOL)canBecomeFirstResponder { return s_keys != 0; }
- (BOOL)hasText { return YES; }                         /* the deck's field knows; deleting in an empty one does nothing */
- (void)insertText:(NSString *)t
{
    NSData *u = [t.precomposedStringWithCanonicalMapping dataUsingEncoding:NSUTF32LittleEndianStringEncoding];
    const uint32_t *c = u.bytes;
    for (NSUInteger i = 0; i < u.length / 4; i++) mac_key(c[i] == '\n' ? KEY_ENTER : c[i]);
}
- (void)deleteBackward { mac_key(KEY_BACK); }
- (void)keys:(int)want
{
    s_keys = want;
    if (!want) { [self resignFirstResponder]; return; }
    self.autocorrectionType = UITextAutocorrectionTypeNo;
    self.spellCheckingType = UITextSpellCheckingTypeNo;
    self.smartQuotesType = UITextSmartQuotesTypeNo;
    self.smartDashesType = UITextSmartDashesTypeNo;
    self.keyboardAppearance = UIKeyboardAppearanceDark;
    self.returnKeyType = UIReturnKeyDone;
    self.secureTextEntry = want & OWN_SECRET ? YES : NO;
    self.autocapitalizationType = want & OWN_CAPITAL ? UITextAutocapitalizationTypeAllCharacters : UITextAutocapitalizationTypeNone;
    if (self.isFirstResponder) [self reloadInputViews]; else [self becomeFirstResponder];
}
- (void)keysCome:(NSNotification *)n                    /* the upright page ends where it begins. Lying, there is as much room as for the deck's own */
{
    if (!mac_up || !s_keys) return;
    const CGRect k = [self convertRect:[n.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue] fromView:nil];
    const int high = (int)((CGRectGetMaxY(_mid.frame) - CGRectGetMinY(k)) * LCD_W / _mid.frame.size.width);
    if (high < 40 || high > 600 || high == ui_own_keys) return;
    [NSUserDefaults.standardUserDefaults setInteger:high forKey:@"keys"];
    board_display_lock(0);
    ui_own_keys = high;
    ui_find_keys();
    board_display_unlock();
}
- (void)touch:(BOOL)down
{
    const CGPoint p = [_finger locationInView:self];
    const CGFloat k = LCD_W / _mid.frame.size.width;
    mac_touch(down, (int)((p.x - _mid.frame.origin.x) * k), (int)((p.y - _mid.frame.origin.y) * k));
}
- (void)touchesBegan:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { if (!_finger) { _finger = t.anyObject; _from = [_finger locationInView:self]; [self touch:YES]; } }
/* Swipes from an edge are iOS's, to go home or to another app. The keys are there, too: a finger that slides away from the edge presses none. */
- (void)touchesMoved:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e
{
    if (![t containsObject:_finger]) return;
    const CGPoint p = [_finger locationInView:self];
    const CGSize s = self.bounds.size;
    const bool edge = _from.x < 24 || _from.x > s.width - 24 || _from.y > s.height - 24;
    if (edge && hypot(p.x - _from.x, p.y - _from.y) > 12) { mac_touch_lost(); _finger = nil; }
    else [self touch:YES];
}
- (void)touchesEnded:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { if ([t containsObject:_finger]) { [self touch:NO]; _finger = nil; } }
- (void)touchesCancelled:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { if ([t containsObject:_finger]) { mac_touch_lost(); _finger = nil; } }      /* iOS took it over */
@end

@implementation Deck
- (void)loadView { self.view = s_view = [[DeckView alloc] initWithFrame:UIScreen.mainScreen.bounds]; }
/* The time, the battery and so on stand beside the camera, where there is nothing else: upright, if there is a camera in the screen. A dark deck has none */
- (BOOL)prefersStatusBarHidden { return !mac_up || !mac_lit || s_view.safeAreaInsets.top < 40; }
- (UIStatusBarStyle)preferredStatusBarStyle { return UIStatusBarStyleLightContent; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeTop; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return mac_up ? UIInterfaceOrientationMaskPortrait : UIInterfaceOrientationMaskLandscape; }
- (void)viewDidLayoutSubviews { [super viewDidLayoutSubviews]; [s_view show]; [self setNeedsStatusBarAppearanceUpdate]; }
- (void)viewSafeAreaInsetsDidChange { [super viewSafeAreaInsetsDidChange]; [self setNeedsStatusBarAppearanceUpdate]; }
@end

void mac_turned(void)                                   /* the search screen is upright */
{
    dispatch_async(dispatch_get_main_queue(), ^{
        UIWindowScene *on = s_view.window.windowScene;
        [s_view.window.rootViewController setNeedsUpdateOfSupportedInterfaceOrientations];
        [on requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:mac_up ? UIInterfaceOrientationMaskPortrait : UIInterfaceOrientationMaskLandscape]
                                    errorHandler:^(NSError *e) { fprintf(stderr, "screen: iOS doesn't turn it: %s\n", e.localizedDescription.UTF8String); }];
        [s_view setNeedsLayout];
    });
}

void ios_keys(int want) { dispatch_async(dispatch_get_main_queue(), ^{ [s_view keys:want]; }); }

/* ---- what the deck asks of the app ---- */
void mac_redraw(void)
{
    static _Atomic bool asked;
    if (s_away || atomic_exchange(&asked, true)) return;
    dispatch_async(dispatch_get_main_queue(), ^{ asked = false; if (!s_away) [s_view show]; });
}
void mac_says(bool asleep, bool on);
void mac_says(bool asleep, bool on) { (void)asleep; (void)on; }
void esp_restart(void);
void esp_restart(void) { fprintf(stderr, "restart\n"); exit(0); }

void ios_route_picker(void)                             /* iOS opens it only for a button of its own */
{
    dispatch_async(dispatch_get_main_queue(), ^{
        static AVRoutePickerView *p;
        if (!p) { p = [[AVRoutePickerView alloc] initWithFrame:CGRectMake(-60, 0, 40, 40)]; [s_view addSubview:p]; }
        for (UIView *b in p.subviews) if ([b isKindOfClass:UIButton.class]) { [(UIButton *)b sendActionsForControlEvents:UIControlEventTouchUpInside]; return; }
        fprintf(stderr, "iOS's list of speakers doesn't open\n");
    });
}
#ifdef TD_TAPS
/* Only in an app made with "TAPS=1 sh ios/build.sh", for pictures of it for the manual: it does what a file taps.txt beside its log says, a line each,
 * and then deletes it. tap X Y · hold X Y MS · drag X Y X2 Y2 · wait MS, in the deck's own points. Xcode's devicectl puts the file there */
static void *taps(void *arg)
{
    (void)arg;
    for (;;) {
        usleep(200000);
        FILE *f = fopen("taps.txt", "r");
        if (!f) continue;
        usleep(200000);                                 /* all of it is there by then */
        char l[200];
        int x, y, x2, y2, ms;
        while (fgets(l, sizeof l, f)) {
            if (sscanf(l, "tap %d %d", &x, &y) == 2) { mac_touch(true, x, y); usleep(80000); mac_touch(false, x, y); usleep(400000); }
            else if (sscanf(l, "hold %d %d %d", &x, &y, &ms) == 3) { mac_touch(true, x, y); usleep((useconds_t)ms * 1000); mac_touch(false, x, y); usleep(300000); }
            else if (sscanf(l, "drag %d %d %d %d", &x, &y, &x2, &y2) == 4) {
                for (int i = 0; i <= 20; i++) { mac_touch(true, x + (x2 - x) * i / 20, y + (y2 - y) * i / 20); usleep(15000); }
                usleep(150000);
                mac_touch(false, x2, y2);
                usleep(400000);
            }
            else if (sscanf(l, "wait %d", &ms) == 1) usleep((useconds_t)ms * 1000);
        }
        fclose(f);
        remove("taps.txt");
        fprintf(stderr, "taps: done\n");
    }
    return NULL;
}
#endif
void mac_guide_page(void) { dispatch_async(dispatch_get_main_queue(), ^{ [UIApplication.sharedApplication openURL:[NSURL URLWithString:@"https://" GUIDE_PAGE] options:@{} completionHandler:nil]; }); }
void mac_project_page(void) { dispatch_async(dispatch_get_main_queue(), ^{ [UIApplication.sharedApplication openURL:[NSURL URLWithString:@"https://" ABOUT_PAGE] options:@{} completionHandler:nil]; }); }
void ios_volume(float v)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        static MPVolumeView *p;
        if (!p) { p = [[MPVolumeView alloc] initWithFrame:CGRectMake(-300, 0, 200, 40)]; [s_view addSubview:p]; }       /* while it is there, iOS shows no sign of its own */
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
            for (UIView *b in p.subviews) if ([b isKindOfClass:UISlider.class]) ((UISlider *)b).value = v;
        });
    });
}

/* No sign of the battery: iOS shows it itself. To the deck the phone is plugged in: iOS decides when it sleeps */
bool board_battery_read(board_battery_t *o) { (void)o; return false; }

/* ---- start ---- */
@interface Scene : UIResponder <UIWindowSceneDelegate>
@property (strong, nonatomic) UIWindow *window;
@end
@implementation Scene
- (void)scene:(UIScene *)s willConnectToSession:(UISceneSession *)i options:(UISceneConnectionOptions *)o
{
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)s];
    self.window.rootViewController = [Deck new];
    [self.window makeKeyAndVisible];
    if (o.URLContexts.count) [self scene:s openURLContexts:o.URLContexts];
    for (NSUserActivity *u in o.userActivities) [self scene:s continueUserActivity:u];
}
/* An artist, an album, a song, a tape or a station that the iPhone's search found was tapped (ios/Voice.swift): it plays */
- (void)scene:(UIScene *)s continueUserActivity:(NSUserActivity *)u
{
    void ios_voice_opened(const char *what);
    NSString *what = [u.activityType isEqualToString:CSSearchableItemActionType] ? u.userInfo[CSSearchableItemActivityIdentifier] : nil;
    if ([what isKindOfClass:NSString.class]) ios_voice_opened(what.UTF8String);
}
/* The QR code of another Tape Deck's group, by the Camera app. The link may come from anywhere: only the user joins */
- (void)join:(NSString *)code
{
    uint8_t key[SEAL_KEY];
    char tidy[SHARE_CODE];
    if (!share_code_read(code.UTF8String, key, tidy)) return;
    NSString *good = @(tidy);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        for (int i = 0; !mac_ready; i++) { if (i > 200) return; usleep(100000); }
        ui_wake();
        group_info_t g;
        group_info(&g);
        if ([good isEqualToString:@(g.code)]) { ui_flash("This iPhone is in that group already"); return; }
        const bool leaves = g.state != GROUP_NONE;
        dispatch_async(dispatch_get_main_queue(), ^{
            UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Join this Tape Deck group?"
                message:[NSString stringWithFormat:@"%@\n\nIts Tape Decks will get this iPhone's listening history, and it gets theirs. Only join if the code is from one of yours.%@", good, leaves ? @" This iPhone leaves the group it is in." : @""]
                preferredStyle:UIAlertControllerStyleAlert];
            [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
            [a addAction:[UIAlertAction actionWithTitle:@"Join" style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) { (void)x; td_post(TD_EVT_UI_GROUP, good.UTF8String, strlen(good.UTF8String) + 1); }]];
            [self.window.rootViewController presentViewController:a animated:YES completion:nil];
        });
    });
}
/* That of a board that wants to join. Whoever has the link would get this group's code, so here, too, only the user says yes */
- (void)addBoard:(NSString *)code
{
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        for (int i = 0; !mac_ready; i++) { if (i > 200) return; usleep(100000); }
        ui_wake();
        group_info_t g;
        group_info(&g);
        if (g.state == GROUP_NONE) { ui_flash("Start or join a group first, then add the board"); return; }
        dispatch_async(dispatch_get_main_queue(), ^{
            UIAlertController *a = [UIAlertController alertControllerWithTitle:@"Add this board to your Tape Deck group?"
                message:@"It gets your group's listening history and can play its songs. Only add it if you have just scanned the code on your own board." preferredStyle:UIAlertControllerStyleAlert];
            [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
            [a addAction:[UIAlertAction actionWithTitle:@"Add" style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) { (void)x; ui_flash("Adding the board"); near_add(code.UTF8String); }]];
            [self.window.rootViewController presentViewController:a animated:YES completion:nil];
        });
    });
}
- (void)scene:(UIScene *)s openURLContexts:(NSSet<UIOpenURLContext *> *)c
{
    NSArray<NSURL *> *urls = [c.allObjects valueForKey:@"URL"];
    if (![urls.firstObject.scheme isEqualToString:@"tapedeck"]) { ios_open(urls); return; }
    NSString *link = urls.firstObject.absoluteString;
    if ([link hasPrefix:@BOARD_QR]) { [self addBoard:[link substringFromIndex:strlen(BOARD_QR)]]; return; }
    if ([link hasPrefix:@GROUP_QR]) { [self join:[link substringFromIndex:strlen(GROUP_QR)]]; return; }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{       /* the Live Activity was tapped */
        for (int i = 0; !mac_ready; i++) { if (i > 200) return; usleep(100000); }
        ui_wake();
        ui_show_history();
    });
}
- (void)sceneDidEnterBackground:(UIScene *)s { ios_import_later(); backup_look(); s_away = true; ear_ask(false); if (mac_ready) { ui_away(true); near_away(true); } group_look_out(); }
- (void)sceneWillEnterForeground:(UIScene *)s { s_away = false; if (mac_ready) { ui_away(false); near_away(false); mac_zone_look(); group_look_out(); } }
- (void)sceneDidBecomeActive:(UIScene *)s { if (mac_ready) ui_wake(); dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ ios_sent_look(); }); }
@end

@interface App : UIResponder <UIApplicationDelegate>
@end
/* iOS started the app for work in the background (import.m): no screen comes, and the deck has to run to list songs and print them */
void ios_deck_start(void) { dispatch_async(dispatch_get_main_queue(), ^{ start_deck(); }); }

@implementation App
/* Info.plist only has the ones it starts with */
- (UIInterfaceOrientationMask)application:(UIApplication *)a supportedInterfaceOrientationsForWindow:(UIWindow *)w { return UIInterfaceOrientationMaskLandscape | UIInterfaceOrientationMaskPortrait; }
- (BOOL)application:(UIApplication *)a didFinishLaunchingWithOptions:(NSDictionary *)o
{
    [NSNotificationCenter.defaultCenter addObserverForName:NSSystemTimeZoneDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *m) { (void)m; if (mac_ready) mac_zone_look(); }];
    if (o[UIApplicationLaunchOptionsBluetoothCentralsKey]) { s_for_a_board = true; near_away(true); start_deck(); }
    return YES;
}
@end

int main(int argc, char **argv)
{
    @autoreleasepool {
        mac_zone_start();
        signal(SIGPIPE, SIG_IGN);
        NSString *home = [NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES)[0] stringByAppendingPathComponent:@"Tape Deck"];
        [NSFileManager.defaultManager createDirectoryAtPath:home withIntermediateDirectories:YES attributes:nil error:nil];
        if (![NSFileManager.defaultManager changeCurrentDirectoryPath:home]) return 1;
        strlcpy(ios_docs, [NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES)[0] fileSystemRepresentation], sizeof ios_docs);
        freopen("log.txt", "w", stderr);
        setvbuf(stderr, NULL, _IOLBF, 0);
        ios_files_start();
        backup_start(ios_docs);
        ios_devices_start();
        ios_import_start();
        ios_voice_index();
#ifdef TD_TAPS
        { pthread_t id; pthread_create(&id, NULL, taps, NULL); }
#endif
        mac_remote_start();
        ios_nearby_start();
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(App.class));
    }
}
