/* songparts/coreml.h */
#import <CoreML/CoreML.h>
#include "songparts/coreml.h"

enum { DIM = 512 };
static MLModel *s_model;
static NSString *s_in_name, *s_out_name;
static NSData *s_ear;                                        /* the mean, and then the base */
static songparts_model_t s_m;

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
        if (out.count != DIM) { NSLog(@"songparts: the model gives nothing: %@", e.localizedDescription ?: @"?"); return false; }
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

const songparts_model_t *songparts_coreml_open(const char *model, const char *ear, uint16_t version, char *why, size_t cap)
{
    if (why && cap) *why = 0;
    if (s_model) return &s_m;
    if (@available(macOS 15, iOS 18, *)) @autoreleasepool {
        NSError *e = nil;
        MLModelConfiguration *c = [MLModelConfiguration new];
        c.computeUnits = MLComputeUnitsCPUAndNeuralEngine;
        s_ear = ear ? [NSData dataWithContentsOfFile:@(ear)] : nil;
        if (model && s_ear.length == (1 + SONGPARTS_SOUND) * DIM * sizeof(float)) s_model = [MLModel modelWithContentsOfURL:[NSURL fileURLWithPath:@(model)] configuration:c error:&e];
        s_in_name = s_model.modelDescription.inputDescriptionsByName.allKeys.firstObject;
        s_out_name = s_model.modelDescription.outputDescriptionsByName.allKeys.firstObject;
        if (!s_model || !s_in_name || !s_out_name) {
            if (why && cap) snprintf(why, cap, "%s", e.localizedDescription.UTF8String ?: "a file is missing, or isn't what it should be");
            songparts_coreml_close();
            return NULL;
        }
        s_m = (songparts_model_t){ .hear = hear, .dim = DIM, .mean = s_ear.bytes, .base = (const float *)s_ear.bytes + DIM, .version = version };
        return &s_m;
    }
    if (why && cap) snprintf(why, cap, "this system is too old for it");
    return NULL;
}
void songparts_coreml_close(void) { s_model = nil; s_ear = nil; s_in_name = s_out_name = nil; }
