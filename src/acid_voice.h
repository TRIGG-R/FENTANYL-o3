/* Voix d'acid a filtre passe-bas 24 dB (echelle de Moog, 4 poles) et source sonore au choix : memes reglages que
 * bass303.h. Ecrite pour Fentanyl03 : sources internes (dent de scie / carre, deux ou cinq oscillateurs desaccordes,
 * sous-octave) ou source externe (un moteur de Plaits), enveloppes de filtre et d'amplitude, accent, slide, drive.
 * Licence GPL-3.0. */
#ifndef ACID_VOICE_H
#define ACID_VOICE_H
#include <stdint.h>
#include "bass303.h"                    /* pour BASS303_* (indices des reglages) et x0x_param_t */

enum { ACID_DIODE, ACID_MOOG, ACID_SVF, ACID_BAND };       /* echelle a diodes, echelle de Moog 24 dB, passe-bas 12 dB, passe-bande */
#define ACID_NKINDS 4
enum { SRC_ONE, SRC_TWO, SRC_FIVE, SRC_SUB };

typedef struct {
    int kind;
    int src;
    uint8_t pot[BASS303_NPARAMS];
    uint8_t sp[3];                      /* reglages de la source : desaccord / ecartement / niveau du sous-oscillateur */
    /* voix */
    int gate, accented;
    float phase, ph2[5], phsub, freq, tgt_freq;
    float env, amp, acc_amp;
    /* filtre : 4 etages + etats non lineaires */
    float y[4], w[4];
    float dc_x, dc_y;
    float cut_s;                        /* frequence de coupure lissee */
    float fset[BASS303_NPARAMS];        /* valeurs demandees (flottantes) */
    float sm[BASS303_NPARAMS];          /* valeurs lissees, celles qui servent au son */
    float att_t, rel_t;                 /* attaque et release de l'enveloppe d'amplitude (secondes) */
    float sus_set, sus;                 /* niveau de tenue de l'enveloppe du filtre (0 = retombe, 1 = reste ouvert) */
    float idle;                         /* echantillons ecoules depuis la fin de la derniere note */
    float glide;                        /* 0..1 : glissement doux entre deux notes et entre deux valeurs */
    float cur_c;                        /* coefficient de glissement de hauteur de la note en cours */
} acid_t;

void acid_init(acid_t *a, int kind);
void acid_note_on(acid_t *a, int note, int accent, int slide);
void acid_note_off(acid_t *a);
/* ext : source externe (n echantillons) ou NULL pour l'oscillateur interne */
void acid_render(acid_t *a, float *out, int n, const float *ext);
void acid_set(acid_t *a, int i, int value);
void acid_set_f(acid_t *a, int i, float value);
void acid_set_sustain(acid_t *a, float s);
void acid_set_amp_env(acid_t *a, int att_pot, int rel_pot);   /* 0..127 : attaque 0,8 ms a 0,3 s, release 12 ms a 8 s */              /* 0..1 */        /* cible flottante (le stick) : la valeur glisse vers elle */
int acid_get(const acid_t *a, int i);
#endif
