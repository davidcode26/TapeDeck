/* Tape Deck Sim for the iPhone: the display, the finger, the phone's battery. The deck runs in threads of its own, app_main() as on
 * the board. What the phone's screen is longer than the board's, the deck's pages use. */
#import <AVKit/AVKit.h>
#import <MediaPlayer/MediaPlayer.h>
#import <UIKit/UIKit.h>
#include "app/app_state.h"
#include "rec/recorder.h"
#include "audio/ear.h"
#include "net/group.h"
#include "app/app_events.h"
#include "ios.h"
#include "mac.h"
#include "board/board.h"
#include "ui/ui.h"
#include "ui/ui_about.h"
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>

int ui_width = 800;
_Atomic bool mac_ready;
void app_main(void);

@interface DeckView : UIView
@end
@interface Deck : UIViewController
@end
static DeckView *s_view;
static _Atomic bool s_away = true;                      /* not in front: iOS ends apps that go on drawing there */

/* iOS stops the whole app soon after it has left the screen, unless it has sound going in or out. Until then it stays in its group: what it
 * wrote last has some seconds to get to the others. Then it says goodbye, or they would go on calling it. Once a second, on the main thread */
static void group_look_out(void)
{
    static int quiet;
    static UIBackgroundTaskIdentifier more;
    static bool has;
    void (^enough)(void) = ^{ if (has) { has = false; [UIApplication.sharedApplication endBackgroundTask:more]; } };
    if (!mac_ready) return;
    const deck_state_t st = app_state_get();
    if (!s_away || st == DECK_PLAYING || st == DECK_RECORDING || recorder_radio() || ear_listening()) { quiet = 0; group_rest(false); enough(); return; }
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
static bool s_wide;                                     /* its width is settled */
void ios_start(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!s_wide) {
            const NSInteger w = [NSUserDefaults.standardUserDefaults integerForKey:@"wide"];
            if (w >= 800 && w <= LCD_MOST) ui_width = (int)w;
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
    CALayer *__strong *all[] = { &_left, &_right, &_mid };
    for (int i = 0; i < 3; i++) {
        *all[i] = [CALayer layer];
        (*all[i]).actions = @{ @"contents": NSNull.null, @"bounds": NSNull.null, @"position": NSNull.null };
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
    if (s.width <= s.height) return;                    /* it is still being turned */
    const UIEdgeInsets in = self.safeAreaInsets;
    const CGFloat room = s.width - 2 * MAX(in.left, in.right);
    if (!s_wide) {
        const int w = (int)(LCD_H * room / s.height) & ~1;
        ui_width = w < 800 ? 800 : w > LCD_MOST ? LCD_MOST : w;
        s_wide = true;
        [NSUserDefaults.standardUserDefaults setInteger:ui_width forKey:@"wide"];
    }
    const CGFloat k = MIN(s.height / LCD_H, room / ui_width), w = ui_width * k, h = LCD_H * k, x = (s.width - w) / 2, y = (s.height - h) / 2;
    _mid.frame = CGRectMake(x, y, w, h);
    _left.frame = CGRectMake(0, y, x, h);
    _right.frame = CGRectMake(x + w, y, s.width - x - w, h);
    _left.contentsRect = CGRectMake(0, 0, 1.0 / ui_width, 1);
    _right.contentsRect = CGRectMake(1 - 1.0 / ui_width, 0, 1.0 / ui_width, 1);
    if (_started) return;
    _started = true;
    fprintf(stderr, "screen: %.0f x %.0f points, %.0f of them beside the camera; the deck is %d wide\n", s.width, s.height, MAX(in.left, in.right), ui_width);
    start_deck();
    if (!ios_new) return;                               /* the first time, what this is */
    [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *t) {
        if (!mac_ready) return;
        [t invalidate];
        board_display_lock(0);
        ui_about_open(lv_screen_active(), mac_project_page);
        board_display_unlock();
    }];
}
- (void)show
{
    id i = nil;
    if (mac_lit) {
        CGColorSpaceRef s = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CFDataRef d = CFDataCreate(NULL, (const UInt8 *)mac_screen, ui_width * LCD_H * 4);
        CGDataProviderRef p = CGDataProviderCreateWithCFData(d);
        i = CFBridgingRelease(CGImageCreate((size_t)ui_width, LCD_H, 8, 32, (size_t)ui_width * 4, s, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, p, NULL, false, kCGRenderingIntentDefault));
        CGDataProviderRelease(p); CFRelease(d); CGColorSpaceRelease(s);
    }
    _mid.contents = _left.contents = _right.contents = i;
}
- (void)touch:(BOOL)down
{
    const CGPoint p = [_finger locationInView:self];
    const CGFloat k = ui_width / _mid.frame.size.width;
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
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeTop; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
@end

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

/* The phone's battery, for the sign in the corner. To the deck it is plugged in: iOS decides when the phone sleeps. */
static _Atomic int s_percent = -1;
static _Atomic bool s_charging;
static void read_battery(void)
{
    UIDevice *d = UIDevice.currentDevice;
    s_percent = d.batteryLevel < 0 ? -1 : (int)lroundf(d.batteryLevel * 100);
    s_charging = d.batteryState == UIDeviceBatteryStateCharging;
}
bool board_battery_read(board_battery_t *o)
{
    if (s_percent < 0) return false;
    *o = (board_battery_t){ .percent = (uint8_t)s_percent, .charging = s_charging };
    return true;
}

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
- (void)scene:(UIScene *)s openURLContexts:(NSSet<UIOpenURLContext *> *)c
{
    NSArray<NSURL *> *urls = [c.allObjects valueForKey:@"URL"];
    if (![urls.firstObject.scheme isEqualToString:@"tapedeck"]) { ios_open(urls); return; }
    NSString *link = urls.firstObject.absoluteString;
    if ([link hasPrefix:@GROUP_QR]) { [self join:[link substringFromIndex:strlen(GROUP_QR)]]; return; }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{       /* the Live Activity was tapped */
        for (int i = 0; !mac_ready; i++) { if (i > 200) return; usleep(100000); }
        ui_wake();
        ui_show_history();
    });
}
- (void)sceneDidEnterBackground:(UIScene *)s { s_away = true; if (mac_ready) ui_away(true); group_look_out(); }
- (void)sceneWillEnterForeground:(UIScene *)s { s_away = false; if (mac_ready) { ui_away(false); mac_zone_look(); group_look_out(); } }
- (void)sceneDidBecomeActive:(UIScene *)s { if (mac_ready) { ui_wake(); ios_scan_soon(); } }
@end

@interface App : UIResponder <UIApplicationDelegate>
@end
@implementation App
- (BOOL)application:(UIApplication *)a didFinishLaunchingWithOptions:(NSDictionary *)o
{
    UIDevice.currentDevice.batteryMonitoringEnabled = YES;
    for (NSString *n in @[UIDeviceBatteryLevelDidChangeNotification, UIDeviceBatteryStateDidChangeNotification])
        [NSNotificationCenter.defaultCenter addObserverForName:n object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *m) { read_battery(); }];
    [NSNotificationCenter.defaultCenter addObserverForName:NSSystemTimeZoneDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *m) { (void)m; if (mac_ready) mac_zone_look(); }];
    read_battery();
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
        ios_devices_start();
        mac_remote_start();
        ios_nearby_start();
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(App.class));
    }
}
