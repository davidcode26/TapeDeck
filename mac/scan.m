/* The camera of the Mac or the iPhone, for the QR code another Tape Deck shows of its group. No picture is kept or sent. */
#import <AVFoundation/AVFoundation.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <Cocoa/Cocoa.h>
#import <Vision/Vision.h>
#endif
#include "app/app_events.h"
#include "net/group.h"
#include "net/near.h"
#include "ui/ui.h"
#include "mac.h"

/* The iPhone's camera reads QR codes itself. A Mac's says it can't (macOS 27), so there the pictures go through Vision */
@interface Scanner : NSObject
#if TARGET_OS_IPHONE
    <AVCaptureMetadataOutputObjectsDelegate>
#else
    <AVCaptureVideoDataOutputSampleBufferDelegate>
#endif
@property (strong) AVCaptureSession *session;
@property (strong) AVCaptureVideoPreviewLayer *seen;
@property (copy) void (^close)(void);
@end
static Scanner *s_scan;                      /* the main thread's */
static void tell(NSString *what);

@implementation Scanner
- (BOOL)begin
{
    AVCaptureDevice *d = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
    AVCaptureDeviceInput *in = d ? [AVCaptureDeviceInput deviceInputWithDevice:d error:nil] : nil;
#if TARGET_OS_IPHONE
    AVCaptureMetadataOutput *out = [AVCaptureMetadataOutput new];
#else
    AVCaptureVideoDataOutput *out = [AVCaptureVideoDataOutput new];
    out.alwaysDiscardsLateVideoFrames = YES;
#endif
    self.session = [AVCaptureSession new];
#if TARGET_OS_IPHONE
    self.session.automaticallyConfiguresApplicationAudioSession = NO;         /* the music goes on */
#endif
    if (!in || ![self.session canAddInput:in] || ![self.session canAddOutput:out]) return NO;
    [self.session addInput:in];
    [self.session addOutput:out];
#if TARGET_OS_IPHONE
    if (![out.availableMetadataObjectTypes containsObject:AVMetadataObjectTypeQRCode]) return NO;
    out.metadataObjectTypes = @[ AVMetadataObjectTypeQRCode ];
    [out setMetadataObjectsDelegate:self queue:dispatch_get_main_queue()];
#else
    [out setSampleBufferDelegate:self queue:dispatch_queue_create("scan", DISPATCH_QUEUE_SERIAL)];
#endif
    self.seen = [AVCaptureVideoPreviewLayer layerWithSession:self.session];
    self.seen.videoGravity = AVLayerVideoGravityResizeAspectFill;
    AVCaptureSession *s = self.session;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ [s startRunning]; });
    return YES;
}
- (void)end
{
    AVCaptureSession *s = self.session;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ [s stopRunning]; });
    if (self.close) self.close();
    if (s_scan == self) s_scan = nil;
}
/* On the main thread: what a QR code says */
- (void)read:(NSString *)t
{
    uint8_t key[SEAL_KEY];
    char tidy[SHARE_CODE];
    if (s_scan != self || !t) return;
    if ([t hasPrefix:@BOARD_QR] && share_code_read([t substringFromIndex:strlen(BOARD_QR)].UTF8String, key, tidy)) {        /* a board that wants to join */
        group_info_t g;
        group_info(&g);
        if (g.state == GROUP_NONE) tell(@"Start or join a group first, then add the board");
        else near_add(tidy);
        [self end];
        return;
    }
    if (![t hasPrefix:@GROUP_QR] || !share_code_read([t substringFromIndex:strlen(GROUP_QR)].UTF8String, key, tidy)) return;      /* some other QR code */
    td_post(TD_EVT_UI_GROUP, tidy, strlen(tidy) + 1);
    [self end];
}
#if TARGET_OS_IPHONE
- (void)captureOutput:(AVCaptureOutput *)o didOutputMetadataObjects:(NSArray<__kindof AVMetadataObject *> *)found fromConnection:(AVCaptureConnection *)c
{
    (void)o; (void)c;
    for (AVMetadataObject *m in found) if ([m isKindOfClass:AVMetadataMachineReadableCodeObject.class]) [self read:((AVMetadataMachineReadableCodeObject *)m).stringValue];
}
#else
- (void)captureOutput:(AVCaptureOutput *)o didOutputSampleBuffer:(CMSampleBufferRef)b fromConnection:(AVCaptureConnection *)c
{
    (void)o; (void)c;
    CVImageBufferRef p = CMSampleBufferGetImageBuffer(b);
    if (!p) return;
    VNDetectBarcodesRequest *r = [VNDetectBarcodesRequest new];
    r.symbologies = @[ VNBarcodeSymbologyQR ];
    if (![[[VNImageRequestHandler alloc] initWithCVPixelBuffer:p options:@{}] performRequests:@[ r ] error:nil]) return;
    for (VNBarcodeObservation *q in r.results) {
        NSString *t = q.payloadStringValue;
        dispatch_async(dispatch_get_main_queue(), ^{ [self read:t]; });
    }
}
#endif
@end

#if TARGET_OS_IPHONE
@interface ScanPage : UIViewController
@property (strong) CALayer *seen;
@end
@implementation ScanPage
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return mac_up ? UIInterfaceOrientationMaskPortrait : UIInterfaceOrientationMaskLandscape; }      /* as the page behind it */
- (BOOL)prefersStatusBarHidden { return YES; }
- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.blackColor;
    [self.view.layer addSublayer:self.seen];
    UILabel *l = [UILabel new];
    l.text = @"Point it at the QR code on your other Tape Deck: Settings, Tape Deck group";
    l.textColor = UIColor.whiteColor;
    l.backgroundColor = [UIColor colorWithWhite:0 alpha:0.6];
    l.textAlignment = NSTextAlignmentCenter;
    l.numberOfLines = 0;
    __weak ScanPage *me = self;
    UIButton *b = [UIButton buttonWithType:UIButtonTypeSystem primaryAction:[UIAction actionWithTitle:@"Cancel" image:nil identifier:nil handler:^(UIAction *a) { (void)a; (void)me; [s_scan end]; }]];
    b.backgroundColor = [UIColor colorWithWhite:0 alpha:0.6];
    b.layer.cornerRadius = 10;
    for (UIView *v in @[ l, b ]) { v.translatesAutoresizingMaskIntoConstraints = NO; [self.view addSubview:v]; }
    UILayoutGuide *g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [l.leadingAnchor constraintEqualToAnchor:g.leadingAnchor], [l.trailingAnchor constraintEqualToAnchor:g.trailingAnchor], [l.bottomAnchor constraintEqualToAnchor:g.bottomAnchor],
        [b.topAnchor constraintEqualToAnchor:g.topAnchor constant:12], [b.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:12],
        [b.widthAnchor constraintEqualToConstant:96], [b.heightAnchor constraintEqualToConstant:44] ]];
}
- (void)viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];
    self.seen.frame = self.view.bounds;
    AVCaptureConnection *c = ((AVCaptureVideoPreviewLayer *)self.seen).connection;
    const UIInterfaceOrientation o = self.view.window.windowScene.interfaceOrientation;
    const CGFloat angle = UIInterfaceOrientationIsPortrait(o) ? 90 : o == UIInterfaceOrientationLandscapeLeft ? 180 : 0;
    if (@available(iOS 17, *)) { if ([c isVideoRotationAngleSupported:angle]) c.videoRotationAngle = angle; }
}
@end
static void show(Scanner *s)
{
    UIViewController *top = nil;
    for (UIScene *sc in UIApplication.sharedApplication.connectedScenes) if ([sc isKindOfClass:UIWindowScene.class]) top = ((UIWindowScene *)sc).windows.firstObject.rootViewController;
    ScanPage *p = [ScanPage new];
    p.seen = s.seen;
    p.modalPresentationStyle = UIModalPresentationFullScreen;
    s.close = ^{ [p dismissViewControllerAnimated:YES completion:nil]; };
    [top presentViewController:p animated:YES completion:nil];
}
static void tell(NSString *what)             /* ui_flash would be behind the page of the group */
{
    UIViewController *top = nil;
    for (UIScene *sc in UIApplication.sharedApplication.connectedScenes) if ([sc isKindOfClass:UIWindowScene.class]) top = ((UIWindowScene *)sc).windows.firstObject.rootViewController;
    UIAlertController *a = [UIAlertController alertControllerWithTitle:nil message:what preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [top presentViewController:a animated:YES completion:nil];
}
#define WHERE @"The camera isn't allowed: see Tape Deck in the iPhone's Settings"
#else
@interface ScanWindow : NSObject <NSWindowDelegate>
@end
@implementation ScanWindow
- (void)windowWillClose:(NSNotification *)n { (void)n; s_scan.close = nil; [s_scan end]; }
@end
static void show(Scanner *s)
{
    static ScanWindow *d;
    d = d ?: [ScanWindow new];
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 640, 400) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
    w.releasedWhenClosed = NO;
    w.title = @"Show it the QR code on your other Tape Deck";
    w.contentView.wantsLayer = YES;
    w.contentView.layer.backgroundColor = NSColor.blackColor.CGColor;
    s.seen.frame = w.contentView.bounds;
    [w.contentView.layer addSublayer:s.seen];
    w.delegate = d;
    [w center];
    [w makeKeyAndOrderFront:nil];
    s.close = ^{ w.delegate = nil; [w close]; };
}
static void tell(NSString *what)             /* ui_flash would be behind the page of the group */
{
    NSAlert *a = [NSAlert new];
    a.messageText = what;
    NSWindow *w = NSApp.mainWindow;
    if (w) [a beginSheetModalForWindow:w completionHandler:nil]; else [a runModal];
}
#define WHERE @"The camera isn't allowed: see Privacy & Security in the Mac's settings"
#endif

bool group_can_scan(void) { return [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo] != nil; }
void group_scan(void)
{
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo completionHandler:^(BOOL yes) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (s_scan) return;
            if (!yes) { tell(WHERE); return; }
            Scanner *s = [Scanner new];
            if (![s begin]) { tell(@"The camera can't be used now"); return; }
            s_scan = s;
            show(s);
        });
    }];
}
