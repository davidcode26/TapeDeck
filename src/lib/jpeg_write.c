#include "lib/jpeg_write.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#ifdef __APPLE__
#include <ImageIO/ImageIO.h>

static uint8_t *encode(const uint16_t *px, uint32_t stride, uint32_t w, uint32_t h, int quality, size_t *len)
{
    uint8_t *rgb = malloc((size_t)w * h * 4), *out = NULL;
    if (!rgb) return NULL;
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
        const uint16_t p = px[y * stride + x];
        uint8_t *q = rgb + (y * w + x) * 4;
        q[0] = (uint8_t)((p >> 11) * 255 / 31); q[1] = (uint8_t)((p >> 5 & 63) * 255 / 63); q[2] = (uint8_t)((p & 31) * 255 / 31); q[3] = 255;
    }
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(rgb, w, h, 8, w * 4, space, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
    CGImageRef img = c ? CGBitmapContextCreateImage(c) : NULL;
    CFMutableDataRef d = CFDataCreateMutable(NULL, 0);
    CGImageDestinationRef to = img && d ? CGImageDestinationCreateWithData(d, CFSTR("public.jpeg"), 1, NULL) : NULL;
    const double q = quality / 100.0;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &q);
    CFDictionaryRef how = CFDictionaryCreate(NULL, (const void **)&kCGImageDestinationLossyCompressionQuality, (const void **)&n, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (to) CGImageDestinationAddImage(to, img, how);
    if (to && CGImageDestinationFinalize(to) && (out = malloc((size_t)CFDataGetLength(d)))) memcpy(out, CFDataGetBytePtr(d), *len = (size_t)CFDataGetLength(d));
    if (to) CFRelease(to);
    if (d) CFRelease(d);
    CFRelease(how);
    CFRelease(n);
    CGImageRelease(img);
    CGContextRelease(c);
    CGColorSpaceRelease(space);
    free(rgb);
    return out;
}
#elif defined __ANDROID__
#include <android/data_space.h>
#include <android/bitmap.h>                                  /* libjnigraphics, Android 11 */

typedef struct { uint8_t *d; size_t n, cap; } made_t;
static bool more(void *arg, const void *p, size_t n)
{
    made_t *m = arg;
    if (n > m->cap - m->n) {
        const size_t cap = (m->n + n) * 2;
        uint8_t *d = realloc(m->d, cap);
        if (!d) return false;
        m->d = d;
        m->cap = cap;
    }
    memcpy(m->d + m->n, p, n);
    m->n += n;
    return true;
}
static uint8_t *encode(const uint16_t *px, uint32_t stride, uint32_t w, uint32_t h, int quality, size_t *len)
{
    const AndroidBitmapInfo in = { .width = w, .height = h, .stride = stride * 2, .format = ANDROID_BITMAP_FORMAT_RGB_565, .flags = ANDROID_BITMAP_FLAGS_ALPHA_OPAQUE };
    made_t m = { 0 };
    if (AndroidBitmap_compress(&in, ADATASPACE_SRGB, px, ANDROID_BITMAP_COMPRESS_FORMAT_JPEG, quality, &m, more) != ANDROID_BITMAP_RESULT_SUCCESS || !m.n) { free(m.d); return NULL; }
    *len = m.n;
    return m.d;
}
#else
#include "driver/jpeg_encode.h"

static uint8_t *encode(const uint16_t *px, uint32_t stride, uint32_t w, uint32_t h, int quality, size_t *len)
{
    const size_t size = (size_t)w * h * 2;
    size_t in_n, out_n;
    uint8_t *in = jpeg_alloc_encoder_mem(size, &(jpeg_encode_memory_alloc_cfg_t){ .buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER }, &in_n);
    uint8_t *out = jpeg_alloc_encoder_mem(size, &(jpeg_encode_memory_alloc_cfg_t){ .buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER }, &out_n);
    uint8_t *made = NULL;
    uint32_t n = 0;
    jpeg_encoder_handle_t e = NULL;
    if (in && out && jpeg_new_encoder_engine(&(jpeg_encode_engine_cfg_t){ .timeout_ms = 500 }, &e) == ESP_OK) {
        for (uint32_t y = 0; y < h; y++) memcpy(in + (size_t)y * w * 2, px + (size_t)y * stride, w * 2);
        const jpeg_encode_cfg_t how = { .width = w, .height = h, .src_type = JPEG_ENCODE_IN_FORMAT_RGB565, .sub_sample = JPEG_DOWN_SAMPLING_YUV420, .image_quality = (uint32_t)quality };
        if (jpeg_encoder_process(e, &how, in, (uint32_t)size, out, (uint32_t)out_n, &n) == ESP_OK && n && (made = malloc(n))) memcpy(made, out, *len = n);
        jpeg_del_encoder_engine(e);
    }
    free(in);
    free(out);
    return made;
}
#endif

uint8_t *jpeg_write(const uint16_t *px, uint32_t w, uint32_t h, int quality, size_t *len)
{
    const uint32_t tw = w & ~15u, th = h & ~15u;
    return tw && th ? encode(px + (h - th) / 2 * w + (w - tw) / 2, w, tw, th, quality, len) : NULL;
}
