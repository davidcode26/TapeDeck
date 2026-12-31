#ifndef TD_NO_DLNA                          /* see dlna.h */
#include "server/dlna.h"
#include "webtext/webtext.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- finding: HTTP in single packets, to everybody ---- */
size_t dl_search(char *out, size_t cap, const char *what)
{
    const int n = snprintf(out, cap, "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: %s\r\n\r\n", what);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

bool dl_reply(const char *p, size_t len, const uint8_t from[4], char *url, size_t cap)
{
    char line[200], host[128], ip[16];
    bool tls;
    uint16_t port;
    const char *path;
    if (len < 12 || memcmp(p, "HTTP/1.", 7) || memcmp(p + 8, " 200", 4)) return false;
    for (size_t i = 0; i < len;) {
        size_t k = 0;
        while (i + k < len && p[i + k] != '\n') k++;
        if (k > 9 && k < sizeof line && !strncasecmp(p + i, "LOCATION:", 9)) {
            memcpy(line, p + i + 9, k - 9);
            line[k - 9] = 0;
            char *u = line + strspn(line, " \t");
            u[strcspn(u, " \t\r")] = 0;
            snprintf(ip, sizeof ip, "%u.%u.%u.%u", from[0], from[1], from[2], from[3]);
            return web_url_split(u, &tls, host, sizeof host, &port, &path) && !tls && !strcmp(host, ip) && (size_t)snprintf(url, cap, "%s", u) < cap;
        }
        i += k + 1;
    }
    return false;
}

/* ---- names ---- */
static const char *bare(const char *name) { const char *c = strrchr(name, ':'); return c ? c + 1 : name; }      /* "dc:title": the first part is up to them */
#define IS(s)    (!strcmp(name, s))
#define TEXT(to) web_utf8(to, sizeof (to), v)

static bool copy(char *out, size_t cap, const char *v)      /* cut short it would be something else */
{
    v += strspn(v, " \t\r\n");
    size_t n = strlen(v);
    while (n && strchr(" \t\r\n", v[n - 1])) n--;
    if (n >= cap) { out[0] = 0; return false; }
    memmove(out, v, n);
    out[n] = 0;
    return true;
}

/* ---- its description ---- */
static void about_tag(void *ctx, const char *name, const char *key, const char *v)
{
    dl_about_t *a = ctx;
    (void)v;
    if (!key && !strcmp(bare(name), "service")) a->t_type[0] = a->t_control[0] = 0;
}

static void about_text(void *ctx, const char *name, const char *v)
{
    dl_about_t *a = ctx;
    name = bare(name);
    if (IS("friendlyName") && !a->name[0]) TEXT(a->name);                    /* the first: others are of parts of it */
    else if (IS("UDN") && !a->udn[0]) copy(a->udn, sizeof a->udn, v);
    else if (IS("URLBase")) copy(a->base, sizeof a->base, v);
    else if (IS("serviceType")) copy(a->t_type, sizeof a->t_type, v);
    else if (IS("controlURL")) copy(a->t_control, sizeof a->t_control, v);
    else if (IS("service") && !a->control[0] && strstr(a->t_type, ":ContentDirectory:")) {
        memcpy(a->type, a->t_type, sizeof a->type);
        memcpy(a->control, a->t_control, sizeof a->control);
    }
}

void dl_about_begin(dl_about_t *a)
{
    memset(a, 0, sizeof *a);
    sub_xml_begin(&a->xml, about_tag, a);
    a->xml.text = about_text;
}

bool dl_join(char *out, size_t cap, const char *base, const char *rel)
{
    bool tls;
    char host[128], other[128];
    uint16_t port, oport;
    const char *path, *opath;
    if (!rel[0] || strpbrk(rel, " \r\n\t") || !web_url_split(base, &tls, host, sizeof host, &port, &path)) return false;
    if (strstr(rel, "://") && strcspn(rel, ":") < strcspn(rel, "/?")) {
        bool otls;
        return web_url_split(rel, &otls, other, sizeof other, &oport, &opath) && !strcasecmp(host, other) && (size_t)snprintf(out, cap, "%s", rel) < cap;
    }
    if (tls || !strncmp(rel, "//", 2)) return false;
    size_t dir = 0;
    if (rel[0] != '/') { dir = strcspn(path, "?"); while (dir && path[dir - 1] != '/') dir--; }
    return (size_t)snprintf(out, cap, "http://%s:%u%.*s%s%s", host, port, (int)dir, path, rel[0] == '/' || dir ? "" : "/", rel) < cap;
}

/* ---- questions ---- */
static bool add(char *out, size_t cap, size_t *n, const char *s)
{
    const size_t k = strlen(s);
    if (*n + k >= cap) return false;
    memcpy(out + *n, s, k + 1);
    *n += k;
    return true;
}

static bool add_text(char *out, size_t cap, size_t *n, const char *s)
{
    for (; *s; s++) {
        const char one[2] = { *s, 0 };
        if (!add(out, cap, n, *s == '&' ? "&amp;" : *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '"' ? "&quot;" : one)) return false;
    }
    return true;
}

size_t dl_question(char *out, size_t cap, char action[96], const char *type, dl_ask_t ask, const char *id, uint32_t from, uint32_t count)
{
    const char *verb = ask == DL_SEARCH ? "Search" : "Browse";
    char theirs[SUB_ID], nums[120];
    size_t n = 0;
    if ((size_t)snprintf(action, 96, "%s#%s", type, verb) >= 96) return 0;
    snprintf(nums, sizeof nums, "<StartingIndex>%lu</StartingIndex><RequestedCount>%lu</RequestedCount>", (unsigned long)from, (unsigned long)count);
    bool ok = add(out, cap, &n, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:") &&
              add(out, cap, &n, verb) && add(out, cap, &n, " xmlns:u=\"") && add_text(out, cap, &n, type) && add(out, cap, &n, "\">");
    if (ask == DL_SEARCH) ok = ok && add(out, cap, &n, "<ContainerID>0</ContainerID><SearchCriteria>") && add_text(out, cap, &n, id) && add(out, cap, &n, "</SearchCriteria>");
    else {
        dl_id_out(theirs, id);
        ok = ok && add(out, cap, &n, "<ObjectID>") && add_text(out, cap, &n, theirs) && add(out, cap, &n, "</ObjectID><BrowseFlag>") &&
             add(out, cap, &n, ask == DL_ITSELF ? "BrowseMetadata" : "BrowseDirectChildren") && add(out, cap, &n, "</BrowseFlag>");
    }
    ok = ok && add(out, cap, &n, "<Filter>*</Filter>") && add(out, cap, &n, nums) && add(out, cap, &n, "<SortCriteria></SortCriteria></u:") && add(out, cap, &n, verb) && add(out, cap, &n, "></s:Body></s:Envelope>\r\n");
    return ok ? n : 0;
}

/* ---- answers ---- */
bool dl_id_in(char out[SUB_ID], const char *v)
{
    size_t n = 0;
    out[0] = 0;
    for (; *v; v++) {
        const bool code = *v == '/' || *v == '%' || (uint8_t)*v < 0x20;
        if (n + (code ? 3 : 1) >= SUB_ID) { out[0] = 0; return false; }
        if (code) n += (size_t)snprintf(out + n, 4, "%%%02X", (uint8_t)*v); else out[n++] = *v;
        out[n] = 0;
    }
    return n > 0;
}

void dl_id_out(char out[SUB_ID], const char *v)
{
    size_t n = 0;
    for (; *v && n < SUB_ID - 1; v++) {
        const char x[3] = { v[0] == '%' ? v[1] : 0, v[0] == '%' && v[1] ? v[2] : 0, 0 };
        if (x[0] && x[1]) { out[n++] = (char)strtol(x, NULL, 16); v += 2; } else out[n++] = *v;
    }
    out[n] = 0;
}

static uint32_t hash(uint32_t h, const char *s) { while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
static uint64_t number_of(const char *url)                   /* its address, without the computer: that is another number when it is asked another way */
{
    const char *p = strstr(url, "://");
    p = p ? strchr(p + 3, '/') : NULL;
    if (!p) p = url;
    return (uint64_t)hash(2166136261u, p) << 32 | hash(0x5bd1e995u, p);
}

/* "http-get:*:audio/mpeg:DLNA.ORG_PN=MP3;DLNA.ORG_OP=01" */
static const char *suffix_of(const char *proto)
{
    static const struct { const char *mime, *s; } k[] = {
        { "audio/mpeg", "mp3" }, { "audio/mp3", "mp3" }, { "audio/x-mp3", "mp3" }, { "audio/x-mpeg", "mp3" }, { "audio/mp4", "m4a" }, { "audio/x-m4a", "m4a" }, { "audio/m4a", "m4a" }, { "audio/flac", "flac" }, { "audio/x-flac", "flac" },
        { "audio/ogg", "ogg" }, { "audio/x-ogg", "ogg" }, { "application/ogg", "ogg" }, { "audio/opus", "opus" }, { "audio/wav", "wav" }, { "audio/x-wav", "wav" }, { "audio/wave", "wav" }, { "audio/vnd.wave", "wav" }, { "audio/aiff", "aiff" }, { "audio/x-aiff", "aiff" } };
    if (strncasecmp(proto, "http-get:", 9)) return NULL;
    const char *m = strchr(proto + 9, ':');
    if (!m) return NULL;
    const size_t n = strcspn(++m, ":;");
    for (size_t i = 0; i < sizeof k / sizeof *k; i++) if (strlen(k[i].mime) == n && !strncasecmp(m, k[i].mime, n)) return k[i].s;
    return strncasecmp(m, "audio/", 6) || !strncasecmp(m, "audio/L16", 9) ? NULL : "?";      /* bare samples: nothing to make a file of */
}

/* "0:03:21.500" */
static uint32_t seconds_of(const char *v)
{
    uint32_t s = 0, part = 0;
    for (; *v && *v != '.'; v++) {
        if (*v == ':') { s = (s + part) * 60; part = 0; }
        else if (*v >= '0' && *v <= '9') part = part * 10 + (uint32_t)(*v - '0');
        if (s > 360000 || part > 360000) return 0;
    }
    return s + part;
}

static void in_tag(void *ctx, const char *name, const char *key, const char *v)
{
    dl_answer_t *a = ctx;
    name = bare(name);
    if (!key) {
        if (IS("item") || IS("container")) { a->item = IS("item"); a->box = !a->item; }
        return;
    }
    if (IS("item") || IS("container")) {
        if (!strcmp(key, "id")) {            /* the first there is of a new one */
            memset(&a->s, 0, sizeof a->s);
            memset(&a->a, 0, sizeof a->a);
            a->cls[0] = a->creator[0] = a->file[0] = a->mp3[0] = a->art[0] = 0;
            a->made = false;
            dl_id_in(IS("item") ? a->s.id : a->a.id, v);
        }
        else if (!strcmp(key, "childCount")) { const long n = strtol(v, NULL, 10); a->a.songs = (uint16_t)(n > 0 && n < 65536 ? n : 0); }
    } else if (IS("artist")) {
        if (!strcmp(key, "role")) copy(a->role, sizeof a->role, v);
    } else if (IS("res")) {
        if (!strcmp(key, "protocolInfo")) snprintf(a->proto, sizeof a->proto, "%.95s", v);
        else if (!strcmp(key, "size")) a->size = strtoull(v, NULL, 10);
        else if (!strcmp(key, "duration")) a->seconds = seconds_of(v);
    }
}

static void resource(dl_answer_t *a, const char *v)
{
    const char *x = suffix_of(a->proto);
    const bool made = strstr(a->proto, "DLNA.ORG_CI=1") != NULL;
    char url[AIR_URL];
    if (x && copy(url, sizeof url, v)) {
        if (!a->file[0] || (a->made && !made)) {
            memcpy(a->file, url, sizeof url);
            a->made = made;
            snprintf(a->s.suffix, sizeof a->s.suffix, "%s", x);
            a->s.size = a->size;
        }
        if (!strcmp(x, "mp3") && !a->mp3[0]) memcpy(a->mp3, url, sizeof url);
        if (a->seconds && !a->s.seconds) a->s.seconds = a->seconds;
    }
    a->proto[0] = 0;
    a->size = a->seconds = 0;
}

static void in_text(void *ctx, const char *name, const char *v)
{
    dl_answer_t *a = ctx;
    name = bare(name);
    if (IS("title")) { TEXT(a->s.title); TEXT(a->a.name); }
    else if (IS("class")) copy(a->cls, sizeof a->cls, v);
    else if (IS("creator")) TEXT(a->creator);
    else if (IS("artist")) {
        if (!strcasecmp(a->role, "AlbumArtist")) TEXT(a->s.album_artist); else if (!a->s.artist[0]) TEXT(a->s.artist);
        a->role[0] = 0;
    }
    else if (IS("album")) TEXT(a->s.album);
    else if (IS("genre")) { if (!a->s.genre[0]) TEXT(a->s.genre); }
    else if (IS("originalTrackNumber")) { const long n = strtol(v, NULL, 10); a->s.track = (uint16_t)(n > 0 && n < 65536 ? n : 0); }
    else if (IS("albumArtURI")) { if (!a->art[0]) copy(a->art, sizeof a->art, v); }
    else if (IS("res")) resource(a, v);
    else if (IS("item") && a->item) {
        a->item = false;
        a->seen++;
        if (strncmp(a->cls, "object.item.audioItem", 21) || strstr(a->cls, "audioBroadcast") || !a->s.id[0] || !a->file[0] || a->n_songs >= a->max_songs) return;      /* a station has no end */
        if (!a->s.artist[0]) memcpy(a->s.artist, a->creator, sizeof a->s.artist);
        /* it has no id for an album: made of its name, and whose it is if that is said */
        snprintf(a->s.album_id, sizeof a->s.album_id, "%08lx", (unsigned long)hash(hash(2166136261u, a->s.album), a->s.album_artist));
        if (a->art[0]) memcpy(a->s.cover, a->s.id, sizeof a->s.cover);
        if (a->same) a->same[a->n_songs] = number_of(a->file);
        a->songs[a->n_songs++] = a->s;
    } else if (IS("container") && a->box) {
        a->box = false;
        a->seen++;
        a->a.list = strstr(a->cls, "playlistContainer") != NULL;
        memcpy(a->a.artist, a->s.artist[0] ? a->s.artist : a->creator, sizeof a->a.artist);
        if (!a->a.id[0] || strstr(a->cls, "photo") || strstr(a->cls, "video") || a->n_boxes >= a->max_boxes) return;
        a->boxes[a->n_boxes++] = a->a;
    }
}

static void out_tag(void *ctx, const char *name, const char *key, const char *v)
{
    (void)v;
    name = bare(name);
    if (!key && (IS("BrowseResponse") || IS("SearchResponse"))) ((dl_answer_t *)ctx)->ok = true;
}
static void out_text(void *ctx, const char *name, const char *v)
{
    name = bare(name);
    if (IS("TotalMatches")) ((dl_answer_t *)ctx)->total = (uint32_t)strtoul(v, NULL, 10);
}
static void out_char(void *ctx, const char *name, char c) { if (!strcmp(bare(name), "Result")) sub_xml_feed(&((dl_answer_t *)ctx)->in, &c, 1); }

void dl_answer_begin(dl_answer_t *a)
{
    a->n_songs = a->n_boxes = 0;
    a->seen = a->total = 0;
    a->ok = a->item = a->box = a->made = false;
    a->file[0] = a->mp3[0] = a->art[0] = a->cls[0] = a->role[0] = a->proto[0] = a->creator[0] = 0;
    a->size = a->seconds = 0;
    memset(&a->s, 0, sizeof a->s);
    memset(&a->a, 0, sizeof a->a);
    sub_xml_begin(&a->out, out_tag, a);
    a->out.text = out_text;
    a->out.chr = out_char;
    sub_xml_begin(&a->in, in_tag, a);
    a->in.text = in_text;
}

/* ---- on the network ---- */
#ifndef MD_NO_NET
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include "esp_timer.h"

int dl_browse(const char *what, char (*urls)[128], int max, uint32_t ms, bool (*go_on)(void *), void *arg)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return 0;
    const uint8_t ttl = 4;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(1900) };
    to.sin_addr.s_addr = htonl(0xEFFFFFFAu);                  /* 239.255.255.250 */
    char p[1024], url[128];
    const size_t n = dl_search(p, sizeof p, what);
    int got = 0;
    const int64_t t0 = esp_timer_get_time();
    for (int64_t asked = t0 - 1000000; n && got < max && go_on(arg);) {
        const int64_t now = esp_timer_get_time();
        if (now - t0 > ms * 1000ll) break;
        if (now - asked >= 1000000) { asked = now; dl_search(p, sizeof p, what); (void)sendto(fd, p, n, 0, (struct sockaddr *)&to, sizeof to); }
        fd_set s;
        FD_ZERO(&s);
        FD_SET(fd, &s);
        struct timeval tv = { .tv_usec = 200000 };
        const int there = select(fd + 1, &s, NULL, NULL, &tv);
        if (there < 0) break;
        if (!there) continue;
        struct sockaddr_in from = { 0 };
        socklen_t len = sizeof from;
        const ssize_t k = recvfrom(fd, p, sizeof p, 0, (struct sockaddr *)&from, &len);
        if (k < 0) break;
        if (!dl_reply(p, (size_t)k, (const uint8_t *)&from.sin_addr, url, sizeof url)) continue;
        bool knew = false;
        for (int i = 0; i < got && !knew; i++) knew = !strcmp(urls[i], url);
        if (!knew) memcpy(urls[got++], url, sizeof url);
    }
    close(fd);
    return got;
}
#endif
#endif
