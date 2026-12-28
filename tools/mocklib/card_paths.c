/* See card_paths.h */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static char s_card[700];
void card_at(const char *folder) { snprintf(s_card, sizeof s_card, "%s", folder); }
const char *card_path(const char *path)
{
    static _Thread_local char buf[4][1400];
    static _Thread_local int next;
    if (!path || strncmp(path, "/sdcard", 7) || (path[7] && path[7] != '/')) return path;
    char *b = buf[next++ & 3];
    snprintf(b, sizeof buf[0], "%s%s", s_card, path + 7);
    return b;
}

/* A deck doesn't ask what time a file is from: it takes the two numbers the card's folder has for it, the date in front of the time of day
 * (lib/library.c), and only compares them with what it noted before. So the tables made here must have that number, or a deck would take every
 * file for changed and read it again. The card says UTC: make_card.c writes it so. */
int card_stat(const char *path, struct stat *st)
{
    const char *here = card_path(path);
    const int r = (stat)(here, st);                          /* in brackets: the real one, also when card_paths.h is in front */
    if (r || here == path) return r;
    struct tm t;
    const time_t when = st->st_mtime;
    gmtime_r(&when, &t);
    const unsigned date = (unsigned)((t.tm_year - 80) << 9 | (t.tm_mon + 1) << 5 | t.tm_mday), time_of_day = (unsigned)(t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec / 2);
    st->st_mtime = (time_t)((long long)date << 16 | time_of_day);
    return 0;
}
