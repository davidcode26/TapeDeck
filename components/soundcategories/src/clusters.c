/* Sounds that are alike, sorted together: see soundcategories/clusters.h */
#include "soundcategories/clusters.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define APART  .2f                                           /* clusters less alike than this stay apart */
#define LEAST  .05f                                          /* a cluster with less of it goes to the nearest one */

bool sound_list_add(sound_list_t *l, const uint8_t *rec, int only)
{
    const int k = songparts_record_sounds(rec), parts = songparts_record_parts(rec);
    if (l->n + k > l->cap) {
        sound_t *s = realloc(l->s, (size_t)(l->cap = (l->n + k) * 2) * sizeof *s);
        if (!s) return false;
        l->s = s;
    }
    songparts_part_t p;
    for (int j = 0; j < k; j++) {
        float len = 0;
        for (int i = 0; i < parts; i++) if (songparts_record_part(rec, i, &p) == j && (only < 0 || i == only)) len += p.to - p.from;
        if (len <= 0) continue;
        memcpy(l->s[l->n].v, songparts_record_sound(rec, j), SONGPARTS_SOUND);
        l->s[l->n++].len = len;
    }
    return true;
}
static float length(const float *v) { float s = 0; for (int i = 0; i < SONGPARTS_SOUND; i++) s += v[i] * v[i]; return sqrtf(s); }
static void to_sound(const float *v, int8_t *out)
{
    float most = 1e-9f;
    for (int i = 0; i < SONGPARTS_SOUND; i++) most = fmaxf(most, fabsf(v[i]));
    for (int i = 0; i < SONGPARTS_SOUND; i++) out[i] = (int8_t)lrintf(v[i] / most * 127);
}
static float dot(const float *a, const int8_t *b) { float s = 0; for (int i = 0; i < SONGPARTS_SOUND; i++) s += a[i] * (float)b[i]; return s; }

int sound_clusters(sound_list_t *l, int of[SOUND_SMALL])
{
    const int n = l->n, k = n < SOUND_SMALL ? n : SOUND_SMALL, D = SONGPARTS_SOUND;
    float *c = calloc((size_t)k * (size_t)D, sizeof *c), *sum = calloc((size_t)k * (size_t)D, sizeof *sum), *far = malloc((size_t)n * sizeof *far), *norm = malloc((size_t)n * sizeof *norm);
    float len[SOUND_SMALL] = { 0 };
    int *mine = calloc((size_t)n, sizeof *mine), many = 0;
    if (!c || !sum || !far || !norm || !mine) goto out;
    for (int i = 0; i < n; i++) { float s = 0; for (int d = 0; d < D; d++) s += (float)l->s[i].v[d] * (float)l->s[i].v[d]; norm[i] = 1 / sqrtf(fmaxf(s, 1)); far[i] = 9; }
    /* each begins with the sound that is farthest from those before */
    for (int j = 0, at = 0; j < k; j++) {
        for (int d = 0; d < D; d++) c[j * D + d] = (float)l->s[at].v[d] * norm[at];
        float most = -1;
        for (int i = 0; i < n; i++) {
            far[i] = fminf(far[i], 1 - dot(c + j * D, l->s[i].v) * norm[i]);
            if (far[i] > most) { most = far[i]; at = i; }
        }
    }
    for (int round = 0; round < 6; round++) {
        memset(sum, 0, (size_t)k * (size_t)D * sizeof *sum);
        memset(len, 0, sizeof len);
        for (int i = 0; i < n; i++) {
            float best = -9;
            for (int j = 0; j < k; j++) { const float x = dot(c + j * D, l->s[i].v) * norm[i]; if (x > best) { best = x; mine[i] = j; } }
            for (int d = 0; d < D; d++) sum[mine[i] * D + d] += (float)l->s[i].v[d] * norm[i] * l->s[i].len;
            len[mine[i]] += l->s[i].len;
        }
        for (int j = 0; j < k; j++) {
            const float is = length(sum + j * D);
            if (is > 0) for (int d = 0; d < D; d++) c[j * D + d] = sum[j * D + d] / is;
        }
    }
    int m = 0;
    for (int j = 0; j < k; j++) if (len[j] > 0) {            /* the small ones, kept as sounds */
        memmove(sum + m * D, sum + j * D, (size_t)D * sizeof *sum);
        to_sound(sum + m * D, l->s[m].v);
        l->s[m].len = len[j];
        of[m] = m;
        len[m++] = len[j];
    }
    l->n = m;
    /* then the two that are most alike become one, until all are apart */
    bool gone[SOUND_SMALL] = { 0 };
    float all = 0;
    for (int i = 0; i < m; i++) all += len[i];
    for (many = m; many > 1;) {
        int p = -1, q = -1, small = -1;
        float best = -9;
        for (int i = 0; i < m; i++) {
            if (gone[i]) continue;
            if (small < 0 || len[i] < len[small]) small = i;
            const float li = length(sum + i * D);
            for (int j = 0; j < i; j++) {
                if (gone[j]) continue;
                float x = 0;
                for (int d = 0; d < D; d++) x += sum[i * D + d] * sum[j * D + d];
                x /= fmaxf(li * length(sum + j * D), 1e-9f);
                if (x > best) { best = x; p = j; q = i; }
            }
        }
        if (best < APART) {
            if (len[small] >= LEAST * all) break;
            q = small; p = -1; best = -9;
            for (int j = 0; j < m; j++) {
                if (gone[j] || j == q) continue;
                float x = 0;
                for (int d = 0; d < D; d++) x += sum[q * D + d] * sum[j * D + d];
                x /= fmaxf(length(sum + j * D), 1e-9f);
                if (x > best) { best = x; p = j; }
            }
        }
        if (p < 0) break;                                    /* nothing to compare: a sound of no length at all has no direction */
        for (int d = 0; d < D; d++) sum[p * D + d] += sum[q * D + d];
        len[p] += len[q];
        gone[q] = true;
        many--;
        for (int i = 0; i < m; i++) if (of[i] == q) of[i] = p;
    }
    int no[SOUND_SMALL], next = 0;
    for (int i = 0; i < m; i++) no[i] = gone[i] ? -1 : next++;
    for (int i = 0; i < m; i++) of[i] = no[of[i]];
out:
    free(c); free(sum); free(far); free(norm); free(mine);
    return many;
}
