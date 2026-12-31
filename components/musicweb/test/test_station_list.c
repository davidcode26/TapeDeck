/* Station lists: a large answer in pieces of any size, what is kept of it, what it is divided into, and the file, whole and cut off */
#include "musicweb/station_list.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define OK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static void one(web_json_t *j, const char *name, const char *url, const char *code, const char *state, const char *tags, const char *codec, int hls, bool last)
{
    static int id;
    char b[900];
    const int n = snprintf(b, sizeof b, "{\"stationuuid\":\"id-%d\",\"name\":\"%s\",\"url\":\"http://no/\",\"url_resolved\":\"%s\",\"tags\":\"%s\",\"countrycode\":\"%s\",\"state\":\"%s\",\"codec\":\"%s\",\"bitrate\":128,\"hls\":%d}%s",
                           id++, name, url, tags, code, state, codec, hls, last ? "]" : ",");
    for (int i = 0; i < n; i += 7) OK(web_json_feed(j, b + i, n - i < 7 ? (size_t)(n - i) : 7));
}
int main(int argc, char **argv)
{
    OK(argc == 2);
    char path[300], b[600];
    snprintf(path, sizeof path, "%s/in-US.tsv", argv[1]);
    static sl_t l, m;
    static sl_found_t f;
    static web_json_t j;
    OK(sl_begin(&l));
    f.l = &l;
    web_json_begin(&j, sl_found_pair, &f);
    OK(web_json_feed(&j, "[", 1));
    one(&j, "KEXP 90.3 FM", "https://a/1", "US", "Washington", "indie,rock", "AAC+", 0, false);
    one(&j, "Again", "https://a/1", "US", "Washington", "indie", "MP3", 0, false);                    /* the same address */
    one(&j, "Jazz\\tNight", "https://a/2", "US", "New York", "jazz,Smooth Jazz", "MP3", 0, false);     /* a tab in its name */
    one(&j, "Ogg", "https://a/3", "US", "New York", "jazz", "OGG", 0, false);                         /* can't be played */
    one(&j, "Pieces", "https://a/4", "US", "new york", "news", "UNKNOWN", 1, false);                   /* HLS */
    one(&j, "Pictures", "https://a/5", "US", "Texas", "news", "AAC,H.264", 1, false);
    one(&j, "Berlin", "https://a/6", "DE", "Berlin", "jazz", "MP3", 0, true);
    OK(atomic_load(&l.n) == 4 && !j.bad);
    station_t s;
    char c[3];
    OK(sl_station(&l, 0, &s) && !strcmp(s.name, "KEXP 90.3 FM") && s.fm == 903 && !strcmp(s.place, "Washington") && !strcmp(s.codec, "AAC+") && s.kbps == 128 && !strcmp(s.id, "id-0"));
    OK(sl_station(&l, 1, &s) && !strcmp(s.name, "Jazz Night") && sl_station(&l, 2, &s) && !strcmp(s.codec, "HLS") && !sl_station(&l, 4, &s));
    OK(sl_code(&l, 3, c) && !strcmp(c, "DE"));
    uint32_t at[10];
    OK(sl_pick(&l, &(sl_where_t){ .code = "" }, at, 10) == 4 && sl_pick(&l, &(sl_where_t){ .code = "US" }, at, 10) == 3 && sl_pick(&l, &(sl_where_t){ .code = "" }, at, 2) == 2);
    OK(sl_pick(&l, &(sl_where_t){ .code = "US", .genre = "JAZZ" }, at, 10) == 1 && at[0] == 1 && sl_pick(&l, &(sl_where_t){ .genre = "azz" }, at, 10) == 0);
    OK(sl_pick(&l, &(sl_where_t){ .state = "New York" }, at, 10) == 2 && sl_fits(&l, 2, &(sl_where_t){ .state = "New York", .genre = "news" }));
    area_t a[10];
    OK(sl_groups(&l, &(sl_where_t){ .code = "" }, SL_COUNTRY, a, 10) == 2 && a[0].n == 3 && !strcmp(a[0].code, "US"));
    OK(sl_groups(&l, &(sl_where_t){ .code = "US" }, SL_STATE, a, 10) == 2 && a[0].n == 2 && !strcasecmp(a[0].name, "New York") && a[1].n == 1);
    OK(sl_groups(&l, &(sl_where_t){ .code = "" }, SL_GENRE, a, 10) == 5 && a[0].n == 2 && !strcmp(a[0].name, "jazz"));
    { static sl_t e; station_t k = { .name = "Bare", .url = "http://e/1" }; OK(sl_begin(&e) && sl_add(&e, &k, "US", "")); snprintf(k.url, sizeof k.url, "http://e/2"); OK(sl_add(&e, &k, "US", "")); snprintf(k.url, sizeof k.url, "http://e/3"); OK(sl_add(&e, &k, "US", "Ohio"));     /* without a state: last, though they are more */
      OK(sl_groups(&e, &(sl_where_t){ .code = "US" }, SL_STATE, a, 10) == 2 && !strcmp(a[0].name, "Ohio") && !strcmp(a[1].name, SL_NONE) && a[1].n == 2 && sl_pick(&e, &(sl_where_t){ .state = SL_NONE }, at, 10) == 2 && sl_pick(&e, &(sl_where_t){ .state = "Ohio", .genre = SL_NONE }, at, 10) == 1); sl_free(&e); }
    OK(sl_groups(&l, &(sl_where_t){ .code = "" }, SL_GENRE, a, 1) == 1 && !strcmp(a[0].name, "jazz"));

    /* the file: as it was; of one that breaks off nothing counts */
    for (int i = 0; i < 9000; i++) { station_t k = { .kbps = 64, .codec = "MP3", .tags = "pop" }; snprintf(k.name, sizeof k.name, "Station %d", i); snprintf(k.url, sizeof k.url, "http://b/%d/%0200d", i, i); snprintf(k.id, sizeof k.id, "x%d", i); OK(sl_add(&l, &k, "US", "Ohio")); }
    OK(l.pieces > 30 && sl_save(path, &l, 1234567890123));
    int64_t when = 0;
    OK(sl_begin(&m) && sl_load(path, &m, &when) && when == 1234567890123 && atomic_load(&m.n) == 9004);
    for (uint32_t i = 0; i < 9004; i++) { station_t x, y; OK(sl_station(&l, i, &x) && sl_station(&m, i, &y) && !memcmp(&x, &y, sizeof x)); }
    sl_free(&m);
    snprintf(b, sizeof b, "head -c 700000 '%s' > '%s.cut'", path, path);
    OK(!system(b));
    snprintf(b, sizeof b, "%s.cut", path);
    OK(sl_begin(&m) && !sl_load(b, &m, NULL)); sl_free(&m);
    OK(sl_begin(&m) && !sl_load("/nowhere", &m, NULL)); sl_free(&m);
    station_t k = { 0 };                     /* until it is full: then no more, and all that is in stays */
    uint32_t more = 0;
    for (int i = 0; i < 40000; i++) { snprintf(k.name, sizeof k.name, "%d", i); snprintf(k.url, sizeof k.url, "http://c/%d", i); more += sl_add(&l, &k, "", ""); }
    OK(more == SL_MOST - 9004 && sl_station(&l, 5, &k) && !strcmp(k.name, "Station 1"));
    sl_free(&l);

    snprintf(path, sizeof path, "%s/countries.tsv", argv[1]);
    const area_t w[2] = { { "The United States Of America", "US", 12853 }, { "Germany", "DE", 9264 } };
    OK(sl_save_areas(path, w, 2, 5) && sl_load_areas(path, a, 10, &when) == 2 && when == 5 && a[1].n == 9264 && !strcmp(a[1].name, "Germany") && !strcmp(a[0].code, "US"));
    OK(!sl_load(path, &l, NULL) && !sl_load_areas("/nowhere", a, 10, NULL));
    OK(sl_url_country(b, sizeof b, "US") && strstr(b, "countrycode=US") && sl_url_genre(b, sizeof b, "r&b") && strstr(b, "tag=r%26b") && sl_url_name(b, sizeof b, "caf\xC3\xA9 1") && strstr(b, "&name=caf%C3%A9%201") && !sl_url_genre(b, 40, "x"));
    puts("station lists ok");
    return 0;
}
