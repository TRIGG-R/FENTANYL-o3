/* Passerelle C vers Plaits et la reverberation de Clouds (Mutable Instruments, MIT). */
#include <string.h>
#include <math.h>
#include "plaits/dsp/voice.h"
#include "clouds/dsp/frame.h"
#include "clouds/dsp/fx/reverb.h"
#include "mi_wrap.h"

namespace {

const int kBlock = plaits::kBlockSize;
const float kSrFix = 1.5083f;     /* Plaits calcule pour 48 kHz, nous jouons a 44,1 kHz : +1,5 demi-ton */

struct V {
    plaits::Voice voice;
    plaits::Patch patch;
    plaits::Modulations mod;
    char ram[65536];
    float note_cur, note_tgt, glide;
    int gate, accent;
    float q[kBlock];
    int qpos;
    float accent_gain;
};

V g_v[MI_VOICES];
clouds::Reverb g_rev;
uint16_t g_rev_buf[32768];

const char *kNames[MI_NENGINES] = {
    "VA VCF", "PHASE", "FM 6OP A", "FM 6OP B", "FM 6OP C", "TERRAIN", "STR MACH", "CHIPTUNE",
    "VA", "WSHAPER", "FM", "GRAIN", "ADDITIVE", "WTABLE", "CHORD", "SPEECH",
    "SWARM", "NOISE", "PARTICLE", "STRING", "MODAL", "KICK", "SNARE", "HIHAT"};

}  // namespace

extern "C" {

const char *mi_engine_name(int e) { return (e >= 0 && e < MI_NENGINES) ? kNames[e] : "?"; }

void mi_init(void)
{
    for (int k = 0; k < MI_VOICES; k++) {
        V &v = g_v[k];
        stmlib::BufferAllocator alloc(v.ram, sizeof v.ram);
        v.voice.Init(&alloc);
        memset(&v.patch, 0, sizeof v.patch);
        memset(&v.mod, 0, sizeof v.mod);
        v.patch.note = 48.0f;
        v.patch.harmonics = 0.5f;
        v.patch.timbre = 0.5f;
        v.patch.morph = 0.5f;
        v.patch.engine = 0;
        v.patch.decay = 0.5f;
        v.patch.lpg_colour = 0.5f;
        v.mod.trigger_patched = false;     /* source brute : la voix filtree par l enveloppe d acid_voice */
        v.mod.level_patched = false;
        v.note_cur = v.note_tgt = 48.0f;
        v.glide = 1.0f;
        v.gate = 0;
        v.qpos = kBlock;
        v.accent_gain = 1.0f;
    }
    g_rev.Init(g_rev_buf);
}

void mi_voice_set(int k, int engine, float h, float t, float m, float d, float lpg)
{
    V &v = g_v[k];
    v.patch.engine = engine < 0 ? 0 : engine >= MI_NENGINES ? MI_NENGINES - 1 : engine;
    v.patch.harmonics = h;
    v.patch.timbre = t;
    v.patch.morph = m;
    v.patch.decay = d;
    v.patch.lpg_colour = lpg;
}

void mi_note_on(int k, float note, int accent, int slide, float glide)
{
    V &v = g_v[k];
    (void)slide;
    v.note_tgt = note;
    v.accent = accent;
    v.accent_gain = accent ? 1.35f : 1.0f;
    if (glide >= 1.0f) {
        v.note_cur = note;                    /* saut de hauteur */
        v.glide = 1.0f;
    } else {
        v.glide = glide;                      /* la hauteur glisse vers la nouvelle note */
    }
    v.gate = 1;
}

void mi_note_off(int k) { g_v[k].gate = 0; }

void mi_render(int k, float *out, int n)
{
    V &v = g_v[k];
    for (int i = 0; i < n; i++) {
        if (v.qpos >= kBlock) {
            plaits::Voice::Frame fr[kBlock];
            v.note_cur += (v.note_tgt - v.note_cur) * v.glide;
            v.patch.note = v.note_cur + kSrFix;
            v.mod.trigger = v.gate ? 1.0f : 0.0f;
            v.voice.Render(v.patch, v.mod, fr, kBlock);
            for (int j = 0; j < kBlock; j++)
                v.q[j] = (float)fr[j].out * (1.0f / 32768.0f) * v.accent_gain;
            v.qpos = 0;
        }
        out[i] = v.q[v.qpos++];
    }
}

void mi_reverb(float *l, float *r, int n, float amount, float time, float diffusion, float lp)
{
    clouds::FloatFrame fr[256];
    if (n > 256) n = 256;
    for (int i = 0; i < n; i++) {
        fr[i].l = l[i];
        fr[i].r = r[i];
    }
    g_rev.set_amount(amount);
    g_rev.set_diffusion(diffusion);
    g_rev.set_time(time);
    g_rev.set_input_gain(0.2f);
    g_rev.set_lp(lp);
    g_rev.Process(fr, n);
    for (int i = 0; i < n; i++) {
        l[i] = fr[i].l;
        r[i] = fr[i].r;
    }
}

}  // extern "C"
