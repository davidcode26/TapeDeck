#include "lib/filters.h"
#include "lib/device.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef struct { int64_t at; bool on; char set[FILTERS_TEXT]; } line_t;
static char s_root[128];
static _Atomic uint32_t s_own;

void filters_init(const char *root) { snprintf(s_root, sizeof s_root, "%s", root); }
uint32_t filters_own(void) { return s_own; }

static bool good(const char *set)
{
    const size_t n = strlen(set);
    if (!n || n >= FILTERS_TEXT) return false;
    for (; *set; set++) if ((uint8_t)*set < ' ') return false;
    return true;
}
/* one device's lines into what there is so far. false: no memory */
static bool read_one(const char *path, line_t **all, int *n, int *cap)
{
    char l[FILTERS_TEXT + 40];
    FILE *f = fopen(path, "rb");
    bool ok = true;
    while (f && ok && fgets(l, sizeof l, f)) {
        char *end, *nl = strchr(l, '\n');
        if (!nl) continue;                                     /* half a line: the rest comes */
        *nl = 0;
        const long long at = strtoll(l, &end, 10);
        if (end == l || end[0] != '\t' || (end[1] != '+' && end[1] != '-') || end[2] != '\t' || !good(end + 3)) continue;
        const bool on = end[1] == '+';
        int i = 0;
        while (i < *n && strcmp((*all)[i].set, end + 3)) i++;
        if (i == *n) {
            if (*n == *cap) {
                line_t *more = realloc(*all, (size_t)(*cap += 32) * sizeof **all);
                if (!more) { ok = false; break; }
                *all = more;
            }
            (*n)++;
        } else if (at < (*all)[i].at || (at == (*all)[i].at && on)) continue;
        (*all)[i].at = at;
        (*all)[i].on = on;
        snprintf((*all)[i].set, FILTERS_TEXT, "%s", end + 3);
    }
    if (f) fclose(f);
    return ok;
}
static line_t *read_all(int *n)
{
    int cap = 32;
    line_t *all = malloc((size_t)cap * sizeof *all);
    char p[400];
    *n = 0;
    snprintf(p, sizeof p, "%s/Sync", s_root);
    DIR *d = all ? opendir(p) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 60) continue;
        snprintf(p, sizeof p, "%s/Sync/%s/filters.tsv", s_root, e->d_name);
        if (!read_one(p, &all, n, &cap)) { free(all); all = NULL; break; }
    }
    if (d) closedir(d);
    return all;
}

static bool write_down(const char *set, bool on)
{
    char dir[240], p[260];
    if (!good(set) || !s_root[0] || !device_dir(s_root, dir, sizeof dir)) return false;
    int n;
    line_t *all = read_all(&n);
    if (!all) return false;
    int64_t now = time(NULL);
    bool is = false;
    /* a clock that is behind another device's doesn't make this the older one */
    for (int i = 0; i < n; i++) if (!strcmp(all[i].set, set)) { is = all[i].on; if (now <= all[i].at) now = all[i].at + 1; }
    free(all);
    if (is == on) return true;
    snprintf(p, sizeof p, "%s/filters.tsv", dir);
    FILE *f = fopen(p, "a+b");
    if (!f) return false;
    bool ok = true;
    if (fseek(f, -1, SEEK_END) == 0) {                         /* a line torn off by a power cut is closed first */
        const int c = fgetc(f);
        fseek(f, 0, SEEK_END);
        if (c != '\n') ok = fputs("\t\n", f) >= 0;             /* and with the tab it is no set, whatever there is of it */
    }
    ok = ok && fprintf(f, "%lld\t%c\t%s\n", (long long)now, on ? '+' : '-', set) > 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok = fclose(f) == 0 && ok;
    if (ok) s_own++;
    return ok;
}
bool filters_save(const char *set) { return write_down(set, true); }
bool filters_drop(const char *set) { return write_down(set, false); }

static int last_first(const void *pa, const void *pb)
{
    const line_t *a = pa, *b = pb;
    return a->at != b->at ? (a->at < b->at ? 1 : -1) : strcmp(a->set, b->set);
}
char (*filters_all(int *n))[FILTERS_TEXT]
{
    int all, k = 0;
    *n = 0;
    line_t *l = read_all(&all);
    if (!l) return NULL;
    qsort(l, (size_t)all, sizeof *l, last_first);
    char (*out)[FILTERS_TEXT] = malloc((size_t)(all + 1) * FILTERS_TEXT);
    for (int i = 0; out && i < all; i++) if (l[i].on) memcpy(out[k++], l[i].set, FILTERS_TEXT);
    free(l);
    if (out) *n = k;
    return out;
}
