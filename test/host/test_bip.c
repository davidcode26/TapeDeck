/* Host test for src/bt/bip_xml.c */
#include "bt/bip_xml.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

int main(int argc, char **argv)
{
    /* JPEG SOF parsing: a hand-made header (SOI, APP0, SOF0 for 640x480) */
    {
        static const uint8_t j[] = { 0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x04, 0x4A, 0x46,
                                     0xFF, 0xC0, 0x00, 0x11, 0x08, 0x01, 0xE0, 0x02, 0x80, 0x03 };
        uint16_t w = 0, h = 0;
        CHECK(jpeg_size(j, sizeof j, &w, &h) && w == 640 && h == 480);
        CHECK(!jpeg_size(j + 1, sizeof j - 1, &w, &h));
        if (argc > 1) {                          /* the real cover from the test run */
            FILE *f = fopen(argv[1], "rb");
            static uint8_t buf[1 << 20];
            size_t n = f ? fread(buf, 1, sizeof buf, f) : 0;
            if (f) fclose(f);
            CHECK(jpeg_size(buf, n, &w, &h));
            printf("cover.jpg is %ux%u\n", w, h);
        }
    }
    puts("test_bip OK");
    return 0;
}
