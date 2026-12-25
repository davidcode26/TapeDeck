#include "soundkit/brook.h"

#define uni() syn_uni(&b->rng)
#define gauss() syn_gauss(&b->rng)
#define lim syn_lim
/* Set against recordings of four real streams, and by ear */
#define MANY 1.2f                        /* how many bubbles, */
#define PUSH 0.0100f                     /* how loud one is, */
#define SHORT 10.f                       /* and how long it lasts, in swings, up to twice that, */
#define SHORTEST 40.f                    /* but no less than half this, ms: many short ones are a patter, dozens a second, that no brook has */
#define TIGHT 0.16f                      /* how long the hollows ring, of that: the longer, the more of a note. Real ones ring very little */
#define HITS 0.2f                        /* how long the water's hit lasts, of that */
#define SLIDE 6.f                        /* octaves a second the pitches slide */
#define FEW 0.25f                        /* how many of the tiny ones there are, */
#define DULL 0.6f                        /* how much softer those are, */
#define WIDE 0.8f                        /* and how much further apart the highest lie: open air */
#define VOICE 2.f                        /* how many bubbles ring on, */
#define LOUD 1.f                         /* how far they stand out, */
#define WANDER 0.12f                     /* how far a place's pitch strays, octaves, */
#define SPREAD 0.08f                     /* and how far one bubble's is from that */
#define REST 0.8f                        /* how much goes on between the splashes, */
#define HIT 0.3f                         /* and how strong those are */
#define WASH 0.187f                      /* the noise behind it all: */
#define BED 0.05f                        /* how much of it there is, always. Hardly any, or it hisses: the bubbles are the water */
#define BODY 2.5f                        /* but more of its lows */

/* power in the bands  <100, 100-300, 300-900, 900-2.5k, 2.5-6.5k, >6.5k Hz */
enum { W_RILL, W_POOL, W_FALL, W_N };
static const float k_db[W_N][SYN_BANDS] = {
    [W_RILL] = { -46, -34, -12,   0,  -5, -13 },          /* thin water over gravel */
    [W_POOL] = { -34, -20,  -2,   0,  -9, -20 },          /* deep between boulders */
    [W_FALL] = { -22, -11,  -2,   0,  -3,  -9 },
};
static float k_pow[W_N][SYN_BANDS];

static const float k_voice[BROOK_PLACES] = { 0.f, 0.32f, -0.08f, 0.95f, 0.06f, 0.75f, 0.f };      /* octaves: most much the same, two higher */

void brook_init(brook_t *b, float rate, uint32_t seed, double t)
{
    static const float d[BROOK_CONTROLS] = { 0.45f, 1.f, 0.4f, 0.4f, 0.f, 0.4f, 0.3f };
    memset(b, 0, sizeof *b);
    b->rate = rate; b->dt = BROOK_BLOCK / rate; b->seed = syn_scatter(seed + 0x6272u); b->t = t;
    b->rng = syn_scatter(seed * 2654435761u + (uint32_t)(t * 16.0) * 0x9e3779b9u + 3u);
    for (int i = 0; i < 8; i++) syn_rnd(&b->rng);
    for (int i = 0; i < W_N; i++) for (int k = 0; k < SYN_BANDS; k++) k_pow[i][k] = powf(10.f, k_db[i][k] * 0.1f);
    syn_bands(rate, true, b->k, b->norm);
    memcpy(b->want, d, sizeof d); memcpy(b->now, d, sizeof d);
    uint32_t q = b->seed;                                        /* the bed stays the same, wherever one winds to */
    for (int i = 0; i <= BROOK_PLACES; i++) {
        brook_place_t *p = &b->p[i];
        const float x = 2.f * ((i * 3) % BROOK_PLACES) / (BROOK_PLACES - 1) - 1.f;           /* neighbours down the bed aren't side by side */
        p->pan = i == BROOK_PLACES ? 0.25f * (2.f * syn_uni(&q) - 1.f) : 0.42f * x + 0.1f * (2.f * syn_uni(&q) - 1.f);
        const float a = (p->pan + 1.f) * 0.7854f;
        p->w.pl = cosf(a); p->w.pr = sinf(a);
        p->w.rng = syn_scatter(syn_rnd(&b->rng) + 0x9e3779b9u * (uint32_t)(i + 1));
        p->hz = exp2f(1.5f * ((i * 5) % BROOK_PLACES + syn_uni(&q)) / BROOK_PLACES - 0.75f);     /* spread, so that no two are alike */
        p->voice = 0.12f * (2.f * syn_uni(&q) - 1.f) + k_voice[i % BROOK_PLACES];
        p->loud = 0.9f * expf(0.75f * syn_gauss(&q));               /* one or two are close by, the others behind them */
        p->fast = 0.7f + 0.8f * syn_uni(&q);
    }
}

void brook_set(brook_t *b, brook_control_t c, float v, bool at_once) { b->want[c] = v; if (at_once) b->now[c] = v; }

/* A bubble is a small hollow that rings, not a note: the water hits it, a burst of noise like a tiny snare, and all one hears of that is what the hollow lets through.
 * As it nears the surface it rings higher: the pitch slides, mostly up */
static void pop(brook_t *b, float hz, float ms, float hit, float amp, float pan)
{
    const float up = SLIDE * expf(0.7f * gauss()), slide = (uni() < 0.15f ? -fminf(0.6f * up, 4.f) : fminf(up, 20.f)) * 0.693f;
    const int wait = (int)(syn_rnd(&b->rng) & (BROOK_BLOCK - 1));
    if (syn_pop(b->h, BROOK_POPS, b->rate, &b->rng, hz, ms * TIGHT, hit, amp, pan, slide, wait)) b->bubbles++; else b->stolen++;
}

/* A ball of air rings at 3.26 m/s through its radius. ring: for how many swings. Most are cut short by the broken water around them */
static void bubble(brook_t *b, const brook_place_t *p, float hz, float amp, float ring)
{
    if (hz < 180.f || hz > 13000.f) return;
    const float ms = lim(1000.f * ring / hz, SHORTEST * (0.5f + uni()), 140.f);
    pop(b, hz, ms, HITS * ms, amp, lim(p->pan + (0.25f + WIDE * lim((hz - 2500.f) * (1.f / 2500.f), 0, 1)) * gauss(), -0.9f, 0.9f));
}

/* One that rings on. It swells in: the same tone the other way round, gone sooner, takes away the start. Struck at once, it is a wet slap */
static void note(brook_t *b, const brook_place_t *p, float hz, float amp, float ring)
{
    const float ms = lim(1000.f * ring / hz, 20.f, 140.f);
    pop(b, hz, ms, HITS * ms, amp, lim(p->pan + 0.08f * gauss(), -0.9f, 0.9f));
}

static void water(brook_t *b)
{
    const float dt = b->dt, *c = b->now;
    for (int i = 0; i < BROOK_CONTROLS; i++) b->now[i] += dt * 0.8f * (b->want[i] - b->now[i]);
    b->t += (double)dt;
    const float swell = 0.6f * syn_at(b->seed ^ 1, b->t / 47.0) + 0.5f * syn_at(b->seed ^ 2, b->t / 17.0);      /* what comes from upstream */
    const float flow = lim(c[BROOK_FLOW] * (1.f + 0.45f * c[BROOK_CHANGES] * swell), 0.01f, 1), base = 1500.f * exp2f(-1.5f * (c[BROOK_DEEP] - 0.4f));
    const float all = WASH * 0.00006f * powf(10.f, 1.7f * (flow - 0.5f));                    /* 20 dB from the least to the most */
    for (int i = 0; i <= BROOK_PLACES; i++) {
        brook_place_t *p = &b->p[i]; const bool fall = i == BROOK_PLACES; const uint32_t s = b->seed + 97u * (uint32_t)(i + 1);
        const double down = b->t - 0.55 * i;                      /* the same water, later */
        /* a surge that comes down the bed, and the place's own slopping to and fro */
        const float surge = 0.55f * syn_at(b->seed ^ 11, down / 2.9) + 0.35f * syn_at(b->seed ^ 12, down / 1.1), slop = 0.8f * syn_at(s, b->t * p->fast / 0.62) + 0.55f * syn_at(s ^ 5, b->t * p->fast / 0.21);
        const float full = (0.22f + 0.5f * c[BROOK_CHANGES]) * (fall ? 0.35f : 1.f) * (surge + slop), more = expf(full);
        const float loud = fall ? 2.6f * c[BROOK_FALL] * c[BROOK_FALL] : p->loud, deep = c[BROOK_DEEP], dense = fall ? 4000.f : 500.f + 2600.f * flow;
        /* water falls over a stone or shuts over a hollow: a splash, which sends a burst of bubbles */
        if (uni() < (fall ? 24.f : 5.f * (0.6f + 0.9f * flow)) * more * dt) {
            p->goal += HIT * expf(0.9f * gauss()) * (fall ? 0.3f : 1.f); p->fall = 1.f / (0.12f * (0.15f + uni() * uni())); p->tilt = 0.5f * gauss();
        }
        p->goal -= p->goal * lim(dt * p->fall, 0, 0.5f); p->hit += lim(dt * 150.f, 0, 1) * (p->goal - p->hit);
        /* only the bubbles come in bursts. The noise behind them stays: if it swells with them, all pitches at once, it pumps */
        const float burst = (fall ? 1.25f : REST * (0.5f + flow)) + p->hit, bed = BED * (0.5f + flow);
        p->w.odds = (uint32_t)(4294967295.f * lim(dense / b->rate, 0, 0.2f));
        const float grain = fall ? 0.15f : lim(0.75f - 0.55f * flow, 0.15f, 0.75f);
        p->w.even = sqrtf(1.f - grain); p->w.grain = sqrtf(grain) * 0.41f / sqrtf(lim(dense / b->rate, 1e-4f, 0.2f));
        for (int k = 0; k < SYN_BANDS; k++) {
            p->own[k] += dt * 40.f * (sqrtf(2.f / (dt * 40.f)) * (2.f * uni() - 1.f) - p->own[k]);
            p->slow[k] += dt * 2.6f * (sqrtf(2.f / (dt * 2.6f)) * 1.7f * (2.f * uni() - 1.f) - p->slow[k]);
            /* fuller water is deeper water: the lows gain more than the highs */
            const float mix = fall ? k_pow[W_FALL][k] : (1.f - deep) * k_pow[W_RILL][k] + (0.35f * flow + deep) * k_pow[W_POOL][k];
            const float e = mix * all * (fall ? loud * burst : (0.3f * loud + 0.7f) * bed * (k < 2 ? BODY : k == 2 ? 0.4f * BODY : 1.f)) * expf((fall ? 1.f : 0.15f) * full * (1.35f - 0.16f * k) + (fall ? p->tilt : 0.f) * (k - 3.f) + 0.8f * p->own[k] + 0.1f * p->slow[k]), to = sqrtf(e) * b->norm[k];
            p->g[k] += (to > p->g[k] ? 0.75f : 0.45f) * (to - p->g[k]);
        }
        if (c[BROOK_BUBBLES] < 0.005f) continue;
        const float centre = fall ? base * 0.8f : base * p->hz, push = PUSH / sqrtf(2.f * MANY) * c[BROOK_BUBBLES] * sqrtf(loud) * (0.7f + 0.5f * flow);
        float n = (fall ? 300.f * c[BROOK_FALL] : 130.f + 260.f * flow) * powf(more, 0.6f) * burst * MANY * dt;
        for (; n > 0 && uni() < n; n -= 1.f) {
            /* the deep ones are soft and much alike: a single loud one is a slap. What leaps out of a splash is the small ones */
            const float hz = centre * 1.3f * expf(1.1f * gauss() - 0.18f * full + 0.4f * p->tilt), big = hz < 600.f ? hz * hz * hz * (1.f / 216e6f) : powf(hz * (1.f / 600.f), 0.2f), up = lim((hz - 700.f) * (1.f / 900.f), 0, 1);
            if (hz > 1500.f && uni() > FEW) continue;             /* the tiny ones: a few are sparkle, many are a patter */
            bubble(b, p, hz, push * big * (0.43f + 0.68f * up) * (hz > 1800.f ? powf(1800.f / hz, DULL) : 1.f) * expf((0.4f + 0.55f * up) * fminf(gauss(), 2.f) - 0.36f * up), SHORT + SHORT * uni());
        }
        if (fall) continue;
        /* The few that ring on are a brook's voice. A hollow in the bed makes the same bubble again and again: so each place keeps to its own pitch, most of them
         * to much the same one, and wanders about it as the water does. Pitches drawn at random are a machine */
        p->by += dt * 1.5f * (sqrtf(2.f / (dt * 1.5f)) * 1.7f * WANDER * (2.f * uni() - 1.f) - p->by);
        const bool again = p->again > 0 && (p->again -= dt) <= 0;               /* and often once more at once, a little off the last */
        if (again || uni() < VOICE * c[BROOK_BUBBLES] * (0.5f + flow) * more * burst * dt) {
            p->was = again ? p->was + 0.07f * gauss() : p->voice + p->by + SPREAD * gauss();
            note(b, p, 660.f * exp2f(-1.2f * (deep - 0.4f) + p->was), LOUD * sqrtf(2.f * MANY) * push * expf(0.5f * gauss()), 30.f + 40.f * uni());
            p->again = uni() < 0.55f ? 0.04f + 0.12f * uni() : 0.f;
        }
        /* a pocket of air is likeliest to be caught as the water rises. It breaks up into a handful of bubbles of all sizes, no two alike: never a row of notes */
        if (!p->left && uni() < 0.4f * c[BROOK_GURGLE] * more * more * dt) {
            p->left = 12 + (int)(40.f * uni() * uni()); p->next = 0; b->gurgles++;
            p->ghz = lim(centre * (0.30f + 0.25f * uni()), 260, 1300); p->gamp = push * (1.3f + 0.9f * uni());
        }
        for (p->next -= dt; p->left && p->next <= 0; p->next += 0.002f + 0.016f * uni() * uni()) {
            bubble(b, p, p->ghz * expf(0.45f * gauss()), p->gamp * expf(0.5f * gauss() - 0.2f), 14.f);
            p->gamp *= 0.985f; p->left--;
        }
    }
}

static void block(brook_t *b, float *restrict l, float *restrict r)
{
    float was[BROOK_PLACES + 1][SYN_BANDS];
    for (int i = 0; i <= BROOK_PLACES; i++) memcpy(was[i], b->p[i].g, sizeof was[i]);
    water(b);
    memset(l, 0, BROOK_BLOCK * sizeof *l); memset(r, 0, BROOK_BLOCK * sizeof *r);
    for (int i = 0; i <= BROOK_PLACES; i++) if (i < BROOK_PLACES || b->now[BROOK_FALL] > 0.003f) syn_wash(&b->p[i].w, b->k, was[i], b->p[i].g, l, r);
    syn_pops(b->h, BROOK_POPS, l, r);
    syn_last(&b->last, b->rate, b->now[BROOK_HIGHS], l, r);
}

void brook_render(brook_t *b, float *l, float *r, int n) { for (; n >= BROOK_BLOCK; n -= BROOK_BLOCK, l += BROOK_BLOCK, r += BROOK_BLOCK) block(b, l, r); }
