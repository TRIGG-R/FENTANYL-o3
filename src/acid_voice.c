/* Voix d'acid a filtre selectionnable : voir acid_voice.h. Licence GPL-3.0. */
#include <math.h>
#include <string.h>
#include "acid_voice.h"

#define SR 44100.0f

static float fast_tanh(float x)         /* approximation rationnelle, bornee a +-1 */
{
    float x2;
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

static float polyblep(float t, float dt)
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

void acid_init(acid_t *a, int kind)
{
    int i;
    memset(a, 0, sizeof *a);
    a->kind = kind;
    for (i = 0; i < BASS303_NPARAMS; i++) {
        a->pot[i] = bass303_param(i)->def;
        a->fset[i] = a->sm[i] = (float)a->pot[i];
    }
    a->glide = 0.5f;
    a->cur_c = 1.0f;
    a->idle = 1e9f;
    a->sus = a->sus_set = 0.0f;
    a->att_t = 0.0008f;
    a->rel_t = 0.012f;
    a->freq = a->tgt_freq = 55.0f;
    a->src = SRC_ONE;
    a->sp[0] = a->sp[1] = a->sp[2] = 40;
}

void acid_set(acid_t *a, int i, int v)
{
    const x0x_param_t *p = bass303_param(i);
    a->pot[i] = (uint8_t)(v < 0 ? 0 : v > p->max ? p->max : v);
    a->fset[i] = (float)a->pot[i];
}

void acid_set_amp_env(acid_t *a, int att_pot, int rel_pot)
{
    a->att_t = 0.0008f * powf(375.0f, (float)att_pot / 127.0f);      /* 0,8 ms a 0,3 s */
    a->rel_t = 0.012f * powf(667.0f, (float)rel_pot / 127.0f);       /* 12 ms a 8 s */
}

void acid_set_sustain(acid_t *a, float s) { a->sus_set = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s; }

void acid_set_f(acid_t *a, int i, float v)
{
    const x0x_param_t *p = bass303_param(i);
    a->fset[i] = v < 0.0f ? 0.0f : v > (float)p->max ? (float)p->max : v;
}

int acid_get(const acid_t *a, int i) { return a->pot[i]; }

void acid_note_on(acid_t *a, int note, int accent, int slide)
{
    const int sounding = a->gate || a->idle < 0.35f * SR;                       /* la note precedente vient de finir : on glisse depuis sa hauteur */
    const float slide_t = 0.004f + 0.12f * a->sm[BASS303_SLIDE] / 127.0f;         /* 4 a 124 ms */
    a->tgt_freq = 440.0f * exp2f(((float)note - 69.0f + (a->sm[BASS303_TUNE] - 64.0f) / 64.0f) / 12.0f);
    a->accented = accent;
    if (slide && a->gate) {
        a->cur_c = 1.0f - expf(-1.0f / (slide_t * SR));                              /* slide : glissando de la 303 */
    } else {
        a->env = 1.0f;                                                               /* nouveau declenchement du filtre */
        if (sounding && a->glide > 0.0f) {                                            /* leger glissement entre deux notes */
            const float t = 0.002f + 0.25f * a->glide * a->glide;                  /* 2 ms a 252 ms */
            a->cur_c = 1.0f - expf(-1.0f / (t * SR));
        } else {
            a->freq = a->tgt_freq;
            a->cur_c = 1.0f;
        }
    }
    a->acc_amp = accent ? 1.0f : 0.0f;
    a->gate = 1;
}

void acid_note_off(acid_t *a) { a->gate = 0; }

/* w : 0 = dent de scie, 1 = carre, entre les deux un melange des deux formes d'onde */
static float osc_one(float ph, float dt, float w)
{
    float saw = 0.0f, sq = 0.0f;
    if (w < 0.999f)
        saw = -(2.0f * ph - 1.0f - polyblep(ph, dt)) * 0.9f;               /* dent de scie descendante : meme polarite que le carre (sinon les fondamentales s'annulent a mi-chemin) */
    if (w > 0.001f) {
        float pw = ph < 0.5f ? 1.0f : -1.0f;
        pw += polyblep(ph, dt);
        pw -= polyblep(ph >= 0.5f ? ph - 0.5f : ph + 0.5f, dt);
        sq = pw * 0.56f;                                                     /* niveau proche de la dent de scie apres le filtre */
    }
    return saw + (sq - saw) * w;
}

void acid_render(acid_t *a, float *out, int n, const float *ext)
{
    const float pa = 1.0f - expf(-(float)n / ((0.002f + 0.30f * a->glide * a->glide) * SR));   /* lissage des valeurs, 2 a 300 ms */
    const float tau = 0.12f * powf(12.0f, a->sm[BASS303_DECAY] / 127.0f);     /* 0,12 a 1,4 s */
    const float tau_acc = 0.025f * powf(14.0f, a->sm[BASS303_ACCDEC] / 127.0f);
    const float dec_n = a->sm[BASS303_DECAY] >= 124.0f ? 1.0f : expf(-1.0f / (tau * SR));       /* DECAY au maximum : l'enveloppe ne retombe plus */
    const float dec_a = expf(-1.0f / (tau_acc * SR));
    const float att = 1.0f - expf(-1.0f / (a->att_t * SR)), rel = 1.0f - expf(-1.0f / (a->rel_t * SR));
    const float pc = 1.0f - expf(-1.0f / ((0.006f + 0.30f * a->glide * a->glide) * SR));          /* CUTOFF et RESO : lissage a chaque echantillon (anti-zipper), 6 ms minimum */
    float base, res, k;
    const float envmod = 4.2f * a->sm[BASS303_ENVMOD] / 127.0f;
    const float accent_amt = a->sm[BASS303_ACCENT] / 127.0f;
    const float square = (float)a->pot[BASS303_WAVE] / 127.0f;      /* 0 = dent de scie ... 1 = carre */
    const int dtype = a->pot[BASS303_DRVTYPE];
    const float dg = 1.0f + a->sm[BASS303_DRIVE] / 127.0f * (dtype == 2 ? 14.0f : 9.0f);
    const float vol = a->sm[BASS303_VOLUME] / 127.0f * 1.5f * (a->kind == ACID_MOOG ? 0.23f : a->kind == ACID_SVF ? 0.11f : a->kind == ACID_BAND ? 0.80f : 0.30f);   /* niveau proche de la 303 */
    const float kmax = a->kind == ACID_MOOG ? 3.95f : 11.0f;
    int i, j, p;
    if (a->gate)
        a->idle = 0.0f;
    else if (a->idle < 1e9f)
        a->idle += (float)n;
    for (p = 0; p < BASS303_NPARAMS; p++)
        if (p != BASS303_CUTOFF && p != BASS303_RESO)
            a->sm[p] += (a->fset[p] - a->sm[p]) * pa;
    a->sus += (a->sus_set - a->sus) * pa;
    for (i = 0; i < n; i++) {
        float dt, x, fc, g, e, yo, s;
        a->sm[BASS303_CUTOFF] += (a->fset[BASS303_CUTOFF] - a->sm[BASS303_CUTOFF]) * pc;
        a->sm[BASS303_RESO] += (a->fset[BASS303_RESO] - a->sm[BASS303_RESO]) * pc;
        base = 40.0f * exp2f(a->sm[BASS303_CUTOFF] / 127.0f * 7.0f);
        res = a->sm[BASS303_RESO] / 127.0f;
        k = res * res * 0.4f * kmax + res * 0.6f * kmax;
        a->freq += (a->tgt_freq - a->freq) * a->cur_c;
        dt = a->freq / SR;
        if (ext) {
            x = ext[i] * 1.5f;                                 /* source externe (moteur de Plaits) */
        } else if (a->src == SRC_TWO || a->src == SRC_FIVE) {
            const int no = a->src == SRC_TWO ? 2 : 5;
            static const float OFF2[2] = {-1.0f, 1.0f}, OFF5[5] = {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f};
            const float *off = a->src == SRC_TWO ? OFF2 : OFF5;
            const float cents = (float)a->sp[0] / 127.0f * (a->src == SRC_TWO ? 40.0f : 36.0f);
            float sum = 0.0f;
            int o;
            for (o = 0; o < no; o++) {
                float d2 = dt * exp2f(off[o] * cents / 1200.0f);
                a->ph2[o] += d2;
                if (a->ph2[o] >= 1.0f) a->ph2[o] -= 1.0f;
                sum += osc_one(a->ph2[o], d2, square);
            }
            x = sum * (a->src == SRC_TWO ? 0.62f : 0.38f);
        } else {
            float ph;
            a->phase += dt;
            if (a->phase >= 1.0f) a->phase -= 1.0f;
            ph = a->phase;
            x = osc_one(ph, dt, square);
            if (a->src == SRC_SUB) {                           /* sous-octave carree */
                a->phsub += dt * 0.5f;
                if (a->phsub >= 1.0f) a->phsub -= 1.0f;
                x = x * 0.7f + osc_one(a->phsub, dt * 0.5f, 1.0f) * ((float)a->sp[0] / 127.0f) * 0.9f;
            }
        }
        /* enveloppes */
        a->env *= (a->accented && a->gate) ? dec_a : dec_n;
        a->amp += ((a->gate ? 1.0f : 0.0f) - a->amp) * (a->gate ? att : rel);
        e = a->sus + (1.0f - a->sus) * a->env;                    /* tenue : l'enveloppe ne descend pas sous le niveau de sustain */
        fc = base * exp2f(envmod * e * (1.0f + a->acc_amp * accent_amt * 0.9f) + a->acc_amp * accent_amt * 0.5f * e);
        if (fc > 0.40f * SR) fc = 0.40f * SR;
        a->cut_s += (fc - a->cut_s) * 0.35f;                  /* lissage anti-zipper */
        fc = a->cut_s < 20.0f ? 20.0f : a->cut_s;
        /* filtre, suréchantillonné x2 */
        yo = 0.0f;
        for (j = 0; j < 2; j++) {
            float in = x, u;
            g = 1.0f - expf(-6.2831853f * fc / (2.0f * SR));
            if (a->kind == ACID_MOOG) {
                u = in - k * a->y[3];
                a->y[0] += g * (fast_tanh(u) - a->w[0]);  a->w[0] = fast_tanh(a->y[0]);
                a->y[1] += g * (a->w[0] - a->w[1]);        a->w[1] = fast_tanh(a->y[1]);
                a->y[2] += g * (a->w[1] - a->w[2]);        a->w[2] = fast_tanh(a->y[2]);
                a->y[3] += g * (a->w[2] - a->w[3]);        a->w[3] = fast_tanh(a->y[3]);
                yo += a->y[3];
            } else if (a->kind == ACID_SVF || a->kind == ACID_BAND) {      /* filtre a variables d'etat (TPT), 12 dB */
                const float q = a->kind == ACID_SVF ? 0.6f + res * res * 13.0f + res * 2.0f : 1.2f + res * res * 14.0f + res * 2.5f;
                const float r = 1.0f / (2.0f * q), gs = tanf(3.1415927f * fc / (2.0f * SR));
                const float hp = (fast_tanh(in) - (2.0f * r + gs) * a->y[0] - a->y[1]) / (1.0f + 2.0f * r * gs + gs * gs);
                const float bp = gs * hp + a->y[0], lp = gs * bp + a->y[1];
                a->y[0] = gs * hp + bp;
                a->y[1] = gs * bp + lp;
                if (a->y[0] > 40.0f) a->y[0] = 40.0f; else if (a->y[0] < -40.0f) a->y[0] = -40.0f;     /* securite */
                if (a->y[1] > 40.0f) a->y[1] = 40.0f; else if (a->y[1] < -40.0f) a->y[1] = -40.0f;
                yo += a->kind == ACID_SVF ? lp : bp * 2.0f * r * 1.4f;
            } else {                                                   /* echelle a diodes : etages couples */
                float gg = g > 0.45f ? 0.45f : g;
                u = in - k * a->y[3];
                a->y[0] += gg * (fast_tanh(u) - a->y[0] + 0.5f * (fast_tanh(a->y[1]) - fast_tanh(a->y[0])));
                a->y[1] += gg * (a->y[0] - a->y[1] + 0.5f * (a->y[2] - a->y[1]));
                a->y[2] += gg * (a->y[1] - a->y[2] + 0.5f * (a->y[3] - a->y[2]));
                a->y[3] += gg * (a->y[2] - a->y[3]);
                yo += a->y[3];
            }
        }
        yo *= 0.5f;
        if (a->kind == ACID_DIODE)
            yo *= 1.0f + 1.2f * res;                                   /* compense la perte de niveau de l'echelle a diodes */
        s = yo * (1.0f + a->acc_amp * accent_amt * 0.8f) * a->amp;
        if (dtype == 1) s = fast_tanh(s * dg) / (0.6f + 0.4f * dg * 0.2f);
        else if (dtype == 2) {                                         /* RAT : ecretage dur asymetrique */
            float z = s * dg * 1.6f + 0.05f;
            z = z > 0.7f ? 0.7f : z < -0.6f ? -0.6f : z;
            s = z * 1.1f;
        } else if (!(a->kind == ACID_MOOG)) {
            s = fast_tanh(s * 1.4f) * 0.9f;                            /* limiteur doux */
        }
        a->dc_y = s - a->dc_x + 0.995f * a->dc_y;                      /* retire la composante continue */
        a->dc_x = s;
        out[i] = a->dc_y * vol;
    }
}
