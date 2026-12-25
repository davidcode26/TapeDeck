/*
 * Reads a JSON answer from standard input, as a web service sends it, and prints the names and values of each object in the list.
 *
 *   cc -std=c11 -Iinclude src/webtext.c examples/stations.c -o stations
 *   echo '[{"name":"Radio One","bitrate":128},{"name":"Zwei"}]' | ./stations
 */
#include <stdio.h>

#include "webtext/webtext.h"

static void pair(void *ctx, const char *key, const char *value)
{
    int *objects = ctx;
    if (key) printf("  %s: %s\n", key, value);
    else printf("-- that was number %d\n", ++*objects);
}

int main(void)
{
    web_json_t j;
    int objects = 0;
    char buf[64];                                           /* small on purpose: the reader doesn't need the answer in one piece */
    size_t n;
    web_json_begin(&j, pair, &objects);
    while ((n = fread(buf, 1, sizeof buf, stdin)) > 0)
        if (!web_json_feed(&j, buf, n)) { fprintf(stderr, "that is no JSON\n"); return 1; }
    return 0;
}
