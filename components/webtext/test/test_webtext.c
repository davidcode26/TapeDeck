/* WebText: the JSON reader, addresses, and text */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "webtext/webtext.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static char s_got[2000];
static void pair(void *ctx, const char *key, const char *value)
{
    (void)ctx;
    const size_t n = strlen(s_got);
    if (key) snprintf(s_got + n, sizeof s_got - n, "%s=%s;", key, value); else snprintf(s_got + n, sizeof s_got - n, "|");
}
/* what pair() was told, with the JSON fed `step` bytes at a time */
static const char *read_as(const char *js, size_t step, int level, bool *ok)
{
    web_json_t j;
    const size_t len = strlen(js);
    web_json_begin(&j, pair, NULL);
    if (level) j.level = (uint8_t)level;
    s_got[0] = 0;
    *ok = true;
    for (size_t at = 0; at < len && *ok; at += step) *ok = web_json_feed(&j, js + at, len - at < step ? len - at : step);
    return s_got;
}

static void json(void)
{
    bool ok;
    static const char list[] = "[ {\"name\":\"Caf\\u00e9 \\\"Q\\\"\",\"n\":128,\"on\":true,\"none\":null,\"deep\":{\"x\":[1,2,{\"y\":3}]},\"last\":\"a\\/b\"},\r\n {\"name\":\"\\ud83c\\udfb5 two\\nlines\"} ]";
    static const char *const want = "name=Caf\xC3\xA9 \"Q\";n=128;on=true;none=null;last=a/b;|name=\xF0\x9F\x8E\xB5 two lines;|";
    /* however the bytes come in, it reads the same */
    for (size_t step = 1; step < sizeof list; step += step < 8 ? 1 : 37) CHECK(!strcmp(read_as(list, step, 0, &ok), want) && ok);
    /* a single object is level 1; what is in it deeper can be read by a second reader at its level */
    CHECK(!strcmp(read_as("{\"a\":\"1\",\"in\":{\"b\":\"2\"},\"c\":3}", 3, 1, &ok), "a=1;c=3;|") && ok);
    CHECK(!strcmp(read_as("{\"a\":\"1\",\"in\":{\"b\":\"2\"},\"c\":3}", 3, 2, &ok), "b=2;|") && ok);
    CHECK(!strcmp(read_as("[]", 1, 0, &ok), "") && ok);
    /* what is no JSON is refused, and it doesn't go on after that */
    static const char *const no[] = { "<html>", "]", "nothing", "[{\"a\":\"\\uZZZZ\"}]", "[[[[[[[[[[1]]]]]]]]]]" };
    for (size_t i = 0; i < sizeof no / sizeof *no; i++) { read_as(no[i], 1, 0, &ok); CHECK(!ok); }

    /* too long a value is cut at a whole character, a long key too; nothing is written past its place */
    char big[1400] = "[{\"averyveryverylongkeythatdoesnotfit\":\"";
    size_t n = strlen(big);
    while (n < 1300) { memcpy(big + n, "\xE2\x99\xAB", 3); n += 3; }       /* a note, 3 bytes */
    strcpy(big + n, "\"}]");
    const char *got = read_as(big, 7, 0, &ok);
    CHECK(ok && !strncmp(got, "averyveryverylongkeytha=", 24));
    const size_t v = strlen(got) - 24 - 2;                  /* without ";|" */
    CHECK(v <= 511 && v >= 507 && v % 3 == 0);

    /* a value may go to a place of the caller's, and then keeps its line breaks */
    char text[40];
    web_json_t j;
    web_json_begin(&j, pair, NULL);
    j.to = text; j.to_cap = sizeof text;
    s_got[0] = 0;
    static const char lines[] = "[{\"t\":\"one\\ntwo\\tthree\"}]";
    CHECK(web_json_feed(&j, lines, sizeof lines - 1) && !strcmp(s_got, "t=one\ntwo three;|"));
}

static void addresses(void)
{
    bool tls; char h[32]; uint16_t port; const char *path;
    CHECK(web_url_split("https://a.b?x=1#y", &tls, h, sizeof h, &port, &path) && tls && port == 443 && !strcmp(h, "a.b") && !strcmp(path, "?x=1#y"));
    CHECK(web_url_split("HTTP://a:8000/x", &tls, h, sizeof h, &port, &path) && !tls && port == 8000 && !strcmp(h, "a") && !strcmp(path, "/x"));
    CHECK(web_url_split("http://a.b", &tls, h, sizeof h, &port, &path) && port == 80 && !path[0]);
    static const char *const no[] = { "", "ftp://a/", "http://", "http:///x", "http://a:0/", "http://a:99999/", "http://a:8x/", "http://u:p@a/", "http://a/x y", "http://a/\r\nEvil: 1",
                                      "http://a.name.that.is.longer.than.the.place.for.it/" };
    for (size_t i = 0; i < sizeof no / sizeof *no; i++) CHECK(!web_url_split(no[i], &tls, h, sizeof h, &port, &path));

    char u[64] = "http://x/?q="; size_t n = strlen(u);
    web_url_add(u, sizeof u, &n, "Caf\xC3\xA9 & tea/1~2_3-4.5");
    CHECK(!strcmp(u, "http://x/?q=Caf%C3%A9%20%26%20tea%2F1~2_3-4.5") && n == strlen(u));
    char small[10] = "a="; n = 2;                           /* what doesn't fit says so, and stays a string */
    web_url_add(small, sizeof small, &n, "b c d e f");
    CHECK(n >= sizeof small && strlen(small) < sizeof small);
}

static void text(void)
{
    char o[32];
    web_utf8(o, sizeof o, "  Bj\xF6rk\t\r\nJ\xF3ga \x7F ");       /* Latin-1 */
    CHECK(!strcmp(o, "Bj\xC3\xB6rk J\xC3\xB3ga"));
    web_utf8(o, sizeof o, "Bj\xC3\xB6rk");                 /* was UTF-8 already */
    CHECK(!strcmp(o, "Bj\xC3\xB6rk"));
    char cut[6];
    web_utf8(cut, sizeof cut, "ab\xE2\x99\xAB\xE2\x99\xAB");            /* the second note doesn't fit: none of it is kept */
    CHECK(!strcmp(cut, "ab\xE2\x99\xAB"));
    web_utf8(o, sizeof o, "");
    CHECK(!o[0]);
}

int main(void)
{
    json();
    addresses();
    text();
    printf("test_webtext OK\n");
    return 0;
}
