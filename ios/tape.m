/* The moving cover on the lock screen (iOS 26, tall ones only): the album's cover with the cassette before it, whose reels turn. iOS asks for it when somebody
 * looks, and plays the loop by itself: the app only makes it, once for a song. Drawn like src/ui/ui_cassette.c, in that one's own measures. */
#import <AVFoundation/AVFoundation.h>
#import <MediaPlayer/MediaPlayer.h>
#import <UIKit/UIKit.h>
#include "ios.h"
#include "chip.h"
#include "lib/stripes.h"

#define W 1080
#define H 1440                                          /* 3 : 4 */
#define FPS 60
#define SECS 4                                          /* a hub looks the same after a third of a turn: the left makes 4 thirds in it, the right 5, */
#define LEFT 4                                          /* and with this much tape on each that is the deck's speed */
#define RIGHT 5
#define WOUND_L 94
#define WOUND_R 76
#define SCALE 1.8                                       /* the cassette's 460 x 290 */
#define TAPE_X ((W - 460 * SCALE) / 2)
#define TAPE_Y 850                                      /* from about 1200 on the lock screen blurs it, more and more, up to its player at 1440: the label is just above */
static const char *TAG = "tape";

static UIColor *rgb(uint32_t c) { return [UIColor colorWithRed:(c >> 16 & 255) / 255.0 green:(c >> 8 & 255) / 255.0 blue:(c & 255) / 255.0 alpha:1]; }
static void box(double x, double y, double w, double h, double r, uint32_t c) { [rgb(c) setFill]; [[UIBezierPath bezierPathWithRoundedRect:CGRectMake(x, y, w, h) cornerRadius:r] fill]; }
static void disc(double x, double y, double r, uint32_t c) { [rgb(c) setFill]; [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(x - r, y - r, 2 * r, 2 * r)] fill]; }

/* On one line, smaller if need be, then with dots */
static void text(NSString *s, NSString *font, double size, double least, uint32_t c, double x, double base, double w, NSTextAlignment how)
{
    UIFont *f = nil;
    while ((f = [UIFont fontWithName:font size:size] ?: [UIFont systemFontOfSize:size]), size > least && [s sizeWithAttributes:@{ NSFontAttributeName: f }].width > w) size -= 0.5;
    NSMutableParagraphStyle *p = [NSMutableParagraphStyle new];
    p.lineBreakMode = NSLineBreakByTruncatingTail;
    p.alignment = how;
    [s drawWithRect:CGRectMake(x, base - f.ascender, w, f.lineHeight + 1) options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingTruncatesLastVisibleLine
         attributes:@{ NSFontAttributeName: f, NSForegroundColorAttributeName: rgb(c), NSParagraphStyleAttributeName: p } context:nil];
}

static void spoke(double x, double y, double angle, double from, double to, double width, uint32_t c, CGLineCap cap)
{
    UIBezierPath *p = [UIBezierPath new];
    [p moveToPoint:CGPointMake(x + cos(angle) * from, y + sin(angle) * from)];
    [p addLineToPoint:CGPointMake(x + cos(angle) * to, y + sin(angle) * to)];
    p.lineWidth = width;
    p.lineCapStyle = cap;
    [rgb(c) setStroke];
    [p stroke];
}

static void screw(double x, double y)
{
    disc(x, y, 5.5, 0x5D5B62);
    for (int i = 0; i < 2; i++) spoke(x, y, M_PI / 5 + i * M_PI / 2, -3.2, 3.2, 1.4, 0x2B2A2E, kCGLineCapRound);
}

#define HUB_Y 146
static const double HUB_X[2] = { 140, 320 };
static void hub(int i, double turn)
{
    const double x = HUB_X[i], y = HUB_Y;
    disc(x, y, 29, 0x15141A);
    disc(x, y, 27, 0xE9E4DA);
    disc(x, y, 19, 0x15141A);
    for (int k = 0; k < 6; k++) spoke(x, y, turn + k * M_PI / 3, 21, 14, 5, 0xE9E4DA, kCGLineCapButt);
    for (int k = 0; k < 3; k++) spoke(x, y, turn + (i ? 1.4 : -1.4) * M_PI / 18 + k * 2 * M_PI / 3, 0, 16, 4, 0x9C99A3, kCGLineCapRound);
    disc(x, y, 9, 0x6B6972);
    disc(x, y, 4, 0x9C99A3);
}
/* anticlockwise, as side A plays */
static void hubs(double at) { hub(0, -at * LEFT * 2 * M_PI / 3); hub(1, -at * RIGHT * 2 * M_PI / 3); }

static void fill(UIImage *i, CGRect r)                  /* all of r, whatever the picture's shape */
{
    const double k = MAX(r.size.width / i.size.width, r.size.height / i.size.height), w = i.size.width * k, h = i.size.height * k;
    CGContextRef c = UIGraphicsGetCurrentContext();
    CGContextSaveGState(c);
    CGContextClipToRect(c, r);
    [i drawInRect:CGRectMake(CGRectGetMidX(r) - w / 2, CGRectGetMidY(r) - h / 2, w, h)];
    CGContextRestoreGState(c);
}

static stripes_t colours(UIImage *cover)
{
    stripes_t s = STRIPES_PLAIN;
    static const int N = 80;
    uint8_t *p = calloc(N * N, 4);
    uint16_t *q = calloc(N * N, 2);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(p, N, N, 8, N * 4, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
    CGContextDrawImage(c, CGRectMake(0, 0, N, N), cover.CGImage);
    for (int i = 0; i < N * N; i++) q[i] = (uint16_t)((p[4 * i] >> 3) << 11 | (p[4 * i + 1] >> 2) << 5 | p[4 * i + 2] >> 3);
    stripes_from(q, N * N, &s);
    CGContextRelease(c);
    CGColorSpaceRelease(cs);
    free(p);
    free(q);
    return s;
}

/* All that stands still. In pixels, the origin at the top left */
static void still(UIImage *cover, NSString *title, NSString *artist, bool radio)
{
    CGContextRef c = UIGraphicsGetCurrentContext();
    const stripes_t st = cover ? colours(cover) : STRIPES_PLAIN;
    box(0, 0, W, H, 0, 0x1A191D);
    if (cover) {
        fill(cover, CGRectMake(0, 0, W, W));
        UIGraphicsImageRendererFormat *f = [UIGraphicsImageRendererFormat new];
        f.scale = 1;
        UIImage *mean = [[[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(1, 1) format:f] imageWithActions:^(UIGraphicsImageRendererContext *x) {
            CGContextSetInterpolationQuality(x.CGContext, kCGInterpolationHigh);
            fill(cover, CGRectMake(0, 0, 1, 1));
        }];
        CGContextSaveGState(c);                         /* below the cover its mean colour goes on, darker */
        CGContextBeginTransparencyLayer(c, NULL);
        [mean drawInRect:CGRectMake(0, 840, W, H - 840)];
        [[UIColor colorWithWhite:0 alpha:0.45] setFill];
        UIRectFillUsingBlendMode(CGRectMake(0, 840, W, H - 840), kCGBlendModeNormal);
        CGContextSetBlendMode(c, kCGBlendModeDestinationIn);
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        const CGFloat ramp[] = { 0, 0, 0, 0, 0, 0, 0, 1 };
        CGGradientRef g = CGGradientCreateWithColorComponents(cs, ramp, NULL, 2);
        CGContextDrawLinearGradient(c, g, CGPointMake(0, 840), CGPointMake(0, 1080), kCGGradientDrawsAfterEndLocation);
        CGGradientRelease(g);
        CGColorSpaceRelease(cs);
        CGContextEndTransparencyLayer(c);
        CGContextRestoreGState(c);
    }
    CGContextTranslateCTM(c, TAPE_X, TAPE_Y);
    CGContextScaleCTM(c, SCALE, SCALE);
    CGContextSaveGState(c);
    CGContextSetShadowWithColor(c, CGSizeMake(0, 16), 50, [UIColor colorWithWhite:0 alpha:0.7].CGColor);
    box(0, 0, 460, 290, 16, 0x2B2A2E);
    CGContextRestoreGState(c);
    for (int i = 0; i < 4; i++) screw(i & 1 ? 448 : 12, i & 2 ? 278 : 12);

    CGContextSaveGState(c);                             /* the label */
    [[UIBezierPath bezierPathWithRoundedRect:CGRectMake(20, 14, 420, 186) cornerRadius:6] addClip];
    box(20, 14, 420, 186, 0, 0xF2E8D0);
    for (int i = 0; i < 2; i++) box(20, 112 + 10 * i, 420, 10, 0, (uint32_t)(st.rgb[i][0] << 16 | st.rgb[i][1] << 8 | st.rgb[i][2]));
    CGContextRestoreGState(c);
    UIBezierPath *side = [UIBezierPath bezierPathWithRoundedRect:CGRectMake(33, 25, 26, 26) cornerRadius:4];
    side.lineWidth = 2;
    [rgb(0x1F2A5C) setStroke];
    [side stroke];
    if (radio) {                                        /* a station has no sides: on the air, where the A is */
        UIImage *set = [[UIImage systemImageNamed:@"dot.radiowaves.left.and.right" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:14 weight:UIImageSymbolWeightSemibold]]
                        imageWithTintColor:rgb(0x1F2A5C) renderingMode:UIImageRenderingModeAlwaysOriginal];
        const double w = 22, h = set.size.width > 0 ? w * set.size.height / set.size.width : w;
        [set drawInRect:CGRectMake(33 + (26 - w) / 2, 25 + (26 - h) / 2, w, h)];
    } else text(@"A", @"MarkerFelt-Wide", 21, 21, 0x1F2A5C, 33, 45, 26, NSTextAlignmentCenter);
    text(title, @"MarkerFelt-Wide", 30, 17, 0x1F2A5C, 72, 49, 356, NSTextAlignmentLeft);
    box(72, 56, 356, 1, 0, 0xC9BBA0);
    text(artist, @"MarkerFelt-Wide", 20, 14, 0x3A4373, 72, 79, 356, NSTextAlignmentLeft);
    box(32, 87, 396, 1, 0, 0xC9BBA0);
    text(@"TAPE DECK", @"HelveticaNeue-Medium", 11, 11, 0x7A6F58, 350, 189, 78, NSTextAlignmentRight);

    box(100, 108, 260, 76, 38, 0xCFC3A8);               /* the window, and how much tape is on each side */
    box(103, 111, 254, 70, 35, 0x2B2A2E);
    CGContextSaveGState(c);
    [[UIBezierPath bezierPathWithRoundedRect:CGRectMake(179, 124, 102, 44) cornerRadius:3] addClip];
    box(179, 124, 102, 44, 0, 0x6F675B);
    disc(HUB_X[0], HUB_Y, WOUND_L, 0x3B2A20);
    disc(HUB_X[1], HUB_Y, WOUND_R, 0x3B2A20);
    CGContextRestoreGState(c);
    UIBezierPath *thick = [UIBezierPath new];           /* the thicker part at the tape's edge, with all the holes of a real one */
    [thick moveToPoint:CGPointMake(92, 289)];
    [thick addLineToPoint:CGPointMake(104, 214)];
    [thick addLineToPoint:CGPointMake(356, 214)];
    [thick addLineToPoint:CGPointMake(368, 289)];
    thick.lineWidth = 1.5;
    thick.lineJoinStyle = kCGLineJoinRound;
    [rgb(0x323136) setFill];
    [thick fill];
    [rgb(0x47454C) setStroke];
    [thick stroke];
    for (int i = -1; i <= 1; i += 2) {
        disc(230 + i * 94, 261, 10.5, 0x4B4950);        /* for the capstan */
        disc(230 + i * 94, 261, 9, 0x0B0A0D);
        box(230 + i * 55 - 7, 263, 14, 14, 3, 0x4B4950);        /* for the pins that hold it in its place */
        box(230 + i * 55 - 5.5, 264.5, 11, 11, 2, 0x0B0A0D);
    }
    screw(230, 238);
}

static CGContextRef canvas(void *px, size_t stride)
{
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(px, W, H, 8, stride, cs, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(cs);
    CGContextTranslateCTM(c, 0, H);
    CGContextScaleCTM(c, 1, -1);
    return c;
}

/* The first picture. Its pixels are the ones all others begin with, but for the hubs */
static UIImage *first(UIImage *cover, NSString *title, NSString *artist, bool radio, NSMutableData *plain)
{
    CGContextRef c = canvas(plain.mutableBytes, W * 4);
    UIGraphicsPushContext(c);
    still(cover, title, artist, radio);
    NSData *kept = [NSData dataWithData:plain];
    hubs(0);
    UIGraphicsPopContext();
    CGImageRef i = CGBitmapContextCreateImage(c);
    CGContextRelease(c);
    UIImage *u = [UIImage imageWithCGImage:i];
    CGImageRelease(i);
    u = [UIImage imageWithData:UIImageJPEGRepresentation(u, 0.95)] ?: u;      /* 6 MB less to keep */
    [plain setData:kept];
    return u;
}

static bool film(NSData *plain, NSURL *to, bool turns)       /* if it doesn't turn, one picture a second is enough */
{
    const int fps = turns ? FPS : 1;
    [NSFileManager.defaultManager removeItemAtURL:to error:nil];
    NSError *e = nil;
    AVAssetWriter *w = [AVAssetWriter assetWriterWithURL:to fileType:AVFileTypeMPEG4 error:&e];
    NSDictionary *how = @{ AVVideoCodecKey: AVVideoCodecTypeH264, AVVideoWidthKey: @W, AVVideoHeightKey: @H,
        AVVideoCompressionPropertiesKey: @{ AVVideoAverageBitRateKey: @6000000, AVVideoExpectedSourceFrameRateKey: @(fps) } };
    AVAssetWriterInput *in = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:how];
    AVAssetWriterInputPixelBufferAdaptor *a = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:in
        sourcePixelBufferAttributes:@{ (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA), (id)kCVPixelBufferWidthKey: @W, (id)kCVPixelBufferHeightKey: @H }];
    if (!w || ![w canAddInput:in]) return false;
    [w addInput:in];
    bool ok = [w startWriting];
    if (ok) [w startSessionAtSourceTime:kCMTimeZero];
    for (int n = 0; ok && n < fps * SECS; n++) @autoreleasepool {
        for (int i = 0; !in.readyForMoreMediaData && w.status == AVAssetWriterStatusWriting && i < 5000; i++) usleep(1000);
        CVPixelBufferRef b = NULL;
        if (!in.readyForMoreMediaData || !a.pixelBufferPool || CVPixelBufferPoolCreatePixelBuffer(NULL, a.pixelBufferPool, &b)) { ok = false; break; }
        CVPixelBufferLockBaseAddress(b, 0);
        uint8_t *px = CVPixelBufferGetBaseAddress(b);
        const size_t stride = CVPixelBufferGetBytesPerRow(b);
        for (int y = 0; y < H; y++) memcpy(px + (size_t)y * stride, (const uint8_t *)plain.bytes + (size_t)y * W * 4, W * 4);
        CGContextRef c = canvas(px, stride);
        CGContextTranslateCTM(c, TAPE_X, TAPE_Y);
        CGContextScaleCTM(c, SCALE, SCALE);
        UIGraphicsPushContext(c);
        hubs(turns ? (double)n / (FPS * SECS) : 0);
        UIGraphicsPopContext();
        CGContextRelease(c);
        CVPixelBufferUnlockBaseAddress(b, 0);
        ok = [a appendPixelBuffer:b withPresentationTime:CMTimeMake(n, fps)];
        CVPixelBufferRelease(b);
    }
    if (ok) {
        [in markAsFinished];
        [w endSessionAtSourceTime:CMTimeMake(SECS, 1)];
        dispatch_semaphore_t s = dispatch_semaphore_create(0);
        [w finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(s); }];
        dispatch_semaphore_wait(s, DISPATCH_TIME_FOREVER);
        ok = w.status == AVAssetWriterStatusCompleted;
    }
    if (!ok) { ESP_LOGW(TAG, "no loop: %s", w.error.description.UTF8String ?: "?"); [w cancelWriting]; [NSFileManager.defaultManager removeItemAtURL:to error:nil]; }
    return ok;
}

/* The cassette alone, square: the artwork of a song that has no cover. Without any artwork iOS doesn't ask for the moving one either */
UIImage *ios_tape_art(NSString *title, NSString *artist, bool radio)
{
    const double side = 460 * SCALE + 72;
    UIGraphicsImageRendererFormat *f = [UIGraphicsImageRendererFormat new];
    f.scale = 1;
    f.opaque = YES;
    return [[[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(side, side) format:f] imageWithActions:^(UIGraphicsImageRendererContext *x) {
        box(0, 0, side, side, 0, 0x1A191D);
        CGContextTranslateCTM(x.CGContext, (side - W) / 2, side / 2 - (TAPE_Y + 290 * SCALE / 2));
        still(nil, title, artist, radio);
        hubs(0);
    }];
}

/* On the main queue. key: another one for whatever looks different */
void ios_tape(NSMutableDictionary *info, NSString *key, UIImage *cover, NSString *title, NSString *artist, bool radio, bool turns)
{
    if (@available(iOS 26.0, *)) {
        static MPMediaItemAnimatedArtwork *last[2];          /* still, turning */
        static NSString *its;
        static dispatch_queue_t q;
        static NSString *dir;
        if (!q) {
            q = dispatch_queue_create("tape", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
            dir = [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES)[0] stringByAppendingPathComponent:@"Tapes"];
            [NSFileManager.defaultManager removeItemAtPath:dir error:nil];      /* of the last time */
            [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
        }
        if (![MPNowPlayingInfoCenter.supportedAnimatedArtworkKeys containsObject:MPNowPlayingInfoProperty3x4AnimatedArtwork]) {
            static bool said;
            if (!said) ESP_LOGW(TAG, "iOS takes no tall moving cover here, only: %s", [MPNowPlayingInfoCenter.supportedAnimatedArtworkKeys componentsJoinedByString:@" "].UTF8String ?: "");
            said = true;
            return;
        }
        if (![its isEqualToString:key]) {
            its = key;
            static int n;
            ESP_LOGI(TAG, "offered for %s%s", title.UTF8String ?: "", cover ? "" : ", without a cover");
            NSString *old = [dir stringByAppendingFormat:@"/%d", n++ - 2];      /* the ones before may still be on the screen */
            dispatch_async(q, ^{ for (NSString *x in @[@".mp4", @" still.mp4"]) [NSFileManager.defaultManager removeItemAtPath:[old stringByAppendingString:x] error:nil]; });
            __block NSMutableData *plain;               /* these on q */
            __block UIImage *one;
            void (^draw)(void) = ^{ if (!one) one = first(cover, title, artist, radio, plain = [NSMutableData dataWithLength:W * H * 4]); };
            for (int i = 0; i < 2; i++) {
                NSURL *to = [NSURL fileURLWithPath:[dir stringByAppendingFormat:i ? @"/%d.mp4" : @"/%d still.mp4", n]];
                __block bool made = false;
                last[i] = [[MPMediaItemAnimatedArtwork alloc] initWithArtworkID:[key stringByAppendingString:i ? @"" : @" still"]
                    previewImageRequestHandler:^(CGSize s, void (^done)(UIImage *)) { dispatch_async(q, ^{ draw(); ESP_LOGI(TAG, "iOS asked for the first picture, %.0f x %.0f", s.width, s.height); done(one); }); }
                    videoAssetFileURLRequestHandler:^(CGSize s, void (^done)(NSURL *)) {
                        dispatch_async(q, ^{
                            if (!made) {
                                const CFTimeInterval t = CACurrentMediaTime();
                                if (!plain) one = nil;
                                draw();
                                made = film(plain, to, i);
                                plain = nil;
                                if (made) ESP_LOGI(TAG, "%s for %.0f x %.0f in %.0f ms, %llu KB", i ? "a loop" : "a still one", s.width, s.height, 1000 * (CACurrentMediaTime() - t),
                                                   [NSFileManager.defaultManager attributesOfItemAtPath:to.path error:nil].fileSize / 1024);
                            }
                            done(made ? to : nil);
                        });
                    }];
            }
        }
        info[MPNowPlayingInfoProperty3x4AnimatedArtwork] = last[turns];
    }
}
