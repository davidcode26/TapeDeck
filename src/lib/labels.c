#include "lib/labels.h"
#include "app/psram.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static char    s_path[128];
static label_t s_list[2][LABEL_PICKS] IN_PSRAM;
static const char *const KEY[2] = { "name ", "place " };
static const char *const FIRST[2][LABEL_PICKS] = {
    { "Rehearsal", "Interview", "Lecture", "Voice note", "Concert", "Song idea" },
    { "Home", "Work", "Outdoors" },
};

/* to the front (or, while reading, the end); the last one falls off */
static void insert(label_kind_t k, const char *text, bool front)
{
    label_t *l = s_list[k];
    int at = 0;
    while (at < LABEL_PICKS && l[at].text[0] && strcasecmp(l[at].text, text)) at++;
    if (at == LABEL_PICKS) { if (!front) return; at--; }
    else if (!front && l[at].text[0]) return;
    if (front) { memmove(l + 1, l, (size_t)at * sizeof *l); at = 0; }
    snprintf(l[at].text, LABEL_MAX, "%s", text);
}

void labels_init(const char *path)
{
    pthread_mutex_lock(&s_lock);
    memset(s_list, 0, sizeof s_list);
    snprintf(s_path, sizeof s_path, "%s", path);
    char line[160];
    FILE *f = fopen(path, "rb");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n\t")] = 0;
        for (int k = 0; k < 2; k++) {
            const char *v = line + strlen(KEY[k]);
            if (!strncmp(line, KEY[k], strlen(KEY[k])) && *v && strlen(v) < LABEL_MAX) insert((label_kind_t)k, v, false);
        }
    }
    if (f) fclose(f);
    for (int k = 0; k < 2; k++) for (int i = 0; i < LABEL_PICKS && FIRST[k][i]; i++) insert((label_kind_t)k, FIRST[k][i], false);
    pthread_mutex_unlock(&s_lock);
}

void labels_used(label_kind_t kind, const char *text)
{
    if (!text[0] || strlen(text) >= LABEL_MAX) return;
    pthread_mutex_lock(&s_lock);
    if (strcmp(s_list[kind][0].text, text)) {
        insert(kind, text, true);
        FILE *f = s_path[0] ? fopen(s_path, "wb") : NULL;       /* cut off here: the ready-made ones again, no harm */
        for (int k = 0; f && k < 2; k++) for (int i = 0; i < LABEL_PICKS && s_list[k][i].text[0]; i++) fprintf(f, "%s%s\n", KEY[k], s_list[k][i].text);
        if (f) fclose(f);
    }
    pthread_mutex_unlock(&s_lock);
}

uint32_t labels_list(label_kind_t kind, label_t out[LABEL_PICKS])
{
    pthread_mutex_lock(&s_lock);
    memcpy(out, s_list[kind], sizeof s_list[kind]);
    pthread_mutex_unlock(&s_lock);
    uint32_t n = 0;
    while (n < LABEL_PICKS && out[n].text[0]) n++;
    return n;
}
