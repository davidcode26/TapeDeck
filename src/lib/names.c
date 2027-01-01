#include "lib/names.h"
#include "lib/device.h"
#include "app/psram.h"
#include <dirent.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MOST 17                                              /* this one, and as many others as the library knows (LIB_DECKS) */
static struct { char device[NAMES_TEXT], called[NAMES_TEXT], host[NAMES_TEXT]; } s_d[MOST] IN_PSRAM;      /* called: what it says; host: from its name on the network */
static int s_n;
static char s_root[128];
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

/* as much of it as there is room for, in whole characters, without what would break a line */
static void tidy(const char *in, char out[NAMES_TEXT])
{
    size_t n = 0;
    while (*in == ' ') in++;
    for (; *in && n < NAMES_TEXT - 1; in++) if ((uint8_t)*in >= ' ' && *in != 127) out[n++] = *in;
    if (((uint8_t)*in & 0xC0) == 0x80) {                     /* in the middle of one */
        while (n && ((uint8_t)out[n - 1] & 0xC0) == 0x80) n--;
        if (n) n--;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}
/* torn: it ends in the middle of a line */
static bool read_one(const char *path, char out[NAMES_TEXT], bool *torn)
{
    char l[NAMES_TEXT + 8];
    bool begins = true, any = false;
    *torn = false;
    FILE *f = fopen(path, "rb");
    while (f && fgets(l, sizeof l, f)) {
        char *nl = strchr(l, '\n');
        *torn = !nl;
        if (nl && begins) { *nl = 0; char t[NAMES_TEXT]; tidy(l, t); if (*t) { strcpy(out, t); any = true; } }
        begins = nl != NULL;
    }
    if (f) fclose(f);
    return any;
}
/* with the lock: its place, a new one if need be; -1: there are too many */
static int place(const char *device)
{
    for (int i = 0; i < s_n; i++) if (!strcmp(s_d[i].device, device)) return i;
    if (s_n == MOST || strlen(device) >= NAMES_TEXT) return -1;
    memset(&s_d[s_n], 0, sizeof s_d[s_n]);
    strcpy(s_d[s_n].device, device);
    return s_n++;
}
void names_came(void)
{
    static char p[400] IN_PSRAM;                             /* the lock's: on a board the task that handles events has little room */
    char name[NAMES_TEXT];
    bool torn;
    pthread_mutex_lock(&s_lock);
    for (int i = 0; i < s_n; i++) s_d[i].called[0] = 0;
    snprintf(p, sizeof p, "%s/Sync", s_root);
    DIR *d = *s_root ? opendir(p) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= NAMES_TEXT) continue;
        snprintf(p, sizeof p, "%s/Sync/%s/name.tsv", s_root, e->d_name);
        const int i = read_one(p, name, &torn) ? place(e->d_name) : -1;
        if (i >= 0) strcpy(s_d[i].called, name);
    }
    if (d) closedir(d);
    pthread_mutex_unlock(&s_lock);
}
/* ---- from the network ----
 * iOS tells no app what its phone is called, and yet the phone calls itself that on the network: "Annas-iPhone.local". Each device keeps what it has seen
 * there for itself, in Sync/.hosts.tsv, which isn't passed on */
static bool a_word(const char *s) { return !strncmp(s, "iPhone", 6) || !strncmp(s, "iPad", 4) || !strncmp(s, "iPod", 4) || !strncmp(s, "Mac", 3) || !strncmp(s, "iMac", 4); }
/* "Annas-iPhone.local" > "Anna's iPhone": what Apple calls a new one, without what a host's name can't have */
static bool from_host(const char *host, char out[NAMES_TEXT])
{
    size_t n = 0;
    const char *end = strchr(host, '.');
    const size_t len = end ? (size_t)(end - host) : strlen(host);
    for (size_t i = 0; i < len && n < NAMES_TEXT - 2; i++) {
        const char c = host[i];
        if (c == '\\' || (uint8_t)c <= ' ') return false;
        if (c != '-') { out[n++] = c; continue; }
        if (n > 2 && out[n - 1] == 's' && out[n - 2] != ' ' && a_word(host + i + 1)) { out[n - 1] = '\''; out[n++] = 's'; }
        if (n && out[n - 1] != ' ') out[n++] = ' ';
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    return n != 0;
}
bool names_host(const char *device, const char *host)
{
    char name[NAMES_TEXT], p[200], tmp[210];
    const size_t own = strlen(device);
    if (!*device || (!strncmp(host, device, own) && (!host[own] || host[own] == '.')) || !from_host(host, name)) return false;     /* an Android or a board: that says no more */
    pthread_mutex_lock(&s_lock);
    const int i = place(device);
    const bool news = i >= 0 && strcmp(s_d[i].host, name);
    if (news) {
        strcpy(s_d[i].host, name);
        snprintf(p, sizeof p, "%s/Sync/.hosts.tsv", s_root);
        snprintf(tmp, sizeof tmp, "%s.tmp", p);
        FILE *f = *s_root ? fopen(tmp, "wb") : NULL;
        if (f) {
            bool ok = true;
            for (int k = 0; k < s_n; k++) if (s_d[k].host[0]) ok &= fprintf(f, "%s\t%s\n", s_d[k].device, s_d[k].host) > 0;
            ok = fclose(f) == 0 && ok;
            if (ok) { remove(p); ok = rename(tmp, p) == 0; }
            if (!ok) remove(tmp);                            /* it is seen again */
        }
    }
    pthread_mutex_unlock(&s_lock);
    return news;
}
static void hosts(void)
{
    char p[200], l[2 * NAMES_TEXT + 4];
    snprintf(p, sizeof p, "%s/Sync/.hosts.tsv", s_root);
    FILE *f = fopen(p, "rb");
    pthread_mutex_lock(&s_lock);
    s_n = 0;
    while (f && fgets(l, sizeof l, f)) {
        char *tab = strchr(l, '\t'), *nl = strchr(l, '\n');
        if (!tab || !nl) continue;
        *tab = *nl = 0;
        const int i = place(l);
        if (i >= 0) tidy(tab + 1, s_d[i].host);
    }
    pthread_mutex_unlock(&s_lock);
    if (f) fclose(f);
}
/* with the lock. An iPhone only knows that it is one: then the network's name says more. "": nothing is known */
static const char *shown(int i)
{
    const char *c = s_d[i].called;
    const bool plain = !*c || !strcmp(c, "iPhone") || !strcmp(c, "iPad") || !strcmp(c, "iPod touch");
    return plain && s_d[i].host[0] ? s_d[i].host : c;
}
void names_init(const char *root, const char *mine)
{
    char dir[240], p[260], want[NAMES_TEXT], is[NAMES_TEXT] = "";
    bool torn;
    snprintf(s_root, sizeof s_root, "%s", root);
    tidy(mine, want);
    if (*want && device_dir(s_root, dir, sizeof dir)) {
        snprintf(p, sizeof p, "%s/name.tsv", dir);
        read_one(p, is, &torn);
        FILE *f = strcmp(is, want) ? fopen(p, "ab") : NULL;
        if (f) {                                             /* a line torn off by a power cut is closed first, as no name */
            fprintf(f, "%s%s\n", torn ? "\n" : "", want);
            fflush(f);
            fsync(fileno(f));
            fclose(f);
        }
    }
    hosts();
    names_came();
}
/* one that hasn't said what it is called, as those with an older version: "iPhone (b0cc)" */
static void by_kind(const char *device, char *out, size_t cap)
{
    static const char *const KIND[][2] = { { "iphone-", "iPhone" }, { "mac-", "Mac" }, { "android-", "Android" }, { "deck-", "Tape Deck" } };
    for (size_t i = 0; i < sizeof KIND / sizeof *KIND; i++) {
        const size_t n = strlen(KIND[i][0]);
        if (strncmp(device, KIND[i][0], n) || strlen(device) != n + 4 || strspn(device + n, "0123456789abcdef") != 4) continue;
        snprintf(out, cap, "%s (%s)", KIND[i][1], device + n);
        return;
    }
    snprintf(out, cap, "%s", device);
}
void names_of(const char *device, char *out, size_t cap)
{
    int at = -1, same = 0;
    pthread_mutex_lock(&s_lock);
    for (int i = 0; i < s_n; i++) if (!strcmp(s_d[i].device, device)) at = i;
    const char *is = at < 0 ? "" : shown(at), *digits = strrchr(device, '-');
    for (int i = 0; *is && i < s_n; i++) same += !strcmp(shown(i), is);
    if (!*is) by_kind(device, out, cap);
    else if (same > 1 && digits) snprintf(out, cap, "%s (%s)", is, digits + 1);
    else snprintf(out, cap, "%s", is);
    pthread_mutex_unlock(&s_lock);
}
