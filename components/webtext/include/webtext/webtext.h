#pragma once
/*
 * WebText: what a small device needs to talk with web services in text. A JSON reader that takes the answer as it comes in and
 * keeps nothing but the value it is at; a web address taken apart; text made fit for one; and text of unknown origin made
 * proper UTF-8. Portable C, no memory of its own, no network: the bytes come from you.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- JSON, as it comes in ----
 * For a list of flat objects, [{"name":"a","n":1},...], or one object: pair() is called for each name and value of the objects at
 * `level`, and with key NULL when one of them ends. Values are text, whatever they were: "1", "true", "null". What is deeper is
 * skipped; what is too long is cut, never in the middle of a character. Two readers fed the same bytes can read two levels. */
typedef struct {
    void (*pair)(void *ctx, const char *key, const char *value);     /* key NULL: that was all of this one */
    void  *ctx;
    char   key[24], val[512];
    char  *to;                              /* set after web_json_begin: where values go instead of val, with their line breaks */
    size_t to_cap;
    uint8_t level;                          /* how deep the objects are: 2 in a list, 1 for a single one */
    size_t n;
    uint8_t depth, at, esc;
    uint16_t uni, high;
    bool   is_val, bad;
} web_json_t;
void web_json_begin(web_json_t *j, void (*pair)(void *, const char *, const char *), void *ctx);
bool web_json_feed(web_json_t *j, const char *p, size_t len);        /* false: that is no JSON */

/* ---- addresses ----
 * http or https, taken apart. The path has the query and may be ""; it points into url. False: not an address one should open:
 * another scheme, a name and password in it, spaces or line breaks, no host, a port that is none. */
bool web_url_split(const char *url, bool *tls, char *host, size_t cap, uint16_t *port, const char **path);
/* Adds s at out[*n] as part of an address: all but letters, digits and -_.~ as %XX. *n >= cap afterwards: it didn't fit */
void web_url_add(char *out, size_t cap, size_t *n, const char *s);

/* ---- text ----
 * in may be UTF-8 or Latin-1: out is UTF-8, without control characters, without spaces at its ends, cut at a whole character */
void web_utf8(char *out, size_t cap, const char *in);
