/* The deck as a Mac app: the window, the menus and the card. The deck runs in threads of its own, app_main() as on the board. */
#import <AVFoundation/AVFoundation.h>
#import <Cocoa/Cocoa.h>
#include "mac.h"
#include "board/board.h"
#include "ui/ui.h"
#include "ui/ui_about.h"
#include "drives.h"
#include "app/app_state.h"
#include "rec/recorder.h"
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <time.h>

void app_main(void);
void esp_restart(void);

#define RIM      14                                     /* round the display; the board's LED is in it */
#define WIDE_MM  93.65                                  /* the display: 4.3 inches across, 5 : 3 */

@interface DeckView : NSView
@end
static DeckView *s_view;
static NSArray<NSString *> *s_args = @[];              /* for a script: the folder */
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
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)e { return YES; }
- (void)drawRect:(NSRect)r
{
    [[NSColor colorWithWhite:0.07 alpha:1] setFill];
    NSRectFill(self.bounds);
    CGContextRef c = NSGraphicsContext.currentContext.CGContext;
    const CGFloat k = CGContextGetCTM(c).a;             /* the screen's pixels for one of the deck's */
    CGContextSetInterpolationQuality(c, k == round(k) ? kCGInterpolationNone : kCGInterpolationHigh);
    draw(c, CGRectMake(RIM, RIM, LCD_W, LCD_H));
    if (s_over) { [[NSColor colorWithRed:1 green:0.7 blue:0.26 alpha:1] setStroke]; NSBezierPath *b = [NSBezierPath bezierPathWithRect:NSInsetRect(self.bounds, 5, 5)]; b.lineWidth = 6; [b stroke]; }
    [(mac_led ? NSColor.redColor : [NSColor colorWithWhite:0.2 alpha:1]) setFill];
    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(LCD_W + RIM - 14, LCD_H + RIM + 4, 6, 6)] fill];
}
- (void)touch:(NSEvent *)e down:(BOOL)down
{
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    mac_touch(down, (int)p.x - RIM, LCD_H - 1 - ((int)p.y - RIM));
}
- (void)mouseDown:(NSEvent *)e { [self touch:e down:YES]; }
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
        else if (c == KEY_TAB || c == KEY_ESC || (c >= ' ' && c < 127)) mac_key((char)c);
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

/* As large as the real one, on whatever screen the window is. What a screen measures it says itself; a few (projectors) don't,
 * and then it's a point a pixel. */
static void size_window(void)
{
    NSScreen *on = s_view.window.screen ?: NSScreen.mainScreen;
    const double mm = CGDisplayScreenSize([on.deviceDescription[@"NSScreenNumber"] unsignedIntValue]).width, k = mm > 0 ? WIDE_MM * on.frame.size.width / mm / LCD_W : 1;
    NSWindow *w = s_view.window;
    const NSPoint top = NSMakePoint(NSMinX(w.frame), NSMaxY(w.frame));
    [w setContentSize:NSMakeSize(round((LCD_W + 2 * RIM) * k), round((LCD_H + 2 * RIM) * k))];
    [w setFrameTopLeftPoint:top];
    s_view.bounds = NSMakeRect(0, 0, LCD_W + 2 * RIM, LCD_H + 2 * RIM);
    s_view.needsDisplay = YES;
}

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

/* what the deck does without a sign of its own, in the window's title */
void mac_says(bool asleep, bool on);
void mac_says(bool asleep, bool on)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        static bool now[2];
        now[asleep] = on;
        NSMutableArray *a = [NSMutableArray array];
        if (now[0]) [a addObject:@"Wi-Fi"];
        if (now[1]) [a addObject:@"asleep"];
        s_view.window.title = a.count ? [@"Tape Deck — " stringByAppendingString:[a componentsJoinedByString:@" · "]] : @"Tape Deck";
    });
}

/* ---- the card ---- */
void mac_card_in_use(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        NSAlert *a = [NSAlert new];
        a.messageText = @"The card is open on the Mac";
        a.informativeText = @"Eject TAPE DECK in the Finder, then start Tape Deck again. Both can't write on it at once.";
        [a runModal];
        [NSApp terminate:nil];
    });
}
bool mac_card_trash(const char *file)
{
    NSError *e = nil;
    const bool ok = [NSFileManager.defaultManager trashItemAtURL:[NSURL fileURLWithPath:@(file)].absoluteURL resultingItemURL:nil error:&e];
    if (!ok) fprintf(stderr, "Trash: %s\n", e.localizedDescription.UTF8String);
    return ok;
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
static void format_card(int gb) { if (mac_next([NSString stringWithFormat:@"format\n%d", gb])) mac_again(); }
static NSString *size_name(int gb) { return gb < 1000 ? [NSString stringWithFormat:@"%d GB", gb] : [NSString stringWithFormat:@"%d TB", gb / 1000]; }

void mac_first_songs(void)                              /* what build.sh has put into the app */
{
    NSString *from = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"Library"];
    int n = 0;
    for (NSString *f in [NSFileManager.defaultManager enumeratorAtPath:from])
        if (f.pathExtension.length && mac_card_put([from stringByAppendingPathComponent:f].fileSystemRepresentation, [@"/sdcard/TapeDeck/Library/" stringByAppendingString:f].precomposedStringWithCanonicalMapping.UTF8String)) n++;
    fprintf(stderr, "a new card, with %d songs on it\n", n);
}

/* "Tape Deck --script [FOLDER]" does what its standard input says, a line each: tap X Y · hold X Y MS · drag X Y X2 Y2 · wait MS ·
 * scroll X Y DX DY (two fingers) · type WORDS · key N (mac.h) · picture NAME · menu TITLE · ticks (what is ticked in the menus) · title (the window's) · drop PATH · answer N (to questions from here on: the button, 0 the first) · format GB (without asking) · battery PERCENT in|out · boot · quit. In the display's coordinates. A picture goes to standard output,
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
        else if (sscanf(l, "type %299[^\n]", f) == 1) { for (char *c = f; *c; c++) mac_key(*c); usleep(300000); }
        else if (sscanf(l, "key %d", &x) == 1) { mac_key((char)x); usleep(300000); }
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
        else if (sscanf(l, "format %d", &x) == 1) { dispatch_async(dispatch_get_main_queue(), ^{ format_card(x); }); pause(); }
        else if (sscanf(l, "battery %d %299s", &x, f) == 2) mac_battery(x, !strcmp(f, "in"));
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
    ui_about_open(lv_screen_active(), mac_project_page);
    board_display_unlock();
}
- (void)boot:(id)s { mac_boot_button(false); }
- (void)bootLong:(id)s { mac_boot_button(true); }
/* The volume keys of the keyboard are for the output that macOS uses, and the deck's may be another one */
- (void)louder:(id)s { if (mac_ready) td_key(TD_KEY_VOL_UP, false); }
- (void)quieter:(id)s { if (mac_ready) td_key(TD_KEY_VOL_DOWN, false); }
- (void)plug:(id)s { int p; bool in; if (mac_battery_get(&p, &in)) mac_battery(p, !in); }
- (void)level:(NSMenuItem *)s { int p; bool in; mac_battery_get(&p, &in); mac_battery((int)s.tag, in); }     /* plugged in it charges from there */
- (void)showCard:(id)s { if (mac_card_folder()) { mac_show_folder(); return; } [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:@"Tape Deck Card.img"].absoluteURL]]; }        /* the Finder makes nothing of a relative one */
- (void)picture:(id)s
{
    NSBitmapImageRep *r = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:LCD_W pixelsHigh:LCD_H bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                             colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    draw([NSGraphicsContext graphicsContextWithBitmapImageRep:r].CGContext, CGRectMake(0, 0, LCD_W, LCD_H));
    [[r representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@"picture.png" atomically:YES];
    [NSWorkspace.sharedWorkspace selectFile:[NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"picture.png"] inFileViewerRootedAtPath:@""];
}
- (void)useDrive:(id)s { mac_pick_drive(CARD_LIVE); }
- (void)useFolder:(id)s { mac_pick_folder(); }
- (void)useFile:(id)s { if (mac_card_live() || mac_card_folder()) { mac_card_no_drive(); mac_again(); } }
- (void)copyOut:(id)s { mac_pick_drive(CARD_OUT); }
- (void)copyIn:(id)s { mac_pick_drive(CARD_IN); }
- (void)format:(NSMenuItem *)s
{
    NSAlert *a = [NSAlert new];
    a.alertStyle = NSAlertStyleWarning;
    a.messageText = [NSString stringWithFormat:@"Put in a new, empty %@ card?", size_name((int)s.tag)];
    a.informativeText = @"The songs, recordings, tapes and history on the card now won't be on the new one. The old card's file goes to the Trash, where it stays until you empty it. Tape Deck starts again.";
    [a addButtonWithTitle:@"Cancel"];
    [a addButtonWithTitle:@"Format"].hasDestructiveAction = YES;
    if ([a runModal] == NSAlertSecondButtonReturn && !recording()) format_card((int)s.tag);
}
- (void)formatDrive:(NSMenuItem *)s { mac_format_drive(s.tag > 32); }
- (void)menuNeedsUpdate:(NSMenu *)m                     /* a real drive has its size; the card's file can have any */
{
    const bool live = mac_card_live(), folder = mac_card_folder();
    for (NSMenuItem *i in m.itemArray) if (i.action == @selector(formatDrive:)) i.hidden = !live || folder; else if (i.action == @selector(format:) || i.isSectionHeader) i.hidden = live || folder;
}
- (BOOL)validateMenuItem:(NSMenuItem *)i
{
    if (i.action == @selector(formatDrive:)) return !recording() && mac_card_live();
    if (i.action == @selector(format:)) { i.state = i.tag == mac_card_gb(); return !recording() && !mac_card_live() && !mac_card_folder(); }
    if (i.action == @selector(useDrive:)) { i.state = mac_card_live(); return !recording(); }
    if (i.action == @selector(useFolder:)) { i.state = mac_card_folder(); return !recording(); }
    if (i.action == @selector(useFile:)) { i.state = !mac_card_live() && !mac_card_folder(); return !recording(); }
    if (i.action == @selector(copyOut:) || i.action == @selector(copyIn:)) return !recording() && !mac_card_live() && !mac_card_folder();
    if (i.action == @selector(showCard:)) { i.title = mac_card_folder() ? @"Show the Music Folder in the Finder" : @"Show the Card's File in the Finder"; return !mac_card_live(); }
    int p; bool in;
    const bool there = mac_battery_get(&p, &in);
    if (i.action == @selector(plug:)) { i.state = in; return there; }
    if (i.action == @selector(level:) && i.tag < 0) i.state = !there;
    else if (i.action == @selector(level:)) {                               /* the nearest one: it charges and drains */
        i.state = there;
        for (NSMenuItem *o in i.menu.itemArray) if (o.action == i.action && o.tag >= 0 && labs(o.tag - p) < labs(i.tag - p)) i.state = NSControlStateValueOff;
    }
    return YES;
}
- (void)applicationWillTerminate:(NSNotification *)n { mac_drop_end(); mac_card_end(); }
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
        if (argc > 2) s_args = @[@"--in", home];
        const bool scripted = argc > 1 && !strcmp(argv[1], "--script");
        mac_scripted = scripted;
        if (!scripted) freopen("log.txt", "w", stderr);
        setvbuf(stderr, NULL, _IOLBF, 0);

        [NSApplication sharedApplication];
        NSApp.activationPolicy = NSApplicationActivationPolicyRegular;
        App *app = [App new];
        NSApp.delegate = app;
        NSApp.mainMenu = [NSMenu new];
        NSMenu *m = menu(@"Tape Deck");
        [m addItemWithTitle:@"About Tape Deck" action:@selector(about:) keyEquivalent:@""];
        [m addItem:NSMenuItem.separatorItem];
        [m addItemWithTitle:@"Hide" action:@selector(hide:) keyEquivalent:@"h"];
        [m addItemWithTitle:@"Quit Tape Deck" action:@selector(terminate:) keyEquivalent:@"q"];
        m = menu(@"Board");
        [m addItemWithTitle:@"Volume Up" action:@selector(louder:) keyEquivalent:[NSString stringWithFormat:@"%C", (unichar)NSUpArrowFunctionKey]];
        [m addItemWithTitle:@"Volume Down" action:@selector(quieter:) keyEquivalent:[NSString stringWithFormat:@"%C", (unichar)NSDownArrowFunctionKey]];
        [m addItem:NSMenuItem.separatorItem];
        [m addItemWithTitle:@"Press the BOOT Button" action:@selector(boot:) keyEquivalent:@"b"];
        [m addItemWithTitle:@"Hold the BOOT Button" action:@selector(bootLong:) keyEquivalent:@"B"];
        [m addItem:NSMenuItem.separatorItem];
        [m addItemWithTitle:@"Show the Card's File in the Finder" action:@selector(showCard:) keyEquivalent:@"o"];
        [m addItemWithTitle:@"Take a Picture" action:@selector(picture:) keyEquivalent:@"s"];
        m = menu(@"Music");
        [m addItemWithTitle:@"Use a Folder on This Mac…" action:@selector(useFolder:) keyEquivalent:@"f"];
        [m addItem:NSMenuItem.separatorItem];
        [m addItemWithTitle:@"Use a Drive or Card…" action:@selector(useDrive:) keyEquivalent:@"u"];
        [m addItemWithTitle:@"Use the Card File on This Mac" action:@selector(useFile:) keyEquivalent:@""];
        [m addItem:NSMenuItem.separatorItem];
        [m addItemWithTitle:@"Export to a Card…" action:@selector(copyOut:) keyEquivalent:@"e"];
        [m addItemWithTitle:@"Import from a Card…" action:@selector(copyIn:) keyEquivalent:@"i"];
        [m addItem:NSMenuItem.separatorItem];
        [m addItem:[NSMenuItem sectionHeaderWithTitle:@"Format as"]];
        for (NSNumber *g in @[@8, @16, @32, @64, @128, @256, @512, @1000, @2000])
            [m addItemWithTitle:[size_name(g.intValue) stringByAppendingString:g.intValue > 32 ? @" SDXC, exFAT…" : @" SDHC, FAT32…"] action:@selector(format:) keyEquivalent:@""].tag = g.intValue;
        [m addItemWithTitle:@"Format as FAT32…" action:@selector(formatDrive:) keyEquivalent:@""].tag = 32;
        [m addItemWithTitle:@"Format as exFAT…" action:@selector(formatDrive:) keyEquivalent:@""].tag = 64;
        m.delegate = (id<NSMenuDelegate>)NSApp.delegate;
        m = menu(@"Battery");
        [m addItemWithTitle:@"Plugged In" action:@selector(plug:) keyEquivalent:@"p"];
        [m addItem:NSMenuItem.separatorItem];
        for (NSNumber *p in @[@100, @75, @50, @20, @5]) [m addItemWithTitle:[p.stringValue stringByAppendingString:@" %"] action:@selector(level:) keyEquivalent:@""].tag = p.intValue;
        [m addItemWithTitle:@"No Battery" action:@selector(level:) keyEquivalent:@""].tag = -1;
        for (NSMenuItem *top in NSApp.mainMenu.itemArray) for (NSMenuItem *i in top.submenu.itemArray) if ([app respondsToSelector:i.action]) i.target = app;

        const NSRect r = NSMakeRect(0, 0, LCD_W + 2 * RIM, LCD_H + 2 * RIM);
        NSWindow *w = [[NSWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:NO];
        w.title = @"Tape Deck";
        w.releasedWhenClosed = NO;
        w.contentView = s_view = [[DeckView alloc] initWithFrame:r];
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
        [NSApp run];
    }
    return 0;
}
