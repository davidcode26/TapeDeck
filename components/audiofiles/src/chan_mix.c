#include "audiofiles/chan_mix.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define M3DB 0.70710678f
#define TOP  32767.0f

/* ---- which channel is which ---- */
void cm_unplaced(cm_map_t *m, uint8_t n)
{
    if (n > CM_MAX) n = CM_MAX;
    memset(m, 0, sizeof *m);
    m->n = n;
    for (int i = 0; i < n; i++) m->pos[i] = CP_NONE;
    if (n == 1) m->pos[0] = CP_FC;
    if (n == 2) { m->pos[0] = CP_FL; m->pos[1] = CP_FR; }
}

void cm_default(cm_map_t *m, uint8_t n)
{
    static const uint8_t k[9][8] = {
        { 0 }, { CP_FC }, { CP_FL, CP_FR }, { CP_FL, CP_FR, CP_FC }, { CP_FL, CP_FR, CP_BL, CP_BR },
        { CP_FL, CP_FR, CP_FC, CP_BL, CP_BR }, { CP_FL, CP_FR, CP_FC, CP_LFE, CP_BL, CP_BR },
        { CP_FL, CP_FR, CP_FC, CP_LFE, CP_BC, CP_SL, CP_SR }, { CP_FL, CP_FR, CP_FC, CP_LFE, CP_BL, CP_BR, CP_SL, CP_SR } };
    cm_unplaced(m, n);
    if (n <= 8) memcpy(m->pos, k[n], n);
}

void cm_opus(cm_map_t *m, uint8_t n)
{
    static const uint8_t k[9][8] = {
        { 0 }, { CP_FC }, { CP_FL, CP_FR }, { CP_FL, CP_FC, CP_FR }, { CP_FL, CP_FR, CP_BL, CP_BR },
        { CP_FL, CP_FC, CP_FR, CP_BL, CP_BR }, { CP_FL, CP_FC, CP_FR, CP_BL, CP_BR, CP_LFE },
        { CP_FL, CP_FC, CP_FR, CP_SL, CP_SR, CP_BC, CP_LFE }, { CP_FL, CP_FC, CP_FR, CP_SL, CP_SR, CP_BL, CP_BR, CP_LFE } };
    cm_unplaced(m, n);
    if (n <= 8) memcpy(m->pos, k[n], n);
}

void cm_from_mask(cm_map_t *m, uint8_t n, uint32_t mask)
{
    cm_unplaced(m, n);
    if (m->n <= 1) return;                                  /* one channel is mono, wherever it says it belongs */
    int i = 0;
    for (int b = 0; b < CP_COUNT && i < m->n; b++) if (mask >> b & 1) m->pos[i++] = (uint8_t)b;
    if (i) for (; i < m->n; i++) m->pos[i] = CP_NONE;
}

bool cm_same(const cm_map_t *a, const cm_map_t *b) { return a->n == b->n && !memcmp(a->pos, b->pos, a->n); }

static int find(const cm_map_t *m, int pos)
{
    for (int i = 0; i < m->n; i++) if (m->pos[i] == pos) return i;
    return -1;
}

void cm_name(const cm_map_t *m, char *out, size_t cap)
{
    int lfe = find(m, CP_LFE) >= 0;
    if (m->n == 1) snprintf(out, cap, "mono");
    else if (m->n == 2) snprintf(out, cap, "stereo");
    else if (find(m, CP_NONE) >= 0) snprintf(out, cap, "%u ch", m->n);
    else snprintf(out, cap, "%d.%d", m->n - lfe, lfe);
}

/* ---- the matrix ---- */
/* A channel meant for pos, to its speaker or the ones that stand in for it. Every step goes towards the
 * front pair, which cm_setup makes sure is there. */
static void place(cm_t *c, int in, int pos, float g)
{
    int o = find(&c->out, pos);
    bool back = find(&c->out, CP_BL) >= 0 && find(&c->out, CP_BR) >= 0;
    bool side = find(&c->out, CP_SL) >= 0 && find(&c->out, CP_SR) >= 0;
    if (o >= 0) {
        /* back and side both in the file, and speakers for one of them: they share */
        bool share = (pos == CP_BL || pos == CP_BR || pos == CP_SL || pos == CP_SR) && back != side &&
                     find(&c->in, CP_BL) >= 0 && find(&c->in, CP_SL) >= 0;
        c->g[o][in] += share ? g * M3DB : g;
        return;
    }
    switch (pos) {
    case CP_FC:  place(c, in, CP_FL, g * M3DB); place(c, in, CP_FR, g * M3DB); break;
    case CP_BL:  if (side) place(c, in, CP_SL, g); else place(c, in, CP_FL, g * M3DB); break;
    case CP_BR:  if (side) place(c, in, CP_SR, g); else place(c, in, CP_FR, g * M3DB); break;
    case CP_SL:  if (back) place(c, in, CP_BL, g); else place(c, in, CP_FL, g * M3DB); break;
    case CP_SR:  if (back) place(c, in, CP_BR, g); else place(c, in, CP_FR, g * M3DB); break;
    case CP_BC:
        if (back || side) { place(c, in, back ? CP_BL : CP_SL, g * M3DB); place(c, in, back ? CP_BR : CP_SR, g * M3DB); }
        else { place(c, in, CP_FL, g * 0.5f); place(c, in, CP_FR, g * 0.5f); }
        break;
    case CP_FLC: place(c, in, CP_FL, g); break;
    case CP_FRC: place(c, in, CP_FR, g); break;
    case CP_TFL: place(c, in, CP_FL, g * M3DB); break;
    case CP_TFR: place(c, in, CP_FR, g * M3DB); break;
    case CP_TBL: place(c, in, CP_BL, g * M3DB); break;
    case CP_TBR: place(c, in, CP_BR, g * M3DB); break;
    case CP_TFC: case CP_TC: place(c, in, CP_FC, g * M3DB); break;
    case CP_TBC: place(c, in, CP_BC, g * M3DB); break;
    default: break;                                          /* the subwoofer's */
    }
}

/* the output's left and right speakers, front first; for one without places, channels 1-2, 3-4 … */
static int pairs(const cm_map_t *m, uint8_t p[][2])
{
    static const uint8_t k[3][2] = { { CP_FL, CP_FR }, { CP_BL, CP_BR }, { CP_SL, CP_SR } };
    int n = 0;
    if (m->pos[0] == CP_NONE) {
        for (int i = 0; i + 1 < m->n; i += 2, n++) { p[n][0] = (uint8_t)i; p[n][1] = (uint8_t)(i + 1); }
        return n;
    }
    for (int i = 0; i < 3; i++) {
        int l = find(m, k[i][0]), r = find(m, k[i][1]);
        if (l >= 0 && r >= 0) { p[n][0] = (uint8_t)l; p[n][1] = (uint8_t)r; n++; }
    }
    return n;
}

static void place_loose(cm_t *c)
{
    uint8_t p[CM_MAX / 2][2];
    int np = pairs(&c->out, p), loose = 0, k = 0;
    for (int i = 0; i < c->in.n; i++) loose += c->in.pos[i] == CP_NONE;
    bool straight = loose == c->in.n && c->out.pos[0] == CP_NONE && c->in.n <= c->out.n;
    for (int i = 0; i < c->in.n; i++) {
        if (c->in.pos[i] != CP_NONE) continue;
        if (straight) { c->g[i][i] = 1; continue; }
        const uint8_t *to = p[k / 2 % np];
        if (k == loose - 1 && !(k & 1)) c->g[to[0]][i] = c->g[to[1]][i] = M3DB;      /* without a partner: the middle */
        else c->g[to[k & 1]][i] = 1;
        k++;
    }
}

void cm_setup(cm_t *c, const cm_map_t *in, const cm_map_t *out, uint32_t rate)
{
    memset(c, 0, sizeof *c);
    c->in = *in;
    c->out = *out;
    c->gain = 1;
    c->release = 1 - expf(-1.0f / (0.2f * (float)(rate ? rate : 48000)));
    if (!in->n || !out->n) return;

    const bool to_mono = out->n == 1;
    if (to_mono) cm_default(&c->out, 2);
    /* An output that names some speakers but not a front pair can't be right. One that names none gets
     * the usual order for anything that has places. */
    bool loose_in = find(in, CP_NONE) >= 0 && find(in, CP_FL) < 0;
    if (find(&c->out, CP_FL) < 0 || find(&c->out, CP_FR) < 0) {
        if (loose_in) cm_unplaced(&c->out, c->out.n);
        else {
            cm_default(&c->out, c->out.n < 8 ? c->out.n : 8);
            for (int i = 8; i < out->n; i++) c->out.pos[i] = CP_NONE;
            c->out.n = out->n;
        }
    }

    if (in->n == 1) c->g[find(&c->out, CP_FL)][0] = c->g[find(&c->out, CP_FR)][0] = 1;
    else {
        place_loose(c);
        for (int i = 0; i < in->n; i++) if (in->pos[i] != CP_NONE) place(c, i, in->pos[i], 1);
    }

    /* as loud as before for sounds that have nothing to do with each other; the balance stays */
    float most = 1;
    for (int o = 0; o < c->out.n; o++) {
        float p = 0;
        for (int i = 0; i < in->n; i++) p += c->g[o][i] * c->g[o][i];
        if (sqrtf(p) > most) most = sqrtf(p);
    }
    for (int o = 0; o < c->out.n; o++) for (int i = 0; i < in->n; i++) c->g[o][i] /= most;

    if (to_mono) {
        for (int i = 0; i < in->n; i++) { c->g[0][i] = (c->g[0][i] + c->g[1][i]) / 2; c->g[1][i] = 0; }
        c->out = *out;
    }

    c->copy = in->n == out->n;
    for (int o = 0; o < out->n; o++) {
        float sum = 0;
        for (int i = 0; i < in->n; i++) {
            if (c->g[o][i] == 0) continue;
            c->from[o][c->nt[o]++] = (uint8_t)i;
            sum += c->g[o][i];
            if (i != o || c->g[o][i] != 1) c->copy = false;
        }
        if (!c->nt[o]) c->copy = false;
        if (sum > 1.0001f) c->limit = true;
    }
}

static int16_t to16(float v) { return v >= TOP ? 32767 : v <= -32768.0f ? -32768 : (int16_t)lrintf(v); }

void cm_run(cm_t *c, const int16_t *in, size_t frames, int16_t *out)
{
    const int ni = c->in.n, no = c->out.n;
    if (c->copy) { memcpy(out, in, frames * (size_t)ni * sizeof *in); return; }
    for (size_t f = 0; f < frames; f++, in += ni, out += no) {
        float y[CM_MAX], peak = 0;
        for (int o = 0; o < no; o++) {
            const uint8_t *from = c->from[o];
            const float *g = c->g[o];
            float s = 0;
            for (int k = 0; k < c->nt[o]; k++) s += g[from[k]] * in[from[k]];
            y[o] = s;
            if (fabsf(s) > peak) peak = fabsf(s);
        }
        if (c->limit) {
            /* down at once and back up in a fifth of a second, all speakers together */
            c->gain += (1 - c->gain) * c->release;
            if (peak * c->gain > TOP) c->gain = TOP / peak;
            for (int o = 0; o < no; o++) out[o] = to16(y[o] * c->gain);
        } else {
            for (int o = 0; o < no; o++) out[o] = to16(y[o]);
        }
    }
}
