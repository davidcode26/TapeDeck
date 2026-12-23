/* Draws the app's icon, the deck's cassette, in all the sizes macOS wants: icon FOLDER.iconset (build.sh makes an .icns of it).
 * icon FILE.png: the one of the iPhone app, ios/App.xcassets. iOS rounds the corners itself. */
#import <Cocoa/Cocoa.h>

static NSColor *c(unsigned rgb) { return [NSColor colorWithSRGBRed:(rgb >> 16) / 255.0 green:(rgb >> 8 & 255) / 255.0 blue:(rgb & 255) / 255.0 alpha:1]; }
static NSBezierPath *box(double x, double y, double w, double h, double r) { return [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x, y, w, h) xRadius:r yRadius:r]; }
static NSBezierPath *disc(double x, double y, double r) { return [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x - r, y - r, 2 * r, 2 * r)]; }
static void fill(NSBezierPath *p, unsigned rgb) { [c(rgb) set]; [p fill]; }
static void shade(double dy, double blur, double a)
{
    NSShadow *s = [NSShadow new];
    s.shadowOffset = NSMakeSize(0, -dy);
    s.shadowBlurRadius = blur;
    s.shadowColor = [NSColor colorWithWhite:0 alpha:a];
    [s set];
}

static void hub(double x, double y)
{
    fill(disc(x, y, 62), 0xF3EDE2);
    fill(disc(x, y, 44), 0x17161B);
    for (int i = 0; i < 6; i++) {                       /* the teeth */
        [NSGraphicsContext saveGraphicsState];
        NSAffineTransform *t = [NSAffineTransform transform];
        [t translateXBy:x yBy:y];
        [t rotateByDegrees:60 * i + 15];
        [t concat];
        fill(box(-8, 24, 16, 26, 3), 0xF3EDE2);
        [NSGraphicsContext restoreGraphicsState];
    }
}

/* on 1024 x 1024, from the bottom left; macOS wants the plate at 100, 824 wide */
static void draw(bool to_the_edge)
{
    NSBezierPath *plate = to_the_edge ? [NSBezierPath bezierPathWithRect:NSMakeRect(0, 0, 1024, 1024)] : box(100, 100, 824, 824, 186);
    [NSGraphicsContext saveGraphicsState];
    shade(10, 24, 0.35);
    fill(plate, 0xF59A3A);
    [NSGraphicsContext restoreGraphicsState];
    [[[NSGradient alloc] initWithStartingColor:c(0xFFC45C) endingColor:c(0xEE7A2C)] drawInBezierPath:plate angle:-90];

    [NSGraphicsContext saveGraphicsState];
    shade(16, 32, 0.45);
    fill(box(162, 292, 700, 446, 40), 0x2B2A2F);          /* the shell */
    [NSGraphicsContext restoreGraphicsState];

    NSBezierPath *label = box(198, 402, 628, 300, 22);
    fill(label, 0xF7EBD5);
    [NSGraphicsContext saveGraphicsState];
    [label addClip];
    fill(box(198, 524, 628, 34, 0), 0xE8533A);
    fill(box(198, 490, 628, 34, 0), 0xF59A3A);
    [NSGraphicsContext restoreGraphicsState];
    fill(box(240, 634, 400, 20, 10), 0x26306B);           /* what is written on it */
    fill(box(240, 592, 270, 14, 7), 0x8D93B8);

    fill(box(290, 432, 444, 150, 75), 0xD9CBB0);
    fill(box(298, 440, 428, 134, 67), 0x2B2A2F);
    fill(box(442, 462, 140, 90, 8), 0x5A3A2C);            /* the window, with tape in it */
    fill(box(522, 462, 40, 90, 0), 0x9A9284);
    hub(371, 507);
    hub(653, 507);

    NSBezierPath *foot = [NSBezierPath bezierPath];
    [foot moveToPoint:NSMakePoint(318, 292)];
    [foot lineToPoint:NSMakePoint(350, 374)];
    [foot lineToPoint:NSMakePoint(674, 374)];
    [foot lineToPoint:NSMakePoint(706, 292)];
    [foot closePath];
    fill(foot, 0x3C3B42);
    fill(disc(420, 330, 15), 0x17161B);
    fill(disc(604, 330, 15), 0x17161B);
}

int main(int argc, const char **argv)
{
    @autoreleasepool {
        if (argc != 2) return 1;
        if ([@(argv[1]) hasSuffix:@".png"]) {
            CGColorSpaceRef s = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            CGContextRef g = CGBitmapContextCreate(NULL, 1024, 1024, 8, 0, s, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);        /* iOS wants none that is see-through */
            NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithCGContext:g flipped:NO];
            draw(true);
            NSBitmapImageRep *r = [[NSBitmapImageRep alloc] initWithCGImage:CGBitmapContextCreateImage(g)];
            return ![[r representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(argv[1]) atomically:YES];
        }
        [NSFileManager.defaultManager createDirectoryAtPath:@(argv[1]) withIntermediateDirectories:YES attributes:nil error:nil];
        for (int pt = 16; pt <= 512; pt *= 2)
            for (int x = 1; x <= 2; x++) {
                if (pt == 64) continue;
                const int px = pt * x;
                NSBitmapImageRep *r = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:px pixelsHigh:px bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                                          colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
                r = [r bitmapImageRepByRetaggingWithColorSpace:NSColorSpace.sRGBColorSpace];
                NSGraphicsContext.currentContext = [NSGraphicsContext graphicsContextWithBitmapImageRep:r];
                NSAffineTransform *t = [NSAffineTransform transform];
                [t scaleBy:px / 1024.0];
                [t concat];
                draw(false);
                [NSGraphicsContext.currentContext flushGraphics];
                NSString *name = [NSString stringWithFormat:@"%s/icon_%dx%d%s.png", argv[1], pt, pt, x == 2 ? "@2x" : ""];
                if (![[r representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:name atomically:YES]) return 1;
            }
    }
    return 0;
}
