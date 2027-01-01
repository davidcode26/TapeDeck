/* What a board says when it is looked for on the network (mdns_say.c), read with what it asks by (mdns_ask.c) and by hand; damaged questions. */
#include "minimdns/mdns_ask.h"
#include "minimdns/mdns_say.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static const char SV[] = "_tapedeck._tcp.local";
static const uint8_t IP[4] = { 192, 168, 7, 9 };

static bool whole(const md_found_t *f)
{
    char v[40];
    const md_service_t *s = &f->s[0];
    return f->n == 1 && !strcmp(s->name, "board-07de") && s->port == 5000 && !strcmp(s->host, "board-07de.local") && !memcmp(s->ip, IP, 4) &&
           md_txt(s, "group", v, sizeof v) && !strcmp(v, "0123456789abcdef") && md_txt(s, "NAME", v, sizeof v) && !strcmp(v, "board-07de") && md_txt(s, "music", v, 5) && !strcmp(v, "4540") &&
           !md_txt(s, "music", v, 4) && !md_txt(s, "nam", v, sizeof v) && !md_txt(s, "path", v, sizeof v);
}
static char s_said[80];
static void said(const char *name, bool here) { snprintf(s_said, sizeof s_said, "%c%s", here ? '+' : '-', name); }
int main(void)
{
    ms_what_t w = { .service = SV, .name = "board-07de", .port = 5000 };
    memcpy(w.ip, IP, 4);
    CHECK(ms_txt(&w, "group", "0123456789abcdef") && ms_txt(&w, "name", "board-07de") && ms_txt(&w, "music", "4540"));
    char big[200]; memset(big, 'x', 199); big[199] = 0; const size_t was = w.n_txt; CHECK(!ms_txt(&w, "big", big) && w.n_txt == was);
    uint8_t q[512], a[MS_MOST], c[MS_MOST];
    /* one answer says it all */
    size_t n = md_question(q, sizeof q, SV, NULL, MD_PTR);
    for (int direct = 0; direct < 2; direct++) {
        q[0] = 0x12; q[1] = 0x34;
        const size_t k = ms_answer(a, &w, q, n, direct);
        md_found_t f = { .service = SV };
        CHECK(k && md_answer(&f, a, k) && whole(&f) && !md_answer(&f, a, k));
        CHECK(direct ? a[0] == 0x12 && a[1] == 0x34 && a[5] == 1 : !a[0] && !a[1] && !a[5]);       /* RFC 6762, 6.7 and 18 */
        CHECK(a[2] == 0x84 && a[7] == 1 && a[11] == 3);
    }
    /* asked for in pieces, in capitals too, and only for what is ours */
    CHECK(ms_answer(a, &w, q, md_question(q, sizeof q, "BOARD-07DE.local", NULL, MD_A), true));
    uint8_t ip[4]; CHECK(md_address(a, ms_answer(a, &w, q, md_question(q, sizeof q, "board-07de.local", NULL, MD_A), false), "board-07de.local", ip) && !memcmp(ip, IP, 4));
    CHECK(ms_answer(a, &w, q, md_question(q, sizeof q, SV, "board-07de", MD_SRV), true) && a[7] == 1 && a[11] == 1);
    CHECK(ms_answer(a, &w, q, md_question(q, sizeof q, SV, "board-07de", MD_TXT), true) && a[7] == 1 && !a[11]);
    CHECK(ms_answer(a, &w, q, md_question(q, sizeof q, SV, "board-07de", 255), true) && a[7] == 2);
    CHECK(!ms_answer(a, &w, q, md_question(q, sizeof q, SV, "board-1111", MD_SRV), true) && !ms_answer(a, &w, q, md_question(q, sizeof q, "board-1111.local", NULL, MD_A), true));
    CHECK(!ms_answer(a, &w, q, md_question(q, sizeof q, "_http._tcp.local", NULL, MD_PTR), true) && !ms_answer(a, &w, q, md_question(q, sizeof q, "board-07de.local", NULL, 28), true));      /* no IPv6 */
    n = ms_news(a, &w, false); md_found_t f = { .service = SV }; CHECK(md_answer(&f, a, n) && whole(&f) && a[7] == 4);
    CHECK(!ms_answer(c, &w, a, n, false));                                                       /* its own, coming back */
    n = ms_news(a, &w, true); CHECK(n && a[7] == 1 && !memcmp(a + 12 + sizeof SV + 1 + 4, "\0\0\0\0", 4));       /* goodbye: 0 s */
    /* what others hear of it: it is here, it goes; not from a question, nor of another service */
    ms_news(a, &w, false); s_said[0] = 0; md_said(a, ms_news(a, &w, false), SV, said); CHECK(!strcmp(s_said, "+board-07de"));
    s_said[0] = 0; md_said(a, ms_news(a, &w, true), SV, said); CHECK(!strcmp(s_said, "-board-07de"));
    s_said[0] = 0; md_said(a, ms_news(a, &w, true), "_http._tcp.local", said); md_said(q, md_question(q, sizeof q, SV, NULL, MD_PTR), SV, said); CHECK(!s_said[0]);
    /* a second name, which other decks may answer to as well: only its address, and not as ours alone */
    w.also = "tapedeck"; CHECK(md_address(a, ms_answer(a, &w, q, md_question(q, sizeof q, "TapeDeck.local", NULL, MD_A), false), "tapedeck.local", ip) && !memcmp(ip, IP, 4) && a[7] == 1);
    { const size_t cls = 12 + sizeof "\x8tapedeck\x5local" + 2; CHECK(!a[cls] && a[cls + 1] == 1); }
    CHECK(!ms_answer(a, &w, q, md_question(q, sizeof q, "tapedeck.local", NULL, 28), true) && ms_news(a, &w, false) && a[7] == 5);
    w.also = NULL; CHECK(!ms_answer(a, &w, q, md_question(q, sizeof q, "tapedeck.local", NULL, MD_A), true));
    /* anything at all may come */
    n = md_question(q, sizeof q, SV, "board-07de", 255); srand(3);
    for (int i = 0; i < 400000; i++) {
        const size_t m = (size_t)rand() % (n + 1);
        uint8_t *b = malloc(m ? m : 1);
        memcpy(b, q, m);
        for (int k = rand() % 6; m && k; k--) b[(size_t)rand() % m] = (uint8_t)rand();
        CHECK(ms_answer(a, &w, b, m, rand() & 1) <= MS_MOST);
        md_said(b, m, SV, said);
        free(b);
    }
    puts("being found on the network: ok");
}
