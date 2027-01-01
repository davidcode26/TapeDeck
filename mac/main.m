/* The deck as a Mac app: the window, the menus and the card. The deck runs in threads of its own, app_main() as on the board. */
#import <AVFoundation/AVFoundation.h>
#import <Cocoa/Cocoa.h>
#include "mac.h"
#include "board/board.h"
#include "ui/ui.h"
#include "ui/ui_about.h"
#include "app/app_state.h"
#include "rec/recorder.h"
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <time.h>

void app_main(void);
void esp_restart(void);

#define RIM      14                                     /* round the display; the board's LED is in it */
#define BUTTONS  23                                     /* points: the window's own three have so much above the display, right over the deck's name */
#define BAR      56                                     /* the deck's bar at the top of most pages: the window is dragged by it */
#define WIDE_MM  93.65                                  /* the display: 4.3 inches across, 5 : 3 */

@interface DeckView : NSView
- (bool)pressed:(NSEvent *)e;
@end
static DeckView *s_view;
static NSArray<NSString *> *s_args = @[];              /* for a script: the folder */
static CGFloat s_top = 2 * RIM;                         /* BUTTONS, in the deck's pixels */
static bool s_over;                                     /* files are being held over it */

static void draw(CGContextRef c, CGRect at)
{
    if (!mac_lit) { CGContextSetGrayFillColor(c, 0, 1); CGContextFillRect(c, at); return; }
    CGColorSpaceRef s = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CFDataRef d = CFDataCreate(NULL, (const UInt8 *)mac_screen, sizeof mac_screen);
    CGDataProviderRef p = CGDataProviderCreateWithCFData(d);
    CGImageRef i = CGImageCreate(LCD_W, LCD_H, 8, 32, LCD_W * 4, s, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little, p, NULL, false, kCGRenderingIntentDefault);
    CGContextDrawImage(c, at, i);
    CGImageRelease(i); CGDataProviderRelease(p); CFRelease(d); CGColorSpaceRelease(s);
}

@implementation DeckView                                /* its bounds are the deck's pixels, however large it is */
- (void)frame:(CADisplayLink *)l { (void)l; mac_frame(); }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { return YES; }
- (void)drawRect:(NSRect)r
{
    [[NSColor colorWithWhite:0.07 alpha:1] setFill];
    NSRectFill(self.bounds);
    if (mac_lit) {                                      /* the bar goes on to the top of the window */
        NSColor *(^of)(int) = ^(int at) { const uint32_t p = mac_screen[at]; return [NSColor colorWithSRGBRed:(p >> 16 & 255) / 255.0 green:(p >> 8 & 255) / 255.0 blue:(p & 255) / 255.0 alpha:1]; };
        [of(LCD_W / 2) setFill];
        NSRectFill(NSMakeRect(0, LCD_H + RIM, LCD_W + 2 * RIM, s_top));
        for (int y = 0; y < BAR; y++) {                 /* and to both sides */
            [of(y * LCD_W) setFill];
            NSRectFill(NSMakeRect(0, LCD_H + RIM - BAR, LCD_W + 2 * RIM, BAR - y));
        }
    }
    CGContextRef c = NSGraphicsContext.currentContext.CGContext;
    const CGFloat k = CGContextGetCTM(c).a;             /* the screen's pixels for one of the deck's */
    CGContextSetInterpolationQuality(c, k == round(k) ? kCGInterpolationNone : kCGInterpolationHigh);
    draw(c, CGRectMake(RIM, RIM, LCD_W, LCD_H));
    if (s_over) { [[NSColor colorWithRed:1 green:0.7 blue:0.26 alpha:1] setStroke]; NSBezierPath *b = [NSBezierPath bezierPathWithRect:NSInsetRect(self.bounds, 5, 5)]; b.lineWidth = 6; [b stroke]; }
    [(mac_led ? NSColor.redColor : [NSColor colorWithWhite:0.2 alpha:1]) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(LCD_W + RIM - 14, LCD_H + RIM + s_top / 2 - 3, 6, 6)] fill];
}
- (void)touch:(NSEvent *)e down:(BOOL)down
{
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    mac_touch(down, (int)p.x - RIM, LCD_H - 1 - ((int)p.y - RIM));
}
/* On the bar it is only a touch once it is clear that the window isn't dragged by it: let go without moving, or held */
- (bool)pressed:(NSEvent *)e                            /* false: it is over already */
{
    const NSPoint p = e.locationInWindow;
    if ([self convertPoint:p fromView:nil].y < LCD_H + RIM - BAR) { [self touch:e down:YES]; return true; }
    NSDate *held = [NSDate dateWithTimeIntervalSinceNow:0.3];
    for (NSEvent *n; (n = [self.window nextEventMatchingMask:NSEventMaskLeftMouseUp | NSEventMaskLeftMouseDragged untilDate:held inMode:NSEventTrackingRunLoopMode dequeue:YES]); ) {
        if (n.type == NSEventTypeLeftMouseUp) {
            [self touch:e down:YES];
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 80 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ [self touch:e down:NO]; });
            return false;
        }
        if (hypot(n.locationInWindow.x - p.x, n.locationInWindow.y - p.y) > 3) { [self.window performWindowDragWithEvent:e]; return false; }
    }
    [self touch:e down:YES];
    return true;
}
- (void)mouseDragged:(NSEvent *)e { [self touch:e down:YES]; }
- (void)mouseUp:(NSEvent *)e { [self touch:e down:NO]; }
- (BOOL)acceptsFirstResponder { return YES; }
- (void)over:(bool)on { s_over = on; self.needsDisplay = YES; }
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)i
{
    if (![i.draggingPasteboard canReadObjectForClasses:@[NSURL.class] options:@{ NSPasteboardURLReadingFileURLsOnlyKey: @YES }]) return NSDragOperationNone;
    [self over:true];
    return NSDragOperationCopy;
}
- (void)draggingExited:(id<NSDraggingInfo>)i { [self over:false]; }
- (void)draggingEnded:(id<NSDraggingInfo>)i { [self over:false]; }
- (BOOL)performDragOperation:(id<NSDraggingInfo>)i { return mac_drop(i.draggingPasteboard); }
- (void)keyDown:(NSEvent *)e
{
    if (e.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) { [super keyDown:e]; return; }
    NSString *s = e.characters;
    for (NSUInteger i = 0; i < s.length; i++) {
        const unichar c = [s characterAtIndex:i];
        if (c == NSDeleteCharacter || c == NSBackspaceCharacter) mac_key(KEY_BACK);
        else if (c == NSDeleteFunctionKey) mac_key(KEY_DEL);
        else if (c == NSCarriageReturnCharacter || c == NSEnterCharacter) mac_key(KEY_ENTER);
        else if (c == NSLeftArrowFunctionKey) mac_key(KEY_LEFT);
        else if (c == NSRightArrowFunctionKey) mac_key(KEY_RIGHT);
        else if (c == KEY_TAB || c == KEY_ESC || (c >= ' ' && c < 127)) mac_key(c);
    }
}
- (void)scrollWheel:(NSEvent *)e
{
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    const CGFloat k = e.hasPreciseScrollingDeltas ? self.bounds.size.width / self.frame.size.width : 30;        /* a wheel counts lines */
    const NSEventPhase f = e.phase;
    const mac_two_t what = f & (NSEventPhaseBegan | NSEventPhaseMayBegin) ? TWO_DOWN : f & (NSEventPhaseEnded | NSEventPhaseCancelled) ? TWO_UP : f ? TWO_MOVE : e.momentumPhase ? TWO_COAST : TWO_WHEEL;
    mac_scroll(what, (int)p.x - RIM, LCD_H - 1 - ((int)p.y - RIM), (float)(e.scrollingDeltaX * k), (float)(e.scrollingDeltaY * k));
}
@end

/* Its title bar is there but not seen: the display goes on under it, and what is clicked there is the deck's */
@interface DeckWindow : NSWindow
@end
@implementation DeckWindow
- (void)sendEvent:(NSEvent *)e
{
    static bool ours;                                   /* AppKit sends the rest of a click only to whom it sent its beginning */
    if (ours && e.type == NSEventTypeLeftMouseDragged) { [s_view mouseDragged:e]; return; }
    if (ours && e.type == NSEventTypeLeftMouseUp) { ours = false; [s_view mouseUp:e]; return; }
    if (e.type == NSEventTypeLeftMouseDown && NSPointInRect(e.locationInWindow, s_view.frame)) {
        bool button = false;
        for (NSWindowButton b = NSWindowCloseButton; b <= NSWindowZoomButton; b++) {
            NSButton *is = [self standardWindowButton:b];
            button |= is && NSPointInRect([is convertPoint:e.locationInWindow fromView:nil], NSInsetRect(is.bounds, -2, -2));
        }
        if (!button) { [self makeFirstResponder:s_view]; if (!self.keyWindow) { [NSApp activate]; [self makeKeyAndOrderFront:nil]; } ours = [s_view pressed:e]; return; }
    }
    [super sendEvent:e];
}
@end

/* As large as the real one, on whatever screen the window is. What a screen measures it says itself; a few (projectors) don't,
 * and then it's a point a pixel. */
static void size_window(void)
{
    NSScreen *on = s_view.window.screen ?: NSScreen.mainScreen;
    const double mm = CGDisplayScreenSize([on.deviceDescription[@"NSScreenNumber"] unsignedIntValue]).width, k = mm > 0 ? WIDE_MM * on.frame.size.width / mm / UI_W : 1;
    NSWindow *w = s_view.window;
    const NSPoint top = NSMakePoint(NSMinX(w.frame), NSMaxY(w.frame));
    s_top = BUTTONS / k;
    [w setContentSize:NSMakeSize(round((LCD_W + 2 * RIM) * k), round((LCD_H + RIM + s_top) * k))];
    [w setFrameTopLeftPoint:top];
    const NSRect f = w.frame, all = on.visibleFrame;
    if (NSMinY(f) < NSMinY(all) && NSHeight(f) <= NSHeight(all)) [w setFrameOrigin:NSMakePoint(NSMinX(f), NSMinY(all))];       /* upright it is longer */
    s_view.bounds = NSMakeRect(0, 0, LCD_W + 2 * RIM, LCD_H + RIM + s_top);
    s_view.needsDisplay = YES;
}

void mac_turned(void) { dispatch_async(dispatch_get_main_queue(), ^{ size_window(); }); }

void mac_guide_page(void) { dispatch_async(dispatch_get_main_queue(), ^{ [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"https://" GUIDE_PAGE]]; }); }
void mac_project_page(void) { dispatch_async(dispatch_get_main_queue(), ^{ [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"https://" ABOUT_PAGE]]; }); }

void mac_bluetooth_settings(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        const bool ok = [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.BluetoothSettings"]];
        fprintf(stderr, "mac: %s\n", ok ? "Bluetooth settings" : "macOS doesn't open its Bluetooth settings");
    });
}

void mac_redraw(void)
{
    static _Atomic bool asked;
    if (atomic_exchange(&asked, true)) return;
    dispatch_async(dispatch_get_main_queue(), ^{ asked = false; s_view.needsDisplay = YES; });
}

/* that it sleeps, which only a script's pretended battery makes it do, is in the window's title; that its Wi-Fi is on isn't */
void mac_says(bool asleep, bool on);
void mac_says(bool asleep, bool on)
{
    if (!asleep) return;
    dispatch_async(dispatch_get_main_queue(), ^{
        s_view.window.title = on ? @"Tape Deck — asleep" : @"Tape Deck";
    });
}

/* ---- the card ---- */
void mac_card_in_use(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        NSAlert *a = [NSAlert new];
        a.messageText = @"Tape Deck is open already";
        a.informativeText = @"Two at once would write over each other's library.";
        [a runModal];
        [NSApp terminate:nil];
    });
}
void mac_again(void)                                    /* starts the app anew */
{
    NSWorkspaceOpenConfiguration *c = [NSWorkspaceOpenConfiguration configuration];
    c.createsNewApplicationInstance = YES;
    c.arguments = s_args;
    [NSWorkspace.sharedWorkspace openApplicationAtURL:NSBundle.mainBundle.bundleURL configuration:c completionHandler:^(NSRunningApplication *a, NSError *e) {
        if (!a) fprintf(stderr, "can't start again: %s\n", e.localizedDescription.UTF8String);
        dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    }];
}
void mac_first_songs(void)                              /* what build.sh has put into the app */
{
    NSString *from = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Library"];
    int n = 0;
    for (NSString *f in [NSFileManager.defaultManager enumeratorAtPath:from])
        if (f.pathExtension.length && mac_card_put([from stringByAppendingPathComponent:f].fileSystemRepresentation, [@"/sdcard/TapeDeck/Library/" stringByAppendingString:f].precomposedStringWithCanonicalMapping.UTF8String)) n++;
    fprintf(stderr, "a new folder, with %d songs in it\n", n);
}

/* ---- the mic mode ----
 * macOS lets the user choose one for each app that listens, and an app can only read it. Voice Isolation takes
 * music away; the others don't. Said once each time it is chosen. */
static _Atomic int s_pretend = -1;                      /* a script's; it needs no microphone for that */
static void mic_mode(void)
{
    static NSAlert *up;
    static bool said;
    const AVCaptureMicrophoneMode m = s_pretend >= 0 ? (AVCaptureMicrophoneMode)s_pretend : AVCaptureDevice.preferredMicrophoneMode;
    if (m != AVCaptureMicrophoneModeVoiceIsolation) {
        if (up) [s_view.window endSheet:up.window returnCode:NSModalResponseCancel];
        said = false;
        return;
    }
    if (said || up || (!mac_mics && s_pretend < 0) || s_view.window.attachedSheet) return;
    said = true;
    up = [NSAlert new];
    up.messageText = @"The microphone is on Voice Isolation";
#ifdef TD_STORE
    up.informativeText = @"Tape Deck may not recognize music that way. Choose Standard in the Mic Mode menu.";
#else
    up.informativeText = @"Tape Deck may not recognize music that way, and recordings can sound wrong. Choose Standard in the Mic Mode menu.";
#endif
    [up addButtonWithTitle:@"Open Mic Mode Menu"];
    [up addButtonWithTitle:@"Not Now"];
    if (mac_scripted) fprintf(stderr, "warned: %s\n", up.messageText.UTF8String);
    [up beginSheetModalForWindow:s_view.window completionHandler:^(NSModalResponse r) {
        up = nil;
        if (r == NSAlertFirstButtonReturn) [AVCaptureDevice showSystemUserInterface:AVCaptureSystemUserInterfaceMicrophoneModes];
        if (mac_scripted) fprintf(stderr, "warning closed\n");
    }];
}

/* "Tape Deck --script [FOLDER]" does what its standard input says, a line each: tap X Y · hold X Y MS · drag X Y X2 Y2 · wait MS ·
 * scroll X Y DX DY (two fingers) · type WORDS · key N (mac.h) · picture NAME · menu TITLE · ticks (what is ticked in the menus) · title (the window's) · click X Y, pull X Y X2 Y2 (with the mouse) · window FILE (a picture of all of it) · covers (one was found) · heard (a click on the song's title in the menu bar) · drop PATH · answer N (to questions from here on: the button, 0 the first) · format GB (without asking) · battery PERCENT in|out · boot · quit. In the display's coordinates. A picture goes to standard output,
 * its name and the pixels in base64: the sandbox lets the app write nowhere else. mac/click.py makes files of them. */
static void *script(void *arg)
{
    (void)arg;
    char l[400], f[300];
    while (fgets(l, sizeof l, stdin)) {
        int x, y, x2, y2, ms;
        if (sscanf(l, "tap %d %d", &x, &y) == 2) { mac_touch(true, x, y); usleep(80000); mac_touch(false, x, y); usleep(400000); }
        else if (sscanf(l, "hold %d %d %d", &x, &y, &ms) == 3) { mac_touch(true, x, y); usleep((useconds_t)ms * 1000); mac_touch(false, x, y); usleep(300000); }
        else if (sscanf(l, "drag %d %d %d %d", &x, &y, &x2, &y2) == 4) {
            for (int i = 0; i <= 20; i++) { mac_touch(true, x + (x2 - x) * i / 20, y + (y2 - y) * i / 20); usleep(15000); }
            usleep(150000);
            mac_touch(false, x2, y2);
            usleep(500000);
        }
        else if (sscanf(l, "scroll %d %d %d %d", &x, &y, &x2, &y2) == 4) {
            mac_scroll(TWO_DOWN, x, y, 0, 0);
            for (int i = 0; i < 15; i++) { mac_scroll(TWO_MOVE, x, y, (float)x2 / 15, (float)y2 / 15); usleep(12000); }
            mac_scroll(TWO_UP, x, y, 0, 0);
            usleep(700000);
        }
        else if (sscanf(l, "type %299[^\n]", f) == 1) { for (char *c = f; *c; c++) mac_key((uint8_t)*c); usleep(300000); }
        else if (sscanf(l, "key %d", &x) == 1) { mac_key((uint32_t)x); usleep(300000); }
        else if (!strncmp(l, "title", 5)) dispatch_sync(dispatch_get_main_queue(), ^{ fprintf(stderr, "title: %s\n", s_view.window.title.UTF8String); });
        else if (!strncmp(l, "remote", 6)) mac_remote_start();
        else if (sscanf(l, "press %d", &x) == 1) { mac_remote_press(x); usleep(500000); }
        else if (sscanf(l, "wait %d", &ms) == 1) usleep((useconds_t)ms * 1000);
        else if (sscanf(l, "picture %299[^\n]", f) == 1) {
            NSData *d = mac_lit ? [NSData dataWithBytes:mac_screen length:sizeof mac_screen] : [NSMutableData dataWithLength:sizeof mac_screen];
            printf("%s %s\n", f, [d base64EncodedStringWithOptions:0].UTF8String);
            fflush(stdout);
        }
        else if (sscanf(l, "menu %299[^\n]", f) == 1) { NSString *title = @(f); dispatch_sync(dispatch_get_main_queue(), ^{
            for (NSMenuItem *top in NSApp.mainMenu.itemArray) {
                const NSInteger at = [top.submenu indexOfItemWithTitle:title];
                if (at >= 0) { [top.submenu performActionForItemAtIndex:at]; return; }
            }
            fprintf(stderr, "no such menu: %s\n", title.UTF8String);
        }); }
        else if (!strncmp(l, "ticks", 5)) dispatch_sync(dispatch_get_main_queue(), ^{
            for (NSMenuItem *top in NSApp.mainMenu.itemArray) {
                [top.submenu update];
                for (NSMenuItem *i in top.submenu.itemArray) if (i.state) fprintf(stderr, "ticked: %s\n", i.title.UTF8String);
            }
            fprintf(stderr, "ticked: that is all\n");
        });
        else if (sscanf(l, "drop %299[^\n]", f) == 1) {
            NSPasteboard *p = [NSPasteboard pasteboardWithUniqueName];
            [p writeObjects:@[[NSURL fileURLWithPath:@(f)]]];
            if (!mac_drop(p)) fprintf(stderr, "nothing to drop: %s\n", f);
            [p releaseGlobally];
        }
        else if (sscanf(l, "answer %d", &x) == 1) mac_answer = x;
        else if (sscanf(l, "battery %d %299s", &x, f) == 2) mac_battery(x, !strcmp(f, "in"));
        else if (sscanf(l, "micmode %d", &x) == 1) s_pretend = x;
        else if (sscanf(l, "click %d %d", &x, &y) == 2) dispatch_sync(dispatch_get_main_queue(), ^{       /* a mouse, not a touch: through the window */
            NSWindow *w = s_view.window;
            const NSPoint p = [s_view convertPoint:NSMakePoint(x + RIM, LCD_H - 1 - y + RIM) toView:nil];
            NSEvent *(^of)(NSEventType) = ^(NSEventType t) { return [NSEvent mouseEventWithType:t location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:w.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1]; };
            NSEvent *up = of(NSEventTypeLeftMouseUp);
            if (y < BAR) { [NSApp postEvent:up atStart:NO]; [w sendEvent:of(NSEventTypeLeftMouseDown)]; return; }
            [w sendEvent:of(NSEventTypeLeftMouseDown)];
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ [w sendEvent:up]; });
        });
        else if (sscanf(l, "pull %d %d %d %d", &x, &y, &x2, &y2) == 4) {       /* the same, and it moves before it lets go */
            for (int i = 0; i <= 11; i++) {
                const int px = x + (x2 - x) * MIN(i, 10) / 10, py = y + (y2 - y) * MIN(i, 10) / 10;
                dispatch_sync(dispatch_get_main_queue(), ^{
                    NSWindow *w = s_view.window;
                    [w sendEvent:[NSEvent mouseEventWithType:i == 0 ? NSEventTypeLeftMouseDown : i == 11 ? NSEventTypeLeftMouseUp : NSEventTypeLeftMouseDragged location:[s_view convertPoint:NSMakePoint(px + RIM, LCD_H - 1 - py + RIM) toView:nil]
                                               modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:w.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1]];
                });
                usleep(40000);
            }
        }
        else if (sscanf(l, "window %299[^\n]", f) == 1) { NSString *to = @(f); dispatch_sync(dispatch_get_main_queue(), ^{      /* a picture of it with its buttons, into that file */
            NSView *all = s_view.window.contentView.superview;
            NSBitmapImageRep *r = [all bitmapImageRepForCachingDisplayInRect:all.bounds];
            [all cacheDisplayInRect:all.bounds toBitmapImageRep:r];
            [[r representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:to atomically:YES];
        }); }
        else if (!strncmp(l, "covers", 6)) td_post(TD_EVT_COVERS, NULL, 0);
        else if (!strncmp(l, "heard", 5)) dispatch_sync(dispatch_get_main_queue(), ^{
#ifdef TD_NEARBY
            ios_nearby_click();
#endif
        });
        else if (!strncmp(l, "boot", 4)) mac_boot_button(false);
        else if (!strncmp(l, "quit", 4)) break;
    }
    dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    return NULL;
}

/* ---- menus ---- */
static bool recording(void) { return app_state_get() == DECK_RECORDING || recorder_radio(); }
@interface App : NSObject <NSApplicationDelegate, NSWindowDelegate, NSMenuItemValidation>
@end
@implementation App
- (void)windowDidChangeScreen:(NSNotification *)n { size_window(); }
- (void)about:(id)x
{
    if (!mac_ready) return;
    ui_wake();
    board_display_lock(0);
    ui_about_open(lv_screen_active(), mac_project_page, mac_guide_page);
    board_display_unlock();
}
/* The volume keys of the keyboard are for the output that macOS uses, and the deck's may be another one */
- (void)louder:(id)s { if (mac_ready) td_key(TD_KEY_VOL_UP, false); }
- (void)quieter:(id)s { if (mac_ready) td_key(TD_KEY_VOL_DOWN, false); }
- (void)showMusic:(id)s { mac_show_folder(); }
- (void)picture:(id)s
{
    NSBitmapImageRep *r = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:LCD_W pixelsHigh:LCD_H bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                             colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    draw([NSGraphicsContext graphicsContextWithBitmapImageRep:r].CGContext, CGRectMake(0, 0, LCD_W, LCD_H));
    NSDateFormatter *f = [NSDateFormatter new];
    f.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    f.dateFormat = @"yyyy-MM-dd 'at' HH.mm.ss";
    NSString *dir = [NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"Pictures"];
    NSString *file = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@"Tape Deck %@.png", [f stringFromDate:NSDate.date]]];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    if ([[r representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES]) [NSWorkspace.sharedWorkspace selectFile:file inFileViewerRootedAtPath:@""];
    else NSBeep();
}
- (void)useFolder:(id)s { mac_pick_folder(); }
- (BOOL)validateMenuItem:(NSMenuItem *)i { return i.action != @selector(useFolder:) || !recording(); }
- (void)applicationWillTerminate:(NSNotification *)n
{
#ifdef TD_NEARBY
    ios_nearby_quit();
#endif
    mac_drop_end();
}
- (void)application:(NSApplication *)a openURLs:(NSArray<NSURL *> *)urls       /* the Live Activity was clicked */
{
    if (![urls.firstObject.absoluteString isEqualToString:@"tapedeck:history"]) return;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        for (int i = 0; !mac_ready; i++) { if (i > 200) return; usleep(100000); }
        ui_wake();
        ui_show_history();
    });
}
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)a { return YES; }
@end

static NSMenu *menu(NSString *title)
{
    NSMenuItem *i = [NSApp.mainMenu addItemWithTitle:title action:nil keyEquivalent:@""];
    i.submenu = [[NSMenu alloc] initWithTitle:title];
    return i.submenu;
}

void esp_restart(void)
{
    fprintf(stderr, "restart\n");
    dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    for (;;) pause();
}

static void *deck(void *arg) { (void)arg; app_main(); return NULL; }

int main(int argc, const char **argv)
{
    @autoreleasepool {
        mac_zone_start();
        [NSNotificationCenter.defaultCenter addObserverForName:NSSystemTimeZoneDidChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *m) { (void)m; if (mac_ready) mac_zone_look(); }];
        signal(SIGPIPE, SIG_IGN);

        NSString *home = argc > 2 ? @(argv[2]) : [NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES)[0] stringByAppendingPathComponent:@"Tape Deck"];
        [NSFileManager.defaultManager createDirectoryAtPath:home withIntermediateDirectories:YES attributes:nil error:nil];
        if (![NSFileManager.defaultManager changeCurrentDirectoryPath:home]) return 1;
        if (argc > 2) { s_args = @[@"--in", home]; mac_home_given = true; }
        const bool scripted = argc > 1 && !strcmp(argv[1], "--script");
        mac_scripted = scripted;
        if (!scripted) freopen("log.txt", "w", stderr);
        setvbuf(stderr, NULL, _IOLBF, 0);

        [NSApplication sharedApplication];
#ifdef TD_NEARBY
        if (!scripted) { void ios_voice_index(void); ios_voice_index(); }       /* ios/Voice.swift: what the library has, for Siri */
#endif
        NSApp.activationPolicy = NSApplicationActivationPolicyRegular;
        App *app = [App new];
        NSApp.delegate = app;
        NSApp.mainMenu = [NSMenu new];
        NSMenu *m = menu(@"Tape Deck");
        [m addItemWithTitle:@"About Tape Deck" action:@selector(about:) keyEquivalent:@""];
        [m addItem:NSMenuItem.separatorItem];
        [m addItemWithTitle:@"Hide" action:@selector(hide:) keyEquivalent:@"h"];
        [m addItemWithTitle:@"Quit Tape Deck" action:@selector(terminate:) keyEquivalent:@"q"];
        m = menu(@"Music");
        [m addItemWithTitle:@"Volume Up" action:@selector(louder:) keyEquivalent:[NSString stringWithFormat:@"%C", (unichar)NSUpArrowFunctionKey]];
        [m addItemWithTitle:@"Volume Down" action:@selector(quieter:) keyEquivalent:[NSString stringWithFormat:@"%C", (unichar)NSDownArrowFunctionKey]];
        [m addItem:NSMenuItem.separatorItem];
        [m addItemWithTitle:@"Choose the Music Folder…" action:@selector(useFolder:) keyEquivalent:@"f"];
        [m addItemWithTitle:@"Show the Music Folder in the Finder" action:@selector(showMusic:) keyEquivalent:@"o"];
#ifndef TD_STORE
        [m addItem:NSMenuItem.separatorItem];
        [m addItemWithTitle:@"Take a Picture" action:@selector(picture:) keyEquivalent:@"s"];
#endif
        for (NSMenuItem *top in NSApp.mainMenu.itemArray) for (NSMenuItem *i in top.submenu.itemArray) if ([app respondsToSelector:i.action]) i.target = app;

        const NSRect r = NSMakeRect(0, 0, LCD_W + 2 * RIM, LCD_H + 2 * RIM);
        NSWindow *w = [[DeckWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskFullSizeContentView | NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO];
        w.title = @"Tape Deck";
        w.titleVisibility = NSWindowTitleHidden;
        w.titlebarAppearsTransparent = YES;
        w.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
        w.releasedWhenClosed = NO;
        w.contentView = s_view = [[DeckView alloc] initWithFrame:r];
        CADisplayLink *l = [s_view displayLinkWithTarget:s_view selector:@selector(frame:)];       /* rests while the window can't be seen */
        l.preferredFrameRateRange = CAFrameRateRangeMake(60, 60, 60);
        [l addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        [s_view registerForDraggedTypes:@[NSPasteboardTypeFileURL]];
        size_window();
        [w center];
        fprintf(stderr, "window: %.0f points wide\n", w.frame.size.width);
        w.delegate = app;
        [w makeFirstResponder:s_view];
        [w makeKeyAndOrderFront:nil];
        [NSApp activate];

        pthread_t id;
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 1 << 20);
        pthread_create(&id, &a, deck, NULL);
        if (scripted) pthread_create(&id, &a, script, NULL); else mac_remote_start();
#ifdef TD_NEARBY
        if (!scripted || getenv("TD_NEARBY")) ios_nearby_start();
#endif
        [NSTimer scheduledTimerWithTimeInterval:2 repeats:YES block:^(NSTimer *t) { (void)t; mic_mode(); }];
        [NSApp run];
    }
    return 0;
}
