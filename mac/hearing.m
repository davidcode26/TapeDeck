/* work/hearing.h in both apps: when the model may run. Core ML runs it (songparts/coreml.h) */
#import <Foundation/Foundation.h>
#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <IOKit/ps/IOPowerSources.h>
#endif
#include "work/hearing.h"
#include "songparts/coreml.h"
#include "soundcategories/tags.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdatomic.h>

static const char *TAG = "hearing";

static NSURL *model_at(void) { return [NSBundle.mainBundle URLForResource:@"Ear8" withExtension:@"mlmodelc"]; }

static bool plugged(void)
{
#if TARGET_OS_IPHONE
    static _Atomic bool in;                                  /* only the main thread may ask */
    static _Atomic int64_t asked;
    const int64_t now = esp_timer_get_time();
    if (!asked || now - asked > 5000000) {
        asked = now;
        dispatch_async(dispatch_get_main_queue(), ^{
            UIDevice *d = UIDevice.currentDevice;
            d.batteryMonitoringEnabled = YES;
            in = d.batteryState == UIDeviceBatteryStateCharging || d.batteryState == UIDeviceBatteryStateFull;
        });
    }
    return in;
#else
    CFTypeRef info = IOPSCopyPowerSourcesInfo();
    if (!info) return true;
    CFStringRef from = IOPSGetProvidingPowerSourceType(info);
    const bool in = !from || !CFEqual(from, CFSTR(kIOPMBatteryPowerKey));
    CFRelease(info);
    return in;
#endif
}

bool hearing_may(void)
{
    if (@available(macOS 15, iOS 18, *)) {
        static dispatch_once_t once;
        static bool there;
        dispatch_once(&once, ^{ @autoreleasepool { there = model_at() != nil; } });
        if (!there) return false;
        @autoreleasepool {
            NSProcessInfo *p = NSProcessInfo.processInfo;
            return !p.lowPowerModeEnabled && p.thermalState <= NSProcessInfoThermalStateFair;
        }
    }
    return false;
}

static const songparts_model_t *s_open;
const songparts_model_t *hearing_open(void)
{
    const songparts_model_t *m = s_open;
    if (m) return m;
    @autoreleasepool {
        const int64_t t = esp_timer_get_time();
        char why[200];
        m = songparts_coreml_open(model_at().path.UTF8String, [NSBundle.mainBundle URLForResource:@"ear" withExtension:@"bin"].path.UTF8String, TAG_MODEL, why, sizeof why);
        if (!m) ESP_LOGE(TAG, "the model doesn't open: %s", why);
        else s_open = m, ESP_LOGI(TAG, "the model is there after %d ms", (int)((esp_timer_get_time() - t) / 1000));
    }
    return m;
}
/* Measured on a Mac with an M4 Pro: 1 at a time 70 songs a minute, 2: 110, 4: 150, 6: 175, 8 and 12: 180. A phone would only get hot */
bool hearing_ready(void) { return plugged() && hearing_may(); }
int hearing_at_once(void)
{
#if TARGET_OS_IPHONE
    return 1;
#else
    return HEARING_MOST;
#endif
}
void hearing_close(void) { s_open = NULL; songparts_coreml_close(); }
