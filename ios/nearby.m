/* What the app hears in the room, on the lock screen: nearby/Nearby.swift. */
#import <ImageIO/ImageIO.h>
#import <UIKit/UIKit.h>
#include "ios.h"
#include "chip.h"
#include "mac.h"
#include "app/app_events.h"
#include "audio/ear.h"
#include "lib/cover.h"
#include "lib/library.h"

bool ios_nearby_show(const char *title, const char *artist, const void *cover, long n);
void ios_nearby_end(void);
bool ios_nearby_there(void);
static const char *TAG = "nearby";

/* all on the main queue */
static uint32_t s_song = LIB_NONE;
static NSString *s_title = @"", *s_artist = @"";
static NSData *s_cover;
static bool s_new = true;                               /* not shown yet */

/* As good as fits: iOS takes 4 KB with the words, and in there the picture is a third longer. JPEG: of HEIC, which is smaller, a phone's
 * lock screen showed nothing */
static NSData *small(NSData *file)
{
    CGImageSourceRef s = CGImageSourceCreateWithData((__bridge CFDataRef)file, NULL);
    if (!s) return nil;
    NSData *best = nil;
    static const int px[] = { 104, 88, 72, 56 };
    for (int i = 0; !best && i < 4; i++) {
        CGImageRef t = CGImageSourceCreateThumbnailAtIndex(s, 0, (__bridge CFDictionaryRef)@{ (id)kCGImageSourceCreateThumbnailFromImageAlways: @YES, (id)kCGImageSourceThumbnailMaxPixelSize: @(px[i]) });
        if (!t) break;
        for (double q = 0.6; !best && q > (i < 3 ? 0.4 : 0.1); q -= 0.15) {
            NSMutableData *d = [NSMutableData data];
            CGImageDestinationRef o = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)d, CFSTR("public.jpeg"), 1, NULL);
            if (!o) break;
            CGImageDestinationAddImage(o, t, (__bridge CFDictionaryRef)@{ (id)kCGImageDestinationLossyCompressionQuality: @(q) });
            if (CGImageDestinationFinalize(o) && d.length && d.length <= 2300) best = d;
            CFRelease(o);
        }
        CGImageRelease(t);
    }
    CFRelease(s);
    return best;
}

static void look(void);
static NSString *some(const char *s) { NSString *n = @(s) ?: @""; return n.length > 90 ? [[n substringWithRange:[n rangeOfComposedCharacterSequencesForRange:NSMakeRange(0, 89)]] stringByAppendingString:@"…"] : n; }

static void heard(void *arg, esp_event_base_t b, int32_t ev, void *data)
{
    (void)arg; (void)b; (void)ev;
    const uint32_t id = *(const uint32_t *)data;
    dispatch_async(dispatch_get_main_queue(), ^{
        s_song = id;
        if (id == LIB_NONE) { s_title = s_artist = @""; s_cover = nil; s_new = true; look(); return; }
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{                /* the cover may be large */
            lib_track_t *t = malloc(sizeof *t);
            uint8_t *img = NULL;
            size_t len = 0;
            if (t && library_get(id, t)) {
                NSString *title = some(t->title), *artist = some(t->artist);
                NSData *c = cover_load(t, &img, &len) && img ? small([NSData dataWithBytesNoCopy:img length:len freeWhenDone:NO]) : nil;
                dispatch_async(dispatch_get_main_queue(), ^{ if (s_song == id) { s_title = title; s_artist = artist; s_cover = c; s_new = true; look(); } });
            }
            free(img);
            free(t);
        });
    });
}

static bool listening(void)
{
#if TARGET_OS_SIMULATOR                                 /* to see how it looks, without a microphone: TD_NEARBY= a song's number */
    const char *no = getenv("TD_NEARBY");
    if (no) { static int n; if (++n == 8) heard(NULL, NULL, 0, &(uint32_t){ (uint32_t)atoi(no) }); return true; }
#endif
    return ear_listening();
}

static void look(void)
{
    static bool on;                                     /* the deck has started */
    if (!mac_ready) return;
    if (!on) { on = true; td_subscribe(TD_EVT_NEARBY, heard, NULL); }
    static bool there;                                  /* ours is up, as far as we know */
    static int idle;
    const bool front = UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
    if (!listening()) {
        if (++idle == 3 && there) { ios_nearby_end(); there = false; s_new = true; }      /* a moment without is no end */
        return;
    }
    idle = 0;
    if (there && !ios_nearby_there()) { there = false; ESP_LOGI(TAG, "taken away"); }     /* back when the app is opened again */
    if (!there && !front) return;
    if (there && !s_new) return;
    const bool ok = ios_nearby_show(s_title.UTF8String, s_artist.UTF8String, s_cover.bytes, (long)s_cover.length);
    if (ok != there || s_new) ESP_LOGI(TAG, "%s: %s, cover %u bytes", ok ? "shown" : "iOS doesn't show it", s_song == LIB_NONE ? "listening" : "a song", (unsigned)s_cover.length);
    there = ok;
    s_new = false;
}

void ios_nearby_start(void)
{
    ios_nearby_end();
    [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *t) { look(); }];
}
