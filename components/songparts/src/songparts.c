/* Taking the sound in, and what to listen to. */
#include "inside.h"
#include "songparts/record.h"

struct songparts {
    tones_t *tones;
    sp_spectrum_t *spec;
    bool     ended;
    uint32_t rate;
    int      ch;
    uint8_t *print;                                          /* a print every 0.12 s, PRINT_STEP bytes each */
    float   *energy;                                         /* of each 0.12 s: the mean square */
    int      values, room, energies, eroom;
    double   sum;
    uint64_t frames, next;                                   /* the frame at which the next 0.12 s begin */
    uint32_t in;                                             /* frames in sum */
    bool     no;                                             /* no memory */

    uint8_t *feats;
    float   *quick;
    int      steps;
    songparts_piece_t  *piece;
    songparts_listen_t *listen;
    int      pieces, listens;
    songparts_part_t   *part;
    int     *of, parts, dim;
    float   *weight;
    const float *vec, *mean;
};

static bool more(void **p, int *room, int need, size_t each)
{
    if (need <= *room) return true;
    const int n = *room + *room / 2 + 512;
    void *q = realloc(*p, (size_t)n * each);
    if (!q) return false;
    *p = q;
    *room = n;
    return true;
}

static void heard(void *arg, uint32_t n, const float v[TONES])
{
    songparts_t *s = arg;
    (void)n;
    if (s->no || !more((void **)&s->print, &s->room, s->values + 1, PRINT_STEP)) { s->no = true; return; }
    print_pack(v, s->print + (size_t)s->values++ * PRINT_STEP);
}

songparts_t *songparts_create(uint32_t rate, int channels)
{
    songparts_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->rate = rate;
    s->ch = channels;
    s->next = (uint64_t)(SP_HOP * (float)rate + 0.5f);
    if (!(s->tones = tones_create(rate, channels, heard, s))) { free(s); return NULL; }
    return s;
}

void songparts_destroy(songparts_t *s)
{
    if (!s) return;
    if (s->tones) tones_destroy(s->tones);
    sp_spectrum_destroy(s->spec);
    free(s->print); free(s->energy); free(s->feats); free(s->quick); free(s->piece); free(s->listen); free(s->part); free(s->of); free(s->weight);
    free(s);
}

bool songparts_spectra(songparts_t *s)
{
    if (s->frames || s->ended) return false;
    return s->spec || (s->spec = sp_spectrum_create(s->rate, s->ch));
}

bool songparts_feed(songparts_t *s, const int16_t *pcm, size_t frames)
{
    if (s->no || !s->tones) return false;
    tones_feed(s->tones, pcm, frames);
    if (s->spec && !sp_spectrum_feed(s->spec, pcm, frames)) s->no = true;
    for (size_t i = 0; i < frames; i++, pcm += s->ch) {
        const float x = (s->ch == 2 ? 0.5f * ((float)pcm[0] + (float)pcm[1]) : (float)pcm[0]) / 32768;
        s->sum += (double)(x * x);
        s->in++;
        if (++s->frames < s->next) continue;
        if (!more((void **)&s->energy, &s->eroom, s->energies + 1, sizeof *s->energy)) { s->no = true; return false; }
        s->energy[s->energies++] = (float)(s->sum / s->in);
        s->sum = 0;
        s->in = 0;
        s->next = ((uint64_t)(s->energies + 1) * s->rate * 3 + 12) / 25;
    }
    return !s->no;
}

/* How loud it is on average, 0 to 1. 0 if four fifths of it are silent: a last bit of sound before a silence is none to listen to */
static float level(const songparts_t *s, float from, float secs)
{
    double sum = 0, all = 0, hush = 0;
    for (int i = (int)(from / SP_HOP); i < s->energies && (float)i * SP_HOP < from + secs; i++) {
        const float a = fmaxf(from, (float)i * SP_HOP), z = fminf(from + secs, (float)(i + 1) * SP_HOP);
        if (z > a) { sum += (double)s->energy[i] * (z - a); all += z - a; if (s->energy[i] < SONGPARTS_HUSH * SONGPARTS_HUSH) hush += z - a; }
    }
    return hush < 0.8 * all ? (float)sqrt(sum / all) : 0;
}

static bool plan(songparts_t *s)
{
    if (s->no) return false;
    if (s->listen) return true;
    tones_destroy(s->tones);                                 /* nothing more can come */
    s->tones = NULL;
    s->ended = true;
    if (s->spec && !sp_spectrum_end(s->spec)) { s->no = true; return false; }
    const float secs = (float)((double)s->frames / s->rate);
    s->steps = (s->values + TONES_STEP - 1) / TONES_STEP;
    if (s->energies < s->values) {                           /* the last bit of sound isn't whole */
        while (more((void **)&s->energy, &s->eroom, s->energies + 1, sizeof *s->energy) && s->energies < s->values) s->energy[s->energies++] = 0;
        if (s->energies < s->values) { s->no = true; return false; }
    }
    const int room = (int)(secs / 2.5f) + 2;
    s->feats = malloc((size_t)s->steps * SP_FEATS + 1);
    s->quick = malloc((size_t)(s->steps + 1) * sizeof *s->quick);
    s->piece = malloc((size_t)room * sizeof *s->piece);
    if (s->feats) sp_feats(s->print, TONES_STEP * PRINT_STEP, s->steps, s->feats);
    if (!s->feats || !s->quick || !s->piece || !sp_quick(s->feats, s->steps, s->quick)
        || (s->pieces = sp_cuts(s->print, s->energy, s->values, s->feats, s->quick, s->steps, secs, s->piece, room)) < 0) { s->no = true; return false; }
    /* side by side, as many as it takes; the last ones overlap a little */
    int n = 0;
    for (int again = 0; again < 2; again++) {
        n = 0;
        for (int p = 0; p < s->pieces; p++) {
            const float a = s->piece[p].from, z = s->piece[p].to, one = fminf(SONGPARTS_LONGEST, z - a);
            const int k = (int)fmaxf(1, ceilf((z - a) / SONGPARTS_LONGEST - 0.15f));
            for (int i = 0; i < k; i++, n++) if (again) {
                const float at = a + (z - a - one) * (k > 1 ? (float)i / (float)(k - 1) : 0.5f);
                s->listen[n] = (songparts_listen_t){ .from = at, .secs = one, .loud = level(s, at, one), .piece = p };
            }
        }
        if (!again && !(s->listen = malloc((size_t)(n + 1) * sizeof *s->listen))) { s->no = true; return false; }
    }
    s->listens = s->frames ? n : 0;
    return true;
}

int songparts_pieces(songparts_t *s, const songparts_piece_t **out)
{
    if (!plan(s)) return -1;
    *out = s->piece;
    return s->frames ? s->pieces : 0;
}

int songparts_listens(songparts_t *s, const songparts_listen_t **out)
{
    if (!plan(s)) return -1;
    *out = s->listen;
    return s->listens;
}

int songparts_letters(songparts_t *s, const float *vectors, int dim, const float *mean, const songparts_part_t **out)
{
    if (!plan(s) || dim < 1 || (s->listens && !vectors)) return -1;
    free(s->part); free(s->of); free(s->weight);
    s->part = NULL;
    s->parts = 0;
    s->of = malloc((size_t)(s->listens + 1) * sizeof *s->of);
    s->weight = malloc((size_t)(s->listens + 1) * sizeof *s->weight);
    if (!s->of || !s->weight) return -1;
    s->vec = vectors;
    s->mean = mean;
    s->dim = dim;
    const sp_song_t song = { .feats = s->feats, .quick = s->quick, .steps = s->steps, .piece = s->piece, .pieces = s->pieces, .listen = s->listen,
                             .listens = s->listens, .vec = vectors, .mean = mean, .dim = dim };
    const int n = s->listens ? sp_letters(&song, &s->part, s->of, s->weight) : 0;
    if (n >= 0) s->parts = n;
    *out = s->part;
    return n;
}

bool songparts_sound(const songparts_t *s, int part, float *out)
{
    if (part < 0 || part >= s->parts) return false;
    const songparts_part_t *p = &s->part[part];
    memset(out, 0, (size_t)s->dim * sizeof *out);
    for (int j = 0; j < s->listens; j++) {
        if (s->of[j] < 0) continue;
        const songparts_part_t *q = &s->part[s->of[j]];
        if (q->song != p->song || q->letter != p->letter || q->form != p->form) continue;
        const float *v = s->vec + (size_t)j * (size_t)s->dim;
        double len = 0;
        for (int i = 0; i < s->dim; i++) { const float x = v[i] - (s->mean ? s->mean[i] : 0); len += (double)x * x; }
        const float w = s->weight[j] / fmaxf((float)sqrt(len), 1e-9f);
        for (int i = 0; i < s->dim; i++) out[i] += (v[i] - (s->mean ? s->mean[i] : 0)) * w;
    }
    double len = 0;
    for (int i = 0; i < s->dim; i++) len += (double)out[i] * out[i];
    for (int i = 0; i < s->dim; i++) out[i] /= fmaxf((float)sqrt(len), 1e-9f);
    return true;
}

bool songparts_spectrum(songparts_t *s, const songparts_listen_t *l, float *out)
{
    if (!s->spec || !plan(s)) return false;
    sp_spectrum_get(s->spec, l->from, l->secs, out);
    return true;
}

uint8_t *songparts_describe(songparts_t *s, const songparts_model_t *m, size_t *size)
{
    const songparts_listen_t *l;
    const songparts_part_t *p;
    const int n = songparts_listens(s, &l), dim = m->dim;
    if (n < 0 || !s->spec || dim < 1) return NULL;
    sp_mem_t mem = { .n = 0 };
    uint8_t *rec = NULL;
    float *spectrum = sp_get(&mem, SONGPARTS_FRAMES * SONGPARTS_BANDS * sizeof(float)), *vec = sp_get(&mem, (size_t)n * (size_t)dim * sizeof(float));
    float *one = sp_get(&mem, (size_t)dim * sizeof(float));
    if (mem.no) goto out;
    for (int i = 0; i < n; i++) {
        if (l[i].loud < SONGPARTS_HUSH) {                    /* nothing to hear, so nothing that is its own */
            for (int d = 0; d < dim; d++) vec[(size_t)i * (size_t)dim + (size_t)d] = m->mean ? m->mean[d] : 0;
            continue;
        }
        sp_spectrum_get(s->spec, l[i].from, l[i].secs, spectrum);
        if (!m->hear(m->arg, spectrum, vec + (size_t)i * (size_t)dim)) goto out;
    }
    const int parts = songparts_letters(s, vec, dim, m->mean, &p);
    int different = 0;
    int *of = sp_get(&mem, (size_t)(parts > 0 ? parts : 0) * sizeof *of);
    float *sounds = sp_get(&mem, (size_t)(parts > 0 ? parts : 0) * SONGPARTS_SOUND * sizeof *sounds);
    if (parts < 0 || mem.no) goto out;
    for (int i = 0; i < parts; i++) {
        int k = 0;
        while (k < i && (p[k].song != p[i].song || p[k].letter != p[i].letter || p[k].form != p[i].form)) k++;
        if (k < i) { of[i] = of[k]; continue; }
        of[i] = different;
        if (!songparts_sound(s, i, one)) goto out;
        float *to = sounds + (size_t)different++ * SONGPARTS_SOUND;
        for (int r = 0; r < SONGPARTS_SOUND; r++) for (int d = 0; d < dim; d++) to[r] += m->base[(size_t)r * (size_t)dim + (size_t)d] * one[d];
    }
    rec = songparts_record_make(m->version, p, of, parts, sounds, different, size);
out:
    /* vec is gone in a moment, and songparts_sound looks at it */
    s->parts = 0;
    sp_drop(&mem);
    return rec;
}

char *songparts_name(const songparts_part_t *p, char to[SONGPARTS_NAME])
{
    int n = 0;
    if (p->letter < 26) to[n++] = (char)('A' + p->letter);
    else {
        char d[8];
        int k = 0;
        for (int x = p->letter + 1; x && k < 6; x /= 10) d[k++] = (char)('0' + x % 10);
        while (k) to[n++] = d[--k];
    }
    if (p->form > 3) {                                       /* A'5 is easier to read than five of them */
        to[n++] = '\'';
        int f = p->form > 999 ? 999 : p->form;
        if (f > 99) to[n++] = (char)('0' + f / 100);
        if (f > 9) to[n++] = (char)('0' + f / 10 % 10);
        to[n++] = (char)('0' + f % 10);
    } else for (int f = 0; f < p->form; f++) to[n++] = '\'';
    to[n] = 0;
    return to;
}
