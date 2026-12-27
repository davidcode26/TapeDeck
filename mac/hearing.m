/* work/hearing.h with Core ML, in both apps: on the Neural Engine, or on the processor. Not on the graphics chip: an iPhone doesn't let an app use that
 * while another one is on the screen. */
#import <CoreML/CoreML.h>
#import <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#else
#import <IOKit/ps/IOPowerSources.h>
#endif
#include "work/hearing.h"
#include "songparts/record.h"
#include "lib/tags.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdatomic.h>

static const char *TAG = "hearing";
enum { DIM = 512 };
static MLModel *s_model;
static NSString *s_in_name, *s_out_name;
static NSData *s_ear;                                        /* the mean, and then the base */
static songparts_model_t s_m;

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

static bool hear(void *arg, const float *spectrum, float *vector)
{
    @autoreleasepool {
        NSError *e = nil;
        MLMultiArray *a = [[MLMultiArray alloc] initWithShape:@[@1, @(SONGPARTS_FRAMES), @(SONGPARTS_BANDS)] dataType:MLMultiArrayDataTypeFloat32 error:&e];      /* each call its own: several songs are heard at a time */
        if (!a) return false;
        [a getMutableBytesWithHandler:^(void *to, NSInteger size, NSArray<NSNumber *> *strides) {
            const NSInteger row = strides[1].integerValue;
            for (int i = 0; i < SONGPARTS_FRAMES; i++) memcpy((float *)to + i * row, spectrum + i * SONGPARTS_BANDS, SONGPARTS_BANDS * sizeof(float));
        }];
        id<MLFeatureProvider> in = [[MLDictionaryFeatureProvider alloc] initWithDictionary:@{ s_in_name: a } error:&e];
        MLMultiArray *out = in ? [[s_model predictionFromFeatures:in error:&e] featureValueForName:s_out_name].multiArrayValue : nil;
        if (out.count != DIM) { ESP_LOGW(TAG, "the model gives nothing: %s", e.localizedDescription.UTF8String ?: "?"); return false; }
        const MLMultiArrayDataType kind = out.dataType;
        __block bool ok = true;
        [out getBytesWithHandler:^(const void *from, NSInteger size) {
            if (kind == MLMultiArrayDataTypeFloat16) for (int i = 0; i < DIM; i++) vector[i] = ((const __fp16 *)from)[i];
            else if (kind == MLMultiArrayDataTypeFloat32) memcpy(vector, from, DIM * sizeof(float));
            else ok = false;
        }];
        return ok;
    }
}

const songparts_model_t *hearing_open(void)
{
    if (s_model) return &s_m;
    @autoreleasepool {
        const int64_t t = esp_timer_get_time();
        NSError *e = nil;
        MLModelConfiguration *c = [MLModelConfiguration new];
        c.computeUnits = MLComputeUnitsCPUAndNeuralEngine;
        NSURL *ear = [NSBundle.mainBundle URLForResource:@"ear" withExtension:@"bin"], *at = model_at();
        s_ear = ear ? [NSData dataWithContentsOfURL:ear] : nil;
        if (at && s_ear.length == (1 + SONGPARTS_SOUND) * DIM * sizeof(float)) s_model = [MLModel modelWithContentsOfURL:at configuration:c error:&e];
        s_in_name = s_model.modelDescription.inputDescriptionsByName.allKeys.firstObject;
        s_out_name = s_model.modelDescription.outputDescriptionsByName.allKeys.firstObject;
        if (!s_model || !s_in_name || !s_out_name) {
            ESP_LOGE(TAG, "the model doesn't open: %s", e.localizedDescription.UTF8String ?: "a file is missing");
            hearing_close();
            return NULL;
        }
        s_m = (songparts_model_t){ .hear = hear, .dim = DIM, .mean = s_ear.bytes, .base = (const float *)s_ear.bytes + DIM, .version = TAG_MODEL };
        ESP_LOGI(TAG, "the model is there after %d ms", (int)((esp_timer_get_time() - t) / 1000));
    }
    return &s_m;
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
void hearing_close(void) { s_model = nil; s_ear = nil; s_in_name = s_out_name = nil; }
