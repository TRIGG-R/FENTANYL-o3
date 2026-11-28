/* Passerelle C vers les moteurs de Mutable Instruments (Plaits, reverberation de Clouds).
 * Code de Mutable Instruments : Copyright Emilie Gillet, licence MIT. */
#ifndef MI_WRAP_H
#define MI_WRAP_H
#ifdef __cplusplus
extern "C" {
#endif
#define MI_VOICES 2
#define MI_NENGINES 24
void mi_init(void);
const char *mi_engine_name(int engine);
/* engine 0..23 ; harmonics, timbre, morph, decay, lpg : 0..1 */
void mi_voice_set(int k, int engine, float harmonics, float timbre, float morph, float decay, float lpg);
/* note MIDI ; accent 0/1 ; slide 1 = glissando depuis la note precedente (sans redeclencher) ; glide = coefficient 0..1 */
void mi_note_on(int k, float note, int accent, int slide, float glide);
void mi_note_off(int k);
void mi_render(int k, float *out, int n);          /* n quelconque, mono */
/* reverberation stereo en place */
void mi_reverb(float *l, float *r, int n, float amount, float time, float diffusion, float lp);
#ifdef __cplusplus
}
#endif
#endif
