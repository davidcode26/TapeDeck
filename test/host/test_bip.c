/* Host test for src/bt/bip_xml.c */
#include "bt/bip_xml.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static void pick(const char *xml, uint32_t max, bool ok, uint32_t ew, uint32_t eh)
{
    uint32_t w, h;
    bool r = bip_pick_jpeg(xml, strlen(xml), max, &w, &h);
    printf("max %4u -> %s %ux%u\n", (unsigned)max, r ? "pick" : "none", (unsigned)w, (unsigned)h);
    CHECK(r == ok);
    if (ok) CHECK(w == ew && h == eh);
}

int main(int argc, char **argv)
{
    const char *spec =   /* the example from the BIP spec */
        "<image-properties version=\"1.0\" handle=\"1000001\">\r\n"
        "<native encoding=\"JPEG\" pixel=\"1280*1024\" size=\"1048576\"/>\r\n"
        "<variant encoding=\"JPEG\" pixel=\"640*480\" />\r\n"
        "<variant encoding=\"JPEG\" pixel=\"160*120\" />\r\n"
        "<variant encoding=\"GIF\" pixel=\"80*60-640*480\"/>\r\n"
        "</image-properties>";
    pick(spec, 1000, true, 640, 480);
    pick(spec, 2000, true, 1280, 1024);
    pick(spec, 100, false, 0, 0);

    const char *iphone =  /* typical phone: square native plus a scalable range */
        "<image-properties version='1.0' handle='0000042'>"
        "<native encoding='JPEG' pixel='3000*3000' size='812345'/>"
        "<variant encoding='JPEG' pixel='200*200-1500*1500'/>"
        "</image-properties>";
    pick(iphone, 1000, true, 1000, 1000);
    pick(iphone, 150, false, 0, 0);

    const char *png_only = "<image-properties><native encoding=\"PNG\" pixel=\"500*500\"/></image-properties>";
    pick(png_only, 1000, false, 0, 0);

    char d[160];
    size_t n = bip_descriptor(d, sizeof d, 1000, 1000);
    CHECK(n > 0 && strstr(d, "pixel=\"1000*1000\"") && strstr(d, "encoding=\"JPEG\""));
    CHECK(bip_descriptor(d, 10, 1, 1) == 0);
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
