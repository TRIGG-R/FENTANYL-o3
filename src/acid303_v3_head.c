/* ACID 303 x2 - deux TB-303 avec generateur de lignes TB-3PO pour consoles portables (SDL2).
 * ED SATURA.
 *
 * Les moteurs sonores (303 et generateur TB-3PO) viennent de X0X pour M-VAVE FM-1
 * (github.com/charlesvestal/fm1-x0x, GPL-3.0-only), eux-memes bases sur Open303 (MIT) et
 * schwung-tb3po (GPL-3.0). Ce programme est donc sous GPL-3.0.
 *
 * Commandes (manette) - communes aux deux modes :
 *   START         lecture / arret          Y  nouvelle ligne aleatoire (303 choisie)
 *   X             mutation (~25 % des pas) L1/R1  choisit la 303 A / B
 *   SELECT        bascule le mode PARAM <-> EDIT
 *   SELECT+START  (maintenir 1,5 s) quitter
 * Mode PARAM : haut/bas choisit un reglage, gauche/droite le change, A coupe la 303,
 *              B nouvelle ligne pour les deux 303.
 * Mode EDIT  : gauche/droite deplace le curseur de pas, haut/bas change la note (L2 + haut/bas :
 *              +/- une octave), A pas vide -> note -> tie, B accent, R2 slide.
 * Clavier (test) : fleches, espace, g, m, 1/2, a, b, Tab (mode), Maj (octave), s (slide), Echap.
 */
#include <SDL.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <dirent.h>
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include "bass303.h"
#include "tb3po.h"
#include "pattern.h"
#include "mi/mi_wrap.h"
#include "acid_voice.h"

#define APP_NAME "FENTANYL-o3"
#define APP_VERSION "1.0.1"
#define SR 44100
#define NV 2
#define W 640
#define H 480

typedef struct {
    bass303_t eng;
    acid_t acid;
    bpart_t part;
    uint32_t rng;
    int sounding, prev_slide, release_at, mute;
    float gl, gr;
    int eng_i;                                  /* indice dans ENGS */
    int mnote;                                  /* derniere note MIDI envoyee, -1 = aucune */
    int sus, gatelen, hold;                     /* tenue du filtre (0..127), duree de la note (0..127), son continu (HOLD) */
    int att, rel;                               /* enveloppe d'amplitude : attaque et release (0..127) */
    int udec, ldec, ogate;                      /* Open303 : decay demande, decay applique, la note est tenue */
    float oenv;                                 /* Open303 : enveloppe d'amplitude externe (attaque / release) */
} voice_t;

static SDL_GameController *pad = NULL;
/* moteurs sonores : la TB-303 de X0X, ou un moteur de Plaits (Mutable Instruments, Emilie Gillet, MIT) */
/* Tous les moteurs "24" passent par le meme filtre passe-bas 24 dB (echelle de Moog) et ses 12 reglages, que le stick
 * pilote. Ils ne different que par leur SOURCE sonore : un ou plusieurs oscillateurs internes, ou un moteur de Plaits
 * (Mutable Instruments) utilise comme oscillateur. Les trois variantes d'Open303 gardent leur propre filtre. */
typedef struct { const char *name; int type; int id; int mi; } eng_t;       /* mi : moteur de Plaits en source, -1 = aucun */
enum { ET_OPEN, ET_ACID };                 /* ET_OPEN : bass303 (Open303) ; ET_ACID : acid_voice, filtre 24 dB */
enum { PR_NONE, PR_DEVILFISH, PR_TD3 };    /* reglages de depart des variantes d'Open303 */
static const eng_t ENGS[] = {
    {"MOOG", ET_ACID, SRC_ONE, -1}, {"MOOG x2", ET_ACID, SRC_TWO, -1}, {"MOOG x5", ET_ACID, SRC_FIVE, -1},
    {"MOOG SUB", ET_ACID, SRC_SUB, -1},
    {"PL VA", ET_ACID, SRC_ONE, 8}, {"PL WTAB", ET_ACID, SRC_ONE, 13}, {"PL FM", ET_ACID, SRC_ONE, 10},
    {"PL STR", ET_ACID, SRC_ONE, 6}, {"PL SWARM", ET_ACID, SRC_ONE, 16}, {"PL CHORD", ET_ACID, SRC_ONE, 14},
    {"PL PHASE", ET_ACID, SRC_ONE, 1}, {"PL ADD", ET_ACID, SRC_ONE, 12}, {"PL GRAIN", ET_ACID, SRC_ONE, 11},
    {"OPEN303", ET_OPEN, PR_NONE, -1}, {"DEVFISH", ET_OPEN, PR_DEVILFISH, -1}, {"TD-3", ET_OPEN, PR_TD3, -1}};
#define NENGS ((int)(sizeof ENGS / sizeof ENGS[0]))
static voice_t V[NV];
static SDL_AudioDeviceID adev;
static int playing = 0, bpm = 128, step_pos = 0, step_len = 0, idx = 0, bar = 0;
/* pages : le sequenceur, puis pour chaque TB une page de synthe (SON) et une page de generateur (GEN) */
enum { PG_SEQ, PG_SOUND, PG_GEN };
static int page = PG_SEQ, menu_open = 0, menu_row = 0;
static int sel_voice = 0, sel_row = 0, cursor[NV] = {0, 0};
static int shift_cnt[NV];                        /* decalage cumule de la sequence de chaque TB (pas) */
/* reglages de l'application (menu L2) */
static int vactrol_amt = 60;                      /* lissage du stick, facon vactrol : 0..100 */
static int glide_amt = 35;                        /* glissement doux entre notes et entre valeurs : 0..100 */
static float cs1[NV], cs2[NV], rs1[NV], rs2[NV];  /* etats du lissage du filtre */
static int cs_init[NV];
static int use_ttf = 1;                           /* police JetBrains Mono (1) ou ancienne police en pixels (0) */
static int clock_src = 0;                        /* 0 = horloge interne, 1 = horloge MIDI externe */
static int click_on = 0;                         /* metronome */
static int midi_mode = 0;                        /* 0 off, 1 entree, 2 sortie, 3 entree + sortie */
static int midi_ch[NV] = {0, 1};                 /* canal MIDI de chaque TB (0..15) */
static float click_env = 0.0f, click_ph = 0.0f, click_f = 1200.0f;
static int clk_acc = 0;
static volatile float master_peak = 0.0f;       /* crete de la sortie (essais : ACID_DEBUG) */
/* horloge externe : la sequence avance d'un pas tous les 6 tops (24 par noire) et ne demarre qu'a MIDI START */
static volatile int ext_pend = 0;                /* pas a jouer (groupes de 6 tops recus) */
static volatile int ext_first = 0, ext_tc = 0, ext_armed = 0;   /* ext_armed : PLAY appuye en attendant, demarre au prochain top (machines qui n'envoient pas START) */             /* premier pas apres START : on le joue sans avancer ; position dans le groupe de 6 */
/* oscilloscope : les derniers echantillons de chaque TB (apres le filtre) */
#define SCOPE_N 4096
static float scope_buf[NV][SCOPE_N];
static volatile int scope_w[NV];
static uint32_t seed_ctr = 0x1234567u;
static char last_input[48] = "";
static Uint32 last_input_t = 0;
static int preview_voice = -1;

/* modulation du filtre au stick (la console n'en a qu'un, a gauche) : il pilote la 303 selectionnee.
 * Haut/bas = CUTOFF, gauche/droite = RESO, autour du reglage de base.
 * Maintenir le clic du stick et le bouger enregistre le mouvement, sans limite de duree (10 minutes au
 * plus) et sans lien avec la ligne de 16 pas : la boucle dure exactement le temps pendant lequel on a
 * maintenu le clic, et tourne ensuite librement (meme a l'arret). Un simple clic, sans bouger, l'efface. */
#define DEAD 18                                 /* zone morte du stick, sur 127 */
#define MOT_HZ 100                              /* echantillons de mouvement par seconde */
#define MOT_MAX (MOT_HZ * 600)
/* stick : garder la position meme quand il revient au centre (ressort) */
/* modes du stick au relachement : HOLD = la position est gardee (le filtre reste la), remplacee au geste suivant, un clic la lache ;
 * SPRING = le stick revient au centre ; SET = la position tenue s'ajoute au reglage lui-meme (cumulatif) */
enum { STK_HOLD, STK_SPRING, STK_SET };
static int stick_mode = STK_HOLD;
static float lat_val[NV][2], lat_hist[NV][8][2];
static int eff_par[NV][2] = {{-1, -1}, {-1, -1}};   /* valeur effective CUTOFF / RESO (reglage + stick), la meme partout : liste, panneau du stick */
static int latched[NV], lat_n[NV], lat_live[NV], rec_guard[NV];   /* rec_guard : ce geste a servi a enregistrer, il ne doit pas etre garde */
static volatile float stkf[2];                  /* idem, en virgule flottante (sans marches), zone morte deja retiree */
static volatile int stk[2];                     /* position du stick, -127..127 (x, y) */
static int8_t mot[NV][MOT_MAX][2];              /* mouvement joue */
static int8_t rec[NV][MOT_MAX][2];              /* mouvement en cours d'enregistrement */
static int mot_len[NV], mot_pos[NV], mot_acc[NV], rec_len[NV];
static volatile int stick_held = 0, stick_moved = 0, rec_voice = -1;
static Uint32 led_flash_until = 0;
static int base_par[NV][2];                     /* reglages de base: CUTOFF, RESO */
static int shown[NV][2], applied[NV][2] = {{-1, -1}, {-1, -1}};
static Uint32 preview_off = 0;


/* ------------------------------------------------------------------ LEDs du stick (ROCKNIX, Anbernic H700)
 * L'anneau de LEDs se pilote par le port serie /dev/ttyS2 (115200 bauds), comme le fait le script
 * analog_sticks_ledcontrol de ROCKNIX : trame = 1, luminosite, 16 x (R,G,B), somme de controle (octet bas). */
#define LED_TOTAL 16                            /* LEDs de la trame (la console n'a qu'un anneau : les 8 premieres) */
#define LED_N 8                                 /* LEDs de l'anneau du stick */
#define LED_OFFSET 0.5f                         /* la LED 0 est a ~22 degres a droite du haut */
#define LED_DIR (-1)                            /* les numeros tournent dans le sens inverse des aiguilles */
static int led_fd = -1;
static uint8_t led_last[2 + LED_TOTAL * 3 + 1];
static Uint32 led_sent = 0;

static void led_open(void)
{
    struct termios t;
    if (system("/usr/bin/analog_sticks_ledcontrol 128 0 0 0 0 0 0 >/dev/null 2>&1")) { /* ignore */ }   /* initialise le controleur des LEDs, comme au demarrage de ROCKNIX */
    int f = open("/sys/class/leds/rgb:kbd_backlight/brightness", O_WRONLY);
    if (f >= 0) {
        if (write(f, "1", 1) < 0) { /* ignore */ }
        close(f);
    }
    led_fd = open("/dev/ttyS2", O_WRONLY | O_NOCTTY);
    if (led_fd < 0)
        return;
    if (tcgetattr(led_fd, &t) == 0) {
        cfmakeraw(&t);
        cfsetospeed(&t, B115200);
        cfsetispeed(&t, B115200);
        tcsetattr(led_fd, TCSANOW, &t);
    }
}

static void led_send(const uint8_t rgb[LED_TOTAL][3], int force)
{
    uint8_t fr[2 + LED_TOTAL * 3 + 1];
    int i, sum = 0;
    Uint32 now = SDL_GetTicks();
    if (led_fd < 0)
        return;
    fr[0] = 1;
    fr[1] = 255;
    for (i = 0; i < LED_TOTAL; i++) {
        fr[2 + 3 * i] = rgb[i][0];
        fr[3 + 3 * i] = rgb[i][1];
        fr[4 + 3 * i] = rgb[i][2];
    }
    for (i = 0; i < 2 + LED_TOTAL * 3; i++)
        sum += fr[i];
    fr[2 + LED_TOTAL * 3] = (uint8_t)(sum & 0xFF);
    if (!force && (!memcmp(fr, led_last, sizeof fr) || now - led_sent < 25))
        return;
    if (write(led_fd, fr, sizeof fr) < 0) { /* ignore */ }
    memcpy(led_last, fr, sizeof fr);
    led_sent = now;
}

/* bleu = modulation (la comete suit la direction du stick, son eclat sa deflexion) ; vert qui clignote
 * vite = enregistrement ; rouge = efface */
static int held_value(int k, int which);
static float beat_age(void);
static Uint32 midi_clk_t, midi_cc_t, midi_note_t;
static int batt_pct = -1, batt_chg = 0;                    /* batterie (lue dans la page) */
/* alerte batterie basse : 0 = pas d'alerte, puis de plus en plus intense de 25 % vers 0 % */
static float batt_level(void)
{
    if (batt_pct < 0 || batt_chg || batt_pct > 25)
        return 0.0f;
    return 0.15f + 0.85f * (float)(25 - batt_pct) / 25.0f;
}
/* impulsion calee sur le temps : 1 au debut du temps, retombe vite */
static float batt_pulse(Uint32 now)
{
    const float beat = 60.0f / (float)bpm;
    const float age = playing ? beat_age() : (float)(now % (Uint32)(beat * 1000.0f)) / 1000.0f;
    return expf(-age / beat * 3.5f);
}
/* passage vert -> rouge a chaque temps (le rouge n'apparait jamais sans passer par le vert) : 0 = vert, 1 = rouge */
static float batt_t(Uint32 now)
{
    const float beat = 60.0f / (float)bpm;
    const float age = playing ? beat_age() : (float)(now % (Uint32)(beat * 1000.0f)) / 1000.0f;
    const float u = (age - 0.02f) / 0.08f;
    return u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
}
static float splash_p = -1.0f;
static float splash_fl;                                    /* eclair de l'intro, repris par les LED (voir draw_splash) */                             /* page d'intro : avancement de la fusion des trois couleurs (< 0 : hors intro) */                      /* derniere reception MIDI : horloge, CC */

static void led_update(Uint32 now)
{
    uint8_t c[LED_TOTAL][3];
    int j, k = sel_voice;
    memset(c, 0, sizeof c);
    if (splash_p >= 0.0f) {                            /* intro : une onde rouge seulement qui tourne autour de l'anneau et s'eteint a la fusion */
        const float amp = 1.0f - splash_p * splash_p;
        for (j = 0; j < LED_N; j++) {
            const float ph = 6.2831853f * ((float)j / (float)LED_N) - (float)now * 0.0045f;
            const float v = 0.5f + 0.5f * sinf(ph);
            c[j][0] = (uint8_t)(150.0f * v * v * amp);
        }
    } else if (now < led_flash_until) {                 /* effacement : un bref vert, puis le rouge */
        const Uint32 age = 450u - (led_flash_until - now);
        for (j = 0; j < LED_TOTAL; j++) {
            if (age < 110u) c[j][1] = 255;
            else c[j][0] = 255;
        }
    } else if (stick_held && ((now / 60) % 2 == 0)) {      /* enregistrement : flash vert rapide */
        for (j = 0; j < LED_TOTAL; j++)
            c[j][1] = 255;
    } else {
        float x = (float)shown[k][0], y = (float)shown[k][1];
        float m = sqrtf(x * x + y * y) / 127.0f, pos = 0.0f;
        int active = stick_held || mot_len[k] > 0 || m > 0.14f;
        int base = stick_held ? 40 : 10;
        if (m > 1.0f) m = 1.0f;
        if (active) {
            if (m > 0.10f) {
                float ang = atan2f(x, -y);               /* 0 = haut, sens horaire */
                pos = ang / 6.2831853f * LED_N * LED_DIR + LED_OFFSET;
            }
            for (j = 0; j < LED_N; j++) {
                float d = fabsf((float)j - pos), w;
                int v;
                d = fmodf(d, (float)LED_N);
                if (d > LED_N / 2.0f) d = LED_N - d;
                w = m > 0.10f ? 1.0f - d / 1.6f : 0.0f;
                if (w < 0) w = 0;
                v = base + (int)((255 - base) * w * (0.30f + 0.70f * m));
                c[j][0] = c[j][1] = c[j][2] = (uint8_t)v;                 /* blanc */
            }
        } else if (playing) {                              /* au repos : l'anneau est une horloge de mesure, tres douce */
            /* une comete rouge tamisee fait un tour d'anneau par mesure ; sa tete donne une etincelle verte puis rouge a chaque temps.
             * Luminosite basse (le maximum reste autour de 30 %), la queue s'eteint en douceur. */
            const float age = beat_age();
            const int len = V[0].part.len > 0 ? V[0].part.len : 16;
            const float ph = ((float)(idx % len) + (step_len > 0 ? (float)step_pos / (float)step_len : 0.0f)) / (float)len;
            float pos = fmodf(ph * (float)LED_N * (float)LED_DIR + LED_OFFSET, (float)LED_N);
            const float tt = age / 0.11f > 1.0f ? 1.0f : age / 0.11f;
            const float bf = age < 0.08f ? 1.0f : expf(-(age - 0.08f) / 0.09f);
            const float down = (idx % len == 0) ? 1.0f : 0.0f;
            if (pos < 0.0f) pos += (float)LED_N;
            for (j = 0; j < LED_N; j++) {
                float delta = (float)j - pos, behind, headw, tailw, lv;
                if (delta > LED_N / 2.0f) delta -= (float)LED_N;
                if (delta < -LED_N / 2.0f) delta += (float)LED_N;
                behind = LED_DIR > 0 ? -delta : delta;                /* distance derriere la tete, dans le sens du mouvement */
                headw = 1.0f - fabsf(delta);
                if (headw < 0.0f) headw = 0.0f;
                tailw = behind > 0.0f ? expf(-behind / 1.7f) : 0.0f;
                lv = tailw * 0.10f;                                    /* queue : rouge tamise */
                c[j][0] = (uint8_t)(255.0f * lv);
                if (headw > 0.0f) {                                    /* tete : etincelle verte puis rouge au temps, douce entre deux */
                    const float amp = headw * (0.10f + (0.20f + 0.08f * down) * bf);
                    const int rr = (int)(255.0f * amp * (0.25f + 0.75f * tt)), gg = (int)(255.0f * amp * (1.0f - 0.8f * tt));
                    if (rr > c[j][0]) c[j][0] = (uint8_t)rr;
                    c[j][1] = (uint8_t)gg;
                }
            }
        }
    }
    if (batt_level() > 0.0f && splash_p < 0.0f && !(now < led_flash_until) && !(stick_held && ((now / 60) % 2 == 0))) {   /* batterie basse : l'anneau pulse en rouge au tempo, de plus en plus fort */
        const float lv = batt_level(), e = batt_pulse(now);
        const int v = (int)(255.0f * (0.10f + 0.90f * lv) * (0.12f + 0.88f * e));
        const float tc = batt_t(now);                                   /* chaque impulsion commence en vert puis passe au rouge */
        for (j = 0; j < LED_N; j++) {
            const int rr = (int)((float)v * tc), gg = (int)((float)v * (1.0f - tc));
            if (rr > c[j][0]) c[j][0] = (uint8_t)rr;
            if (gg > c[j][1]) c[j][1] = (uint8_t)gg;
        }
    }
    if (!(now < led_flash_until) && !(stick_held && ((now / 60) % 2 == 0))) {   /* donnees MIDI recues : bleu = horloge (haut), violet = CC (bas) */
        if (now - midi_clk_t < 140) {
            const int v = 255 - (int)(now - midi_clk_t) * 255 / 140;
            c[0][0] = c[1][0] = 0; c[0][1] = c[1][1] = (uint8_t)(v / 3); c[0][2] = c[1][2] = (uint8_t)v;
        }
        if (now - midi_note_t < 160) {
            const int v = 255 - (int)(now - midi_note_t) * 255 / 160;
            c[2][0] = c[3][0] = c[2][1] = c[3][1] = c[2][2] = c[3][2] = (uint8_t)v;
        }
        if (now - midi_cc_t < 220) {
            const int v = 255 - (int)(now - midi_cc_t) * 255 / 220;
            c[4][0] = c[5][0] = (uint8_t)(v * 3 / 4); c[4][1] = c[5][1] = 0; c[4][2] = c[5][2] = (uint8_t)v;
        }
    }
    led_send(c, 0);
}

static void led_off(void)
{
    uint8_t c[LED_TOTAL][3];
    memset(c, 0, sizeof c);
    led_send(c, 1);
}

/* ------------------------------------------------------------------ sequenceur / audio */

/* sortie audio : 0 = un TB par cote (TB1 a gauche, TB2 a droite), 1 = stereo (les deux TB au centre) */
static int out_mode = 0;

static void set_tempo(int b)
{
    bpm = b < 30 ? 30 : b > 300 ? 300 : b;
    step_len = SR * 60 / bpm / 4;
}

/* ----------------------------------------------------------------- MIDI (ALSA rawmidi : /dev/snd/midiC*D*)
 * Sortie : notes de chaque TB et horloge (24 par noire), envoyees par une file que le fil principal vide.
 * Entree : horloge, demarrage et arret ; avec la source MIDI, le tempo suit l'horloge recue. */
static int midi_fd = -1;
static char midi_name[48] = "NO PORT";
static uint8_t mq[8192];
static volatile unsigned mq_w = 0, mq_r = 0;
static float midi_bpm_in = 0.0f;
static int midi_ticks = 0;
static double midi_beat_t[6];                            /* heures d'arrivee des temps (microsecondes, CLOCK_MONOTONIC) */
static int midi_nbeat = 0;

static void midi_push(const uint8_t *b, int n)          /* appeler avec le verrou audio, ou depuis la callback */
{
    int i;
    if (!(midi_mode & 2) || midi_fd < 0)
        return;
    for (i = 0; i < n; i++)
        mq[(mq_w++) & 8191u] = b[i];
}

typedef struct { char path[40], label[44], key[48]; } mport_t;
static mport_t mports[8];
static int nports = 0, midi_sel = -1;
static char midi_pref[48] = "";                          /* interface choisie (retenue d'un lancement a l'autre) */
static int midi_cc_num = -1, midi_cc_val = 0, midi_note_num = -1;

static void midi_scan(void)
{
    const char *env = getenv("ACID_MIDI_DEV");
    DIR *d;
    struct dirent *e;
    nports = 0;
    if (env) {
        const char *base = strrchr(env, '/');
        snprintf(mports[0].path, sizeof mports[0].path, "%s", env);
        snprintf(mports[0].label, sizeof mports[0].label, "%s", base ? base + 1 : env);
        snprintf(mports[0].key, sizeof mports[0].key, "%s", mports[0].label);
        nports = 1;
        return;
    }
    d = opendir("/dev/snd");
    while (d && (e = readdir(d)) != NULL && nports < 8) {
        int card = -1, dev = 0;
        mport_t *p = &mports[nports];
        char nm[40] = "";
        if (sscanf(e->d_name, "midiC%dD%d", &card, &dev) < 1 || card < 0)
            continue;
        {
            FILE *f = fopen("/proc/asound/cards", "r");
            char ln[160], want[8];
            int found = 0;
            snprintf(want, sizeof want, "%2d [", card);
            while (f && fgets(ln, sizeof ln, f)) {
                if (found) {                                  /* 2e ligne : "nom long at usb-..." */
                    char *q = ln, *at;
                    int i;
                    while (*q == ' ') q++;
                    at = strstr(q, " at ");
                    if (at) *at = 0;
                    q[strcspn(q, "\r\n")] = 0;
                    for (i = 0; q[i]; i++) q[i] = (char)toupper((unsigned char)q[i]);
                    snprintf(nm, sizeof nm, "%.30s", q);
                    break;
                }
                if (!strncmp(ln, want, 4)) found = 1;
            }
            if (f) fclose(f);
        }
        if (!nm[0]) snprintf(nm, sizeof nm, "MIDI");
        snprintf(p->path, sizeof p->path, "/dev/snd/%s", e->d_name);
        snprintf(p->label, sizeof p->label, "%s (%d:%d)", nm, card, dev);
        snprintf(p->key, sizeof p->key, "%s/%d", nm, dev);
        nports++;
    }
    if (d) closedir(d);
}

static pthread_mutex_t midi_mu = PTHREAD_MUTEX_INITIALIZER;   /* protege midi_fd entre le fil MIDI et le fil principal */
static volatile int midi_err = 0;                        /* le fil MIDI a vu l'interface disparaitre */

static void midi_close_nl(void)
{
    if (midi_fd >= 0)
        close(midi_fd);
    midi_fd = -1;
    midi_sel = -1;
    snprintf(midi_name, sizeof midi_name, "NO PORT");
    midi_bpm_in = 0.0f;
}

static void midi_close(void)
{
    pthread_mutex_lock(&midi_mu);
    midi_close_nl();
    pthread_mutex_unlock(&midi_mu);
}

static int midi_busy = 0;                                /* le port existe mais un autre programme le tient ouvert */

static void midi_open_sel(int i)
{
    int fd;
    if (i < 0 || i >= nports)
        return;
    pthread_mutex_lock(&midi_mu);
    midi_close_nl();
    midi_err = 0;
    fd = open(mports[i].path, O_RDWR | O_NONBLOCK | O_NOCTTY);
    if (fd < 0)
        fd = open(mports[i].path, O_RDONLY | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) {
        midi_busy = (errno == EBUSY);                    /* un seul programme peut lire un port MIDI a la fois */
        pthread_mutex_unlock(&midi_mu);
        return;
    }
    midi_busy = 0;
    midi_fd = fd;
    midi_sel = i;
    snprintf(midi_name, sizeof midi_name, "%s", mports[i].label);
    snprintf(midi_pref, sizeof midi_pref, "%s", mports[i].key);
    pthread_mutex_unlock(&midi_mu);
}

static void midi_open(void)                              /* choix automatique : l'interface retenue, sinon la premiere */
{
    int i, pick = 0;
    midi_scan();
    for (i = 0; i < nports; i++)
        if (!strcmp(mports[i].key, midi_pref))
            pick = i;
    midi_open_sel(pick);
}

static void midi_refresh(void)                           /* branchement / debranchement a chaud */
{
    char cur[48];
    int i;
    snprintf(cur, sizeof cur, "%s", midi_sel >= 0 ? mports[midi_sel].key : "");
    midi_scan();
    if (midi_fd >= 0) {
        for (i = 0; i < nports; i++)
            if (!strcmp(mports[i].key, cur)) {
                midi_sel = i;
                return;
            }
        midi_close();                                    /* l'interface a disparu */
    } else if (nports > 0) {
        midi_open();
    }
}

static void do_play(void);
static void flash(const char *a, const char *b);
static void ext_start(int cont);
static void ext_stop(void);
static void ext_start_nf(int cont);
static void ext_stop_nf(void);

/* moniteur MIDI en temps reel (aide au diagnostic) : octets recus, messages decodes, nombre de tops d'horloge */
#define MON_N 4
static int mon_on = 0;
static unsigned long mon_bytes = 0, mon_clk = 0, mon_sense = 0, mon_msgs = 0;
static char mon_log[MON_N][56];
static Uint32 mon_t = 0, mon_last_clk = 0;
static int mon_tick = 0, mon_clk_live = 0;
static unsigned long mon_beat = 0;

static void mon_add(Uint32 now, const char *s)
{
    memmove(mon_log[1], mon_log[0], sizeof mon_log - sizeof mon_log[0]);
    snprintf(mon_log[0], sizeof mon_log[0], "%5.1fS  %s", (double)now / 1000.0, s);
    mon_msgs++;
}

static void mon_byte(uint8_t b, Uint32 now)
{
    static int st = 0, nd = 0, d0 = 0, sx = 0;
    char s[56];
    static const char *const NN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    mon_bytes++;
    mon_t = now;
    if (b != 0xF8 && getenv("ACID_RAW")) fprintf(stderr, "RAW %u: %02X\n", now, b);
    if (b >= 0xF8) {
        if (b == 0xF8) {
            if (!mon_clk_live) {
                snprintf(s, sizeof s, mon_clk == 0 ? "CLOCK DETECTED (24 PPQN)" : "CLOCK BACK");
                mon_add(now, s);
                mon_clk_live = 1;
            }
            mon_clk++;
            mon_last_clk = now;
            if (++mon_tick >= 24) {
                mon_tick = 0;
                mon_beat++;
            }
        } else if (b == 0xFE) mon_sense++;
        else {
            if (b == 0xFA) { mon_tick = 0; mon_beat = 0; }
            mon_add(now, b == 0xFA ? "START" : b == 0xFB ? "CONTINUE" : b == 0xFC ? "STOP" : "SYSTEM RESET");
        }
        return;
    }
    if (b & 0x80) {
        if (st == 0xF0 && b == 0xF7) {
            snprintf(s, sizeof s, "SYSEX  %d BYTES", sx);
            mon_add(now, s);
            st = 0;
            return;
        }
        st = b;
        nd = 0;
        sx = 0;
        return;
    }
    if (st == 0xF0) { sx++; return; }
    if (st == 0xF2) {                                    /* position dans le morceau */
        if (nd == 0) { d0 = b; nd = 1; }
        else {
            nd = 0;
            snprintf(s, sizeof s, "SONG POSITION  %d (BEAT %d)", (b << 7) | d0, ((b << 7) | d0) / 4);
            mon_add(now, s);
        }
        return;
    }
    if (st < 0x80 || st >= 0xF0)
        return;
    if ((st & 0xF0) == 0xC0 || (st & 0xF0) == 0xD0) {
        snprintf(s, sizeof s, "%s CH%d  %d", (st & 0xF0) == 0xC0 ? "PROGRAM" : "PRESSURE", (st & 15) + 1, b);
        mon_add(now, s);
        return;
    }
    if (nd == 0) { d0 = b; nd = 1; return; }
    nd = 0;
    switch (st & 0xF0) {
    case 0x90: if (b > 0) { snprintf(s, sizeof s, "NOTE ON   CH%d  %s%d (%d)  VEL %d", (st & 15) + 1, NN[d0 % 12], d0 / 12 - 1, d0, b); break; }
               /* fallthrough : velocite 0 = note off */
    case 0x80: snprintf(s, sizeof s, "NOTE OFF  CH%d  %s%d (%d)", (st & 15) + 1, NN[d0 % 12], d0 / 12 - 1, d0); break;
    case 0xB0: snprintf(s, sizeof s, "CC  CH%d  %d = %d", (st & 15) + 1, d0, b); break;
    case 0xE0: snprintf(s, sizeof s, "PITCH BEND  CH%d  %d", (st & 15) + 1, ((b << 7) | d0) - 8192); break;
    default: snprintf(s, sizeof s, "AFTERTOUCH  CH%d  %d %d", (st & 15) + 1, d0, b); break;
    }
    mon_add(now, s);
}

/* ---- entree MIDI temps reel : un fil dedie, reveille par poll() des qu'un octet arrive.
 * Les octets temps reel (horloge, START, CONTINUE, STOP) sont traites ici, avec l'heure exacte d'arrivee ;
 * tous les octets sont aussi passes au fil principal (moniteur, voyants, CC, notes) par une file. */
static double now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}

typedef struct { uint8_t b; Uint32 t; } rxb_t;
static rxb_t rxq[4096];
static volatile unsigned rxq_w = 0, rxq_r = 0;
static volatile int midi_run = 1;
static pthread_t midi_th;
static volatile int ev_flash = 0;                        /* 1 START, 2 CONTINUE, 3 STOP : message a afficher par le fil principal */

static void midi_rt_byte(uint8_t b, double t_us)         /* fil MIDI */
{
    if (b == 0xF8) {                                     /* horloge : 24 par noire */
        if (clock_src == 1 && ext_armed && !playing) {   /* arme : le premier top recu lance la sequence */
            ext_armed = 0;
            ext_start_nf(0);
            ev_flash = 1;
        }
        if (clock_src == 1 && playing) {                 /* un pas tous les 6 tops : sans verrou, la callback audio le voit au prochain bloc */
            if (ext_tc == 0 && __atomic_load_n(&ext_pend, __ATOMIC_RELAXED) < 2)
                __atomic_fetch_add(&ext_pend, 1, __ATOMIC_RELEASE);
            ext_tc = (ext_tc + 1) % 6;
        }
        if (midi_ticks == 23)
            midi_clk_t = SDL_GetTicks();                 /* une impulsion par temps */
        if (++midi_ticks >= 24) {
            midi_ticks = 0;
            if (midi_nbeat < 6)
                midi_beat_t[midi_nbeat++] = t_us;
            else {
                memmove(midi_beat_t, midi_beat_t + 1, 5 * sizeof midi_beat_t[0]);
                midi_beat_t[5] = t_us;
            }
            if (midi_nbeat >= 3) {
                const double ms = (midi_beat_t[midi_nbeat - 1] - midi_beat_t[0]) / (double)(midi_nbeat - 1) / 1000.0;
                if (ms > 150.0 && ms < 1100.0) {
                    midi_bpm_in = (float)(60000.0 / ms);
                    if (clock_src == 1) {
                        const int nb = (int)(midi_bpm_in + 0.5f);
                        if (nb != bpm) {
                            SDL_LockAudioDevice(adev);
                            set_tempo(nb);
                            SDL_UnlockAudioDevice(adev);
                        }
                    }
                }
            }
        }
    } else if ((b == 0xFA || b == 0xFB) && clock_src == 1) {      /* demarrage / reprise : le premier top suivant joue le premier pas */
        midi_ticks = 0;
        midi_nbeat = 0;
        ext_start_nf(b == 0xFB);
        ev_flash = b == 0xFB ? 2 : 1;
    } else if (b == 0xFC && clock_src == 1) {                      /* arret */
        ext_stop_nf();
        ev_flash = 3;
    }
}

static void midi_ui_byte(uint8_t b, Uint32 now)          /* fil principal : moniteur, voyants */
{
    static uint8_t status = 0, d0 = 0;
    static int nd = 0;
    mon_byte(b, now);
    if (b < 0xF8) {                                      /* messages de voie : controles (CC) et notes */
        if (b & 0x80) {
            status = b;
            nd = 0;
        } else if (status >= 0x80 && status < 0xF0 && (status & 0xF0) != 0xC0 && (status & 0xF0) != 0xD0) {
            if (nd == 0) {
                d0 = b;
                nd = 1;
            } else {
                nd = 0;
                if ((status & 0xF0) == 0xB0) {
                    midi_cc_num = d0;
                    midi_cc_val = b;
                    midi_cc_t = now;
                } else if ((status & 0xF0) == 0x90 && b > 0) {
                    midi_note_num = d0;
                    midi_note_t = now;
                }
            }
        }
    }
}

static void *midi_thread(void *arg)
{
    struct sched_param sp;
    uint8_t buf[256], ob[128];
    (void)arg;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 40;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0 && getenv("ACID_DEBUG"))
        fprintf(stderr, "midi thread : temps reel refuse (%d)\n", errno);
    while (midi_run) {
        struct pollfd pf;
        int r;
        pthread_mutex_lock(&midi_mu);
        if (midi_fd < 0) {
            pthread_mutex_unlock(&midi_mu);
            usleep(5000);
            continue;
        }
        while (mq_r != mq_w) {                           /* sortie : ecrite sans attendre la prochaine image */
            int cnt = 0;
            __sync_synchronize();
            while (mq_r != mq_w && cnt < 128)
                ob[cnt++] = mq[(mq_r++) & 8191u];
            if (write(midi_fd, ob, (size_t)cnt) < 0 && errno != EAGAIN)
                break;
        }
        pf.fd = midi_fd;
        pf.events = POLLIN;
        pf.revents = 0;
        r = poll(&pf, 1, 1);                             /* 1 ms au plus : reveil immediat a l'arrivee d'un octet */
        if (r > 0 && (pf.revents & POLLIN)) {
            ssize_t n = read(midi_fd, buf, sizeof buf);
            const double t = now_us();
            const Uint32 tm = SDL_GetTicks();
            if (n > 0) {
                ssize_t i;
                for (i = 0; i < n; i++) {
                    midi_rt_byte(buf[i], t);
                    if (rxq_w - rxq_r < 4096u) {
                        rxq[rxq_w & 4095u].b = buf[i];
                        rxq[rxq_w & 4095u].t = tm;
                        __sync_synchronize();
                        rxq_w++;
                    }
                }
            } else if (n < 0 && errno != EAGAIN && errno != EINTR) {
                midi_err = 1;
            }
        } else if (r > 0 && (pf.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            midi_err = 1;
        }
        pthread_mutex_unlock(&midi_mu);
        if (midi_err)
            usleep(5000);
    }
    return NULL;
}

static void midi_thread_start(void)
{
    if (pthread_create(&midi_th, NULL, midi_thread, NULL) != 0)
        fprintf(stderr, "midi thread : echec\n");
}

static void midi_pump(Uint32 now)
{
    static Uint32 last_scan = 0;
    if (mon_clk_live && now - mon_last_clk > 1000) {     /* plus d'horloge depuis 1 s */
        mon_clk_live = 0;
        mon_add(now, "CLOCK LOST");
    }
    if (ev_flash) {
        const int e = ev_flash;
        ev_flash = 0;
        if (e == 3) flash("MIDI STOP", "WAITING FOR START");
        else flash(e == 2 ? "MIDI CONTINUE" : "MIDI START", "FOLLOWING CLOCK");
    }
    if (midi_err) {                                      /* interface debranchee */
        midi_close();
        midi_err = 0;
    }
    while (rxq_r != rxq_w) {                             /* octets recus par le fil MIDI */
        const rxb_t *e = &rxq[rxq_r & 4095u];
        midi_ui_byte(e->b, e->t);
        __sync_synchronize();
        rxq_r++;
    }
    if (getenv("ACID_DEBUG")) {
        static Uint32 dbg = 0;
        if (now - dbg > 500) { dbg = now; fprintf(stderr, "t=%u playing=%d idx=%d bpm=%d pend=%d src=%d ticks=%lu shown=%d,%d latched=%d motlen=%d base=%d,%d eff=%d,%d held=%d,%d peak=%.3f\n", now, playing, idx, bpm, ext_pend, clock_src, mon_clk, shown[0][0], shown[0][1], latched[0], mot_len[0], base_par[0][0], base_par[0][1], eff_par[0][0], eff_par[0][1], held_value(0, 0), held_value(0, 1), (double)master_peak); }
    }
    if (now - last_scan > 2000) {                        /* on regarde toutes les 2 s si une interface est branchee ou retiree */
        last_scan = now;
        midi_refresh();
    }
}

static int is_ext(const voice_t *v) { return ENGS[v->eng_i].mi >= 0; }       /* source = moteur de Plaits */
static int is_acid(const voice_t *v) { return ENGS[v->eng_i].type == ET_ACID; }

/* reglages communs aux moteurs de 303 : Open303 (bass303) est la reference, la voix acid_voice est tenue a jour */
static int eget(int k, int row)
{
    if (row == BASS303_CUTOFF)                           /* reglage de base (celui de la liste), pas la valeur modulee par le stick */
        return base_par[k][0];
    if (row == BASS303_RESO)
        return base_par[k][1];
    if (row == BASS303_DECAY && V[k].udec >= 0)
        return V[k].udec;
    return bass303_get(&V[k].eng, row);
}
static void eset(int k, int row, int v)
{
    if (row == BASS303_DECAY) {
        V[k].udec = v;
        V[k].ldec = -1;                                  /* apply_mod applique le decay avec la tenue */
    }
    bass303_set(&V[k].eng, row, v);
    acid_set(&V[k].acid, row, v);
}

static void voice_on(voice_t *v, int note, int accent, int slide)
{
    int k = (int)(v - V);
    if ((midi_mode & 2) && midi_fd >= 0) {
        uint8_t on[3] = {(uint8_t)(0x90 | midi_ch[k]), (uint8_t)note, (uint8_t)(accent ? 120 : 90)}, off[3] = {(uint8_t)(0x80 | midi_ch[k]), 0, 0};
        midi_push(on, 3);
        if (v->mnote >= 0 && v->mnote != note) {
            off[1] = (uint8_t)v->mnote;
            midi_push(off, 3);
        }
        v->mnote = note;
    }
    if (is_acid(v)) {
        if (is_ext(v)) {                                 /* hauteur de la source de Plaits : elle glisse doucement */
            const int legato = v->sounding || v->acid.idle < 0.35f * (float)SR;
            float tau = 0.0f, g = 1.0f;
            if (slide && v->acid.gate)
                tau = 0.004f + 0.12f * v->acid.sm[BASS303_SLIDE] / 127.0f;
            else if (legato && glide_amt > 0)
                tau = 0.002f + 0.25f * ((float)glide_amt / 100.0f) * ((float)glide_amt / 100.0f);
            if (tau > 0.0f)
                g = 1.0f - expf(-(12.0f / 44100.0f) / tau);
            mi_note_on(k, (float)note + (v->acid.sm[BASS303_TUNE] - 64.0f) / 64.0f, accent, slide, g);
        }
        acid_note_on(&v->acid, note, accent, slide);
    } else {
        v->ogate = 1;
        bass303_note_on(&v->eng, note, accent, slide);
    }
}

static void voice_off(voice_t *v)
{
    if ((midi_mode & 2) && midi_fd >= 0 && v->mnote >= 0) {
        uint8_t off[3] = {(uint8_t)(0x80 | midi_ch[(int)(v - V)]), (uint8_t)v->mnote, 0};
        midi_push(off, 3);
        v->mnote = -1;
    }
    if (is_acid(v)) {
        if (is_ext(v))
            mi_note_off((int)(v - V));
        acid_note_off(&v->acid);
    } else {
        v->ogate = 0;                                    /* le release (externe) est plus long que celui d'Open303 */
        if (!v->att && !v->rel)
            bass303_note_off(&v->eng);
    }
}

static void release_voice(voice_t *v)
{
    if (v->sounding) {
        voice_off(v);
        v->sounding = 0;
    }
}

/* duree de la note dans le pas : 10 % a 98 % ; au maximum, la note n'est plus coupee dans le pas */
static int gate_samples(const voice_t *v)
{
    if (v->gatelen >= 126)
        return -1;
    return (int)((float)step_len * (0.10f + 0.88f * (float)v->gatelen / 127.0f));
}

static void fire_step(voice_t *v)
{
    bpart_t *bp = &v->part;
    const bstep_t *st = &bp->step[idx];
    int gate = bstep_gate(st), note, nx, keep;
    int prev_slide = v->prev_slide;
    if (v->mute)
        gate = G_REST;
    v->release_at = -1;
    if (gate == G_REST) {
        if (!v->hold || v->mute)                         /* HOLD : un silence ne coupe pas le son continu */
            release_voice(v);
        v->prev_slide = 0;
        return;
    }
    note = st->note + (int)bp->transpose - 24;
    note = note < 0 ? 0 : note > 127 ? 127 : note;
    if (gate == G_NOTE || !v->sounding) {
        int slide = v->sounding && (prev_slide || v->hold);   /* HOLD : les notes se lient en legato */
        voice_on(v, note, (st->flags & BS_ACCENT) != 0, slide);
        v->sounding = 1;
    }
    nx = (idx + 1) % bp->len;
    keep = v->hold || (st->flags & BS_SLIDE) || bstep_gate(&bp->step[nx]) == G_TIE;
    v->prev_slide = (st->flags & BS_SLIDE) != 0;
    v->release_at = keep ? -1 : gate_samples(v);
}

static void advance_step(void)
{
    int k;
    idx++;
    if (idx >= V[0].part.len) {
        idx = 0;
        bar++;
        for (k = 0; k < NV; k++) {
            tb3po_cfg_t *g = &V[k].part.gen;
            if (g->mutate_bars && (bar % g->mutate_bars) == 0)
                tb3po_mutate(&V[k].part, &V[k].rng);
        }
    }
}

static int clamp127(int v) { return v < 0 ? 0 : v > 127 ? 127 : v; }


static void apply_mod(int k, int nframes)
{
    int ox = stk[0], oy = stk[1], mx = 0, my = 0, cut, res;
    float fx = 0.0f, fy = 0.0f;
    int live = (k == sel_voice) && (stkf[0] * stkf[0] + stkf[1] * stkf[1] > 0.25f);
    voice_t *v = &V[k];
    mot_acc[k] += nframes;
    while (mot_acc[k] >= SR / MOT_HZ) {                  /* un echantillon de mouvement tous les 10 ms */
        mot_acc[k] -= SR / MOT_HZ;
        if (mot_len[k] > 0)
            mot_pos[k] = (mot_pos[k] + 1) % mot_len[k];
        if (rec_voice == k && stick_held && rec_len[k] < MOT_MAX) {
            rec[k][rec_len[k]][0] = (int8_t)ox;          /* enregistre aussi le retour au centre */
            rec[k][rec_len[k]][1] = (int8_t)oy;
            rec_len[k]++;
        }
    }
    if (stick_held && rec_voice == k)
        rec_guard[k] = 1;                                /* geste d'enregistrement : le relachement du clic puis le retour du stick ne gardent rien */
    if (live && !(stick_held && rec_voice == k)) {       /* on garde les dernieres positions (environ 90 ms) : au relachement, le stick repasse par le centre en un instant */
        lat_hist[k][lat_n[k] & 7][0] = stkf[0];
        lat_hist[k][lat_n[k] & 7][1] = stkf[1];
        lat_n[k]++;
    }
    if (live) {
        lat_live[k] = 1;
    } else if (lat_live[k]) {                            /* le stick vient d'etre relache */
        lat_live[k] = 0;
        if (stick_mode != STK_SPRING && !rec_guard[k] && !(stick_held && rec_voice == k) && lat_n[k] > 0) {
            const int first = lat_n[k] > 8 ? lat_n[k] - 8 : 0;      /* la plus ancienne : la position tenue avant le retour */
            if (stick_mode == STK_HOLD) {                           /* HOLD : le filtre reste a cette position (et c'est elle qui est sauvegardee dans les patchs) */
                lat_val[k][0] = lat_hist[k][first & 7][0];
                lat_val[k][1] = lat_hist[k][first & 7][1];
                latched[k] = 1;
            } else {                                                /* SET : la position tenue devient le reglage lui-meme */
                float c = (float)base_par[k][0] + (-lat_hist[k][first & 7][1]) * 115.0f / 127.0f;
                float q = (float)base_par[k][1] + lat_hist[k][first & 7][0] * 115.0f / 127.0f;
                base_par[k][0] = (int)(c < 0.0f ? 0.0f : c > 127.0f ? 127.0f : c + 0.5f);
                base_par[k][1] = (int)(q < 0.0f ? 0.0f : q > 127.0f ? 127.0f : q + 0.5f);
                latched[k] = 0;
            }
        }
        lat_n[k] = 0;
    }
    if (!live && !stick_held)
        rec_guard[k] = 0;                                /* stick au repos et clic relache : le geste suivant est un geste normal */
    if (live) {
        mx = ox;
        my = oy;
        fx = stkf[0];
        fy = stkf[1];
    } else if (latched[k] && stick_mode == STK_HOLD) {   /* position gardee */
        fx = lat_val[k][0];
        fy = lat_val[k][1];
        mx = (int)(fx + (fx < 0.0f ? -0.5f : 0.5f));
        my = (int)(fy + (fy < 0.0f ? -0.5f : 0.5f));
    } else if (mot_len[k] > 0) {
        mx = mot[k][mot_pos[k]][0];
        my = mot[k][mot_pos[k]][1];
        fx = (float)mx;
        fy = (float)my;
    }
    shown[k][0] = mx;
    shown[k][1] = my;
    if (is_ext(v))                                         /* source de Plaits : reglages HARMON / TIMBRE / MORPH */
        mi_voice_set(k, ENGS[v->eng_i].mi, (float)v->acid.sp[0] / 127.0f, (float)v->acid.sp[1] / 127.0f, (float)v->acid.sp[2] / 127.0f, 0.5f, 0.5f);
    {
        /* le filtre ne suit pas le stick d'un coup : lissage "vactrol" (attaque assez vive, relachement plus lent,
         * deux etages pour arrondir le depart) */
        const float dt = (float)nframes / SR, amt = (float)vactrol_amt / 100.0f;
        const float tup = 0.004f + 0.05f * amt, tdn = 0.010f + 0.30f * amt, t2 = 0.5f * tup + 0.001f;
        float ct = (float)base_par[k][0] + (-fy) * 115.0f / 127.0f, rt = (float)base_par[k][1] + fx * 115.0f / 127.0f;
        ct = ct < 0.0f ? 0.0f : ct > 127.0f ? 127.0f : ct;
        rt = rt < 0.0f ? 0.0f : rt > 127.0f ? 127.0f : rt;
        eff_par[k][0] = (int)(ct + 0.5f);
        eff_par[k][1] = (int)(rt + 0.5f);
        if (!cs_init[k]) {
            cs1[k] = cs2[k] = ct;
            rs1[k] = rs2[k] = rt;
            cs_init[k] = 1;
        }
        cs1[k] += (ct - cs1[k]) * (1.0f - expf(-dt / (ct > cs1[k] ? tup : tdn)));
        cs2[k] += (cs1[k] - cs2[k]) * (1.0f - expf(-dt / t2));
        rs1[k] += (rt - rs1[k]) * (1.0f - expf(-dt / (rt > rs1[k] ? tup : tdn)));
        rs2[k] += (rs1[k] - rs2[k]) * (1.0f - expf(-dt / t2));
        cut = (int)(cs2[k] + 0.5f);
        res = (int)(rs2[k] + 0.5f);
        if (!is_acid(v)) {                                 /* tenue du filtre d'Open303 : on allonge son decay */
            int eff;
            if (v->udec < 0)
                v->udec = bass303_get(&v->eng, BASS303_DECAY);
            eff = v->udec + (127 - v->udec) * v->sus / 127;
            if (eff != v->ldec) {
                bass303_set(&v->eng, BASS303_DECAY, eff);
                v->ldec = eff;
            }
        }
        v->acid.glide = (float)glide_amt / 100.0f;
        acid_set_sustain(&v->acid, (float)v->sus / 127.0f);
        acid_set_amp_env(&v->acid, v->att, v->rel);
        if (is_acid(v)) {                                  /* filtre 24 dB : valeurs flottantes, sans escalier */
            acid_set_f(&v->acid, BASS303_CUTOFF, cs2[k]);
            acid_set_f(&v->acid, BASS303_RESO, rs2[k]);
            applied[k][0] = cut;
            applied[k][1] = res;
        } else {                                           /* Open303 : valeurs entieres */
            if (cut != applied[k][0]) {
                bass303_set(&v->eng, BASS303_CUTOFF, cut);
                applied[k][0] = cut;
            }
            if (res != applied[k][1]) {
                bass303_set(&v->eng, BASS303_RESO, res);
                applied[k][1] = res;
            }
        }
    }
}

static void audio_cb(void *ud, Uint8 *stream, int len)
{
    float *out = (float *)stream;
    int n = len / (int)(2 * sizeof(float)), k;
    float tmp[BASS303_MAX_BLOCK], ext[BASS303_MAX_BLOCK];
    (void)ud;
    while (n > 0) {
        int chunk = n > BASS303_MAX_BLOCK ? BASS303_MAX_BLOCK : n, i;
        if (playing) {
            int fire = 0;
            if (clock_src == 1) {                                /* horloge externe : un pas par groupe de 6 tops */
                if (__atomic_load_n(&ext_pend, __ATOMIC_ACQUIRE) > 0) {
                    __atomic_fetch_sub(&ext_pend, 1, __ATOMIC_RELAXED);
                    if (ext_first) ext_first = 0;
                    else advance_step();
                    step_pos = 0;
                    fire = 1;
                }
            } else if (step_pos == 0) {
                fire = 1;
            }
            if (fire) {
                for (k = 0; k < NV; k++)
                    fire_step(&V[k]);
                if (click_on && idx % 4 == 0) {                     /* metronome : plus aigu sur le premier temps */
                    click_env = 1.0f;
                    click_f = idx == 0 ? 1800.0f : 1200.0f;
                    click_ph = 0.0f;
                }
            }
            if (clock_src != 1 && chunk > step_len - step_pos)
                chunk = step_len - step_pos;
            for (k = 0; k < NV; k++)
                if (V[k].release_at > step_pos && chunk > V[k].release_at - step_pos)
                    chunk = V[k].release_at - step_pos;
        }
        for (k = 0; k < NV; k++)
            apply_mod(k, chunk);
        for (i = 0; i < chunk; i++) {
            out[2 * i] = 0.0f;
            out[2 * i + 1] = 0.0f;
        }
        for (k = 0; k < NV; k++) {
            float g = 1.0f;
            if (is_acid(&V[k])) {
                if (is_ext(&V[k])) {
                    mi_render(k, ext, chunk);
                    acid_render(&V[k].acid, tmp, chunk, ext);
                } else {
                    acid_render(&V[k].acid, tmp, chunk, NULL);
                }
            } else {
                bass303_render(&V[k].eng, tmp, chunk);
                if (V[k].att || V[k].rel) {                          /* enveloppe d'amplitude externe : attaque et release */
                    const float at = 1.0f - expf(-1.0f / (0.0008f * powf(375.0f, (float)V[k].att / 127.0f) * SR));
                    const float rl = 1.0f - expf(-1.0f / (0.012f * powf(667.0f, (float)V[k].rel / 127.0f) * SR));
                    for (i = 0; i < chunk; i++) {
                        if (V[k].ogate) V[k].oenv += (1.0f - V[k].oenv) * at;
                        else V[k].oenv -= V[k].oenv * rl;
                        tmp[i] *= V[k].oenv;
                    }
                    if (!V[k].ogate && V[k].oenv < 0.002f) {
                        V[k].oenv = 0.0f;
                        bass303_note_off(&V[k].eng);
                    }
                } else {
                    V[k].oenv = V[k].ogate ? 1.0f : 0.0f;
                    if (!V[k].ogate && V[k].eng.gate)
                        bass303_note_off(&V[k].eng);
                }
            }
            for (i = 0; i < chunk; i++) {
                float x = tmp[i] * g;
                out[2 * i] += x * V[k].gl;
                out[2 * i + 1] += x * V[k].gr;
                scope_buf[k][(unsigned)(scope_w[k] + i) & (SCOPE_N - 1)] = x;
            }
            scope_w[k] = (scope_w[k] + chunk) & (SCOPE_N - 1);
        }
        if (click_env > 0.001f)
            for (i = 0; i < chunk; i++) {
                float c = sinf(click_ph) * click_env * 0.3f;
                click_ph += 6.2831853f * click_f / SR;
                click_env *= 0.9988f;
                out[2 * i] += c;
                out[2 * i + 1] += c;
            }
        if (playing && clock_src != 1 && (midi_mode & 2) && midi_fd >= 0) {            /* horloge MIDI envoyee : 6 par pas (jamais en suivant une horloge externe) */
            const int tl = step_len / 6 > 0 ? step_len / 6 : 1;
            static const uint8_t clk = 0xF8;
            clk_acc += chunk;
            while (clk_acc >= tl) {
                clk_acc -= tl;
                midi_push(&clk, 1);
            }
        }
        for (i = 0; i < 2 * chunk; i++) {
            /* master au maximum : gain 3,0 (+11,5 dB par rapport a avant : les crêtes montaient a peine a 0,25) et limiteur doux, qui ne depasse jamais 1,0 : au-dessus de 0,6 le signal
             * est comprime progressivement au lieu d'ecreter d'un coup */
            float s = out[i] * 3.0f;
            const float a = s < 0.0f ? -s : s;
            if (a > 0.6f) {
                const float c = 0.6f + 0.4f * tanhf((a - 0.6f) / 0.4f);
                s = s < 0.0f ? -c : c;
            }
            out[i] = s;
            if ((s < 0.0f ? -s : s) > master_peak) master_peak = s < 0.0f ? -s : s;
        }
        out += 2 * chunk;
        n -= chunk;
        if (playing) {
            step_pos += chunk;
            for (k = 0; k < NV; k++)
                if (V[k].release_at >= 0 && step_pos == V[k].release_at) {
                    release_voice(&V[k]);
                    V[k].release_at = -1;
                }
            if (clock_src != 1 && step_pos >= step_len) {
                step_pos = 0;
                advance_step();
            }
        }
    }
}

/* ------------------------------------------------------------------ voix / generateur */

static uint32_t next_seed(void)
{
    seed_ctr = seed_ctr * 1664525u + 1013904223u;
    return tb3po_new_seed(seed_ctr ^ (uint32_t)SDL_GetTicks() * 2654435761u);
}

static void regen(int k)
{
    V[k].part.gen.seed = next_seed();
    tb3po_generate(&V[k].part);
    V[k].rng = V[k].part.gen.seed;
    shift_cnt[k] = 0;
}

static void voice_init(int k, uint32_t seed)
{
    voice_t *v = &V[k];
    memset(v, 0, sizeof *v);
    bass303_init(&v->eng);
    acid_init(&v->acid, ACID_MOOG);                         /* filtre 24 dB par defaut */
    v->part.len = 16;
    v->part.rate = RATE_16;
    v->part.dir = DIR_FWD;
    v->part.transpose = 24;
    tb3po_defaults(&v->part.gen, seed);
    v->part.gen.mutate_bars = 0;
    tb3po_generate(&v->part);
    v->rng = v->part.gen.seed;
    v->gl = k == 0 ? 1.0f : 0.0f;                           /* TB A entierement a gauche, TB B entierement a droite */
    v->gr = k == 0 ? 0.0f : 1.0f;
    v->release_at = -1;
    v->mnote = -1;
    v->sus = 0;                                             /* tenue du filtre : retombe comme avant */
    v->gatelen = 65;                                        /* duree de la note : ~55 % du pas */
    v->hold = 0;
    v->udec = -1;
    v->ldec = -1;
    v->ogate = 0;
    v->oenv = 0.0f;
    v->att = 0;                                             /* attaque 0,8 ms */
    v->rel = 0;                                             /* release 12 ms */
    v->eng_i = 0;                                           /* MOOG (filtre 24 dB) par defaut sur les deux voix */
    v->acid.sp[0] = v->acid.sp[1] = v->acid.sp[2] = 64;
    v->acid.src = ENGS[v->eng_i].id;
    base_par[k][0] = bass303_get(&v->eng, BASS303_CUTOFF);
    base_par[k][1] = bass303_get(&v->eng, BASS303_RESO);
    applied[k][0] = applied[k][1] = -1;
    mot_len[k] = 0;
    rec_len[k] = 0;
}

static void apply_out_mode(void)
{
    int k;
    for (k = 0; k < NV; k++) {
        V[k].gl = out_mode ? 0.8f : (k == 0 ? 1.0f : 0.0f);
        V[k].gr = out_mode ? 0.8f : (k == 0 ? 0.0f : 1.0f);
    }
}

/* reglages de l'application (menu L2) : enregistres dans settings.dat */
typedef struct { uint32_t magic; int bpm, click, midi_mode, clock_src, ch0, ch1, vact, glide, ttf, out; char dev[48]; int spring; } settings_t;
#define SETTINGS_OLD (sizeof(uint32_t) + 10 * sizeof(int))

static void settings_save(void)
{
    FILE *f = fopen("settings.dat", "wb");
    settings_t s = {0x33535446u, bpm, click_on, midi_mode, clock_src, midi_ch[0], midi_ch[1], vactrol_amt, glide_amt, use_ttf, out_mode, "", stick_mode};
    snprintf(s.dev, sizeof s.dev, "%s", midi_pref);
    if (!f)
        return;
    fwrite(&s, sizeof s, 1, f);
    fclose(f);
}

static void settings_load(void)
{
    FILE *f = fopen("settings.dat", "rb");
    settings_t s;
    size_t got;
    if (!f)
        return;
    memset(&s, 0, sizeof s);
    got = fread(&s, 1, sizeof s, f);
    if (got >= SETTINGS_OLD && s.magic == 0x33535446u) {
        s.dev[sizeof s.dev - 1] = 0;
        snprintf(midi_pref, sizeof midi_pref, "%s", s.dev);
        set_tempo(s.bpm);
        click_on = s.click != 0;
        midi_mode = s.midi_mode & 3;
        clock_src = s.clock_src != 0;
        midi_ch[0] = s.ch0 & 15;
        midi_ch[1] = s.ch1 & 15;
        vactrol_amt = s.vact < 0 ? 0 : s.vact > 100 ? 100 : s.vact;
        glide_amt = s.glide < 0 ? 0 : s.glide > 100 ? 100 : s.glide;
        use_ttf = s.ttf != 0;
        stick_mode = s.spring >= 0 && s.spring <= 2 ? s.spring : STK_HOLD;
        out_mode = s.out != 0;
    }
    fclose(f);
}

/* ------------------------------------------------------------------ reglages (liste) */

enum { ROW_GEN0 = BASS303_NPARAMS, ROW_DENS = ROW_GEN0, ROW_ACC, ROW_SLIDE, ROW_OCT, ROW_ROOT, ROW_SCALE, ROW_MUT,
       ROW_BPM, ROW_RAND, ROW_ENGINE, ROW_FILTER, ROW_S1, ROW_S2, ROW_S3, ROW_PATCH, ROW_SUSTAIN, ROW_GATE, ROW_HOLD, ROW_SHIFT, ROW_ATTACK, ROW_RELEASE, NROWS };
static const char *const ROOTN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const GEN_NAMES[] = {"DENSITY", "ACCENT%", "SLIDE%", "OCTAVES", "ROOT", "SCALE", "MUTATE", "TEMPO", "RANDOM", "ENGINE", "FILTER", "SOURCE1", "SOURCE2", "SOURCE3", "PATCH", "SUSTAIN", "GATE", "HOLD", "SHIFT", "ATTACK", "RELEASE"};
static int rand_scope = 1;                       /* 0 tout, 1 lignes, 2 sons : par defaut les lignes seulement, sans le son */
static const char *const RAND_NAMES[3] = {"ALL", "LINES", "SOUND"};

static void note_label(char *buf, int n)
{
    snprintf(buf, 8, "%s%d", ROOTN[n % 12], n / 12 - 1);
}

/* annonce de la fonction qui vient d'etre executee : un flash dans le coin en bas a droite (dessine par draw_flash) */
static char flash_a[40], flash_b[48];
static Uint32 flash_t = 0, flash_start = 0;
static void flash(const char *a, const char *b)
{
    Uint32 now = SDL_GetTicks();
    if (strcmp(a, flash_a) != 0 || now - flash_t > 350)
        flash_start = now;                               /* nouveau message : le flash clignote */
    snprintf(flash_a, sizeof flash_a, "%s", a);
    snprintf(flash_b, sizeof flash_b, "%s", b);
    flash_t = now;
}

static void say(const char *fmt, int a)
{
    char buf[40];
    snprintf(buf, sizeof buf, fmt, a);
    flash(buf, "");
}

/* ---------------------------------------------------------------- patchs : 8 par TB, enregistres dans patches.dat
 * Un patch garde tout l'etat d'un TB : moteur, reglages du filtre et de la source, ligne de notes et generateur. */
#define NPATCH 8
typedef struct {
    uint8_t valid, eng_i, fkind, sus, gatelen, hold, att, rel, sp[3], pot[BASS303_NPARAMS];
    bpart_t part;
} patch_t;
static patch_t patches[NV][NPATCH];
static int patch_cur[NV];

static void engine_switch(int k, int dir);
static void hold_set(int k, int on);
static void rotate_pattern(int k, int dir);

static void change_row(int row, int dir, int fast)
{
    int k = sel_voice;
    tb3po_cfg_t *g = &V[k].part.gen;
    int st = fast ? 4 : 1;
    SDL_LockAudioDevice(adev);
    if (0) {
    } else if (row < BASS303_NPARAMS) {
        const x0x_param_t *p = bass303_param(row);
        int isbase = (row == BASS303_CUTOFF || row == BASS303_RESO);
        int v = isbase ? base_par[k][row == BASS303_RESO] : eget(k, row);
        int stp = p->max >= 100 ? (fast ? 8 : 2) : 1;
        v += dir * stp;
        v = v < 0 ? 0 : v > p->max ? p->max : v;
        if (isbase) {
            base_par[k][row == BASS303_RESO] = v;
            applied[k][row == BASS303_RESO] = -1;     /* apply_mod le reapplique, module */
        } else {
            eset(k, row, v);
        }
    } else {
        int regen_needed = 1;
        switch (row) {
        case ROW_DENS: g->density = (uint8_t)SDL_clamp((int)g->density + dir * 5 * st, 0, 100); break;
        case ROW_ACC: g->accent = (uint8_t)SDL_clamp((int)g->accent + dir * 5 * st, 0, 100); break;
        case ROW_SLIDE: g->slide = (uint8_t)SDL_clamp((int)g->slide + dir * 5 * st, 0, 100); break;
        case ROW_OCT: g->oct_range = (uint8_t)SDL_clamp((int)g->oct_range + dir, 1, 3); break;
        case ROW_ROOT: g->root = (uint8_t)((g->root + 12 + dir) % 12); break;
        case ROW_SCALE: g->scale = (uint8_t)((g->scale + TB3PO_NSCALES + dir) % TB3PO_NSCALES); break;
        case ROW_MUT: g->mutate_bars = (uint8_t)SDL_clamp((int)g->mutate_bars + dir, 0, 8); regen_needed = 0; break;
        case ROW_BPM: set_tempo(bpm + dir * (fast ? 5 : 1)); regen_needed = 0; break;
        case ROW_RAND: rand_scope = (rand_scope + 3 + dir) % 3; regen_needed = 0; break;
        case ROW_ENGINE:
            engine_switch(k, dir);
            regen_needed = 0;
            break;
        case ROW_FILTER: {
            static const int ORDER[ACID_NKINDS] = {ACID_MOOG, ACID_DIODE, ACID_SVF, ACID_BAND};
            int oi = 0, n;
            for (n = 0; n < ACID_NKINDS; n++)
                if (ORDER[n] == V[k].acid.kind)
                    oi = n;
            V[k].acid.kind = ORDER[(oi + ACID_NKINDS + dir) % ACID_NKINDS];
            memset(V[k].acid.y, 0, sizeof V[k].acid.y);
            memset(V[k].acid.w, 0, sizeof V[k].acid.w);
            regen_needed = 0;
            break;
        }
        case ROW_SUSTAIN: V[k].sus = SDL_clamp(V[k].sus + dir * (fast ? 8 : 2), 0, 127); regen_needed = 0; break;
        case ROW_GATE: V[k].gatelen = SDL_clamp(V[k].gatelen + dir * (fast ? 8 : 2), 0, 127); regen_needed = 0; break;
        case ROW_HOLD: hold_set(k, !V[k].hold); regen_needed = 0; break;
        case ROW_SHIFT: rotate_pattern(k, dir); regen_needed = 0; break;
        case ROW_ATTACK: V[k].att = SDL_clamp(V[k].att + dir * (fast ? 8 : 2), 0, 127); regen_needed = 0; break;
        case ROW_RELEASE: V[k].rel = SDL_clamp(V[k].rel + dir * (fast ? 8 : 2), 0, 127); regen_needed = 0; break;
        case ROW_PATCH: patch_cur[k] = (patch_cur[k] + NPATCH + dir) % NPATCH; regen_needed = 0; break;
        case ROW_S1: case ROW_S2: case ROW_S3: {
            int si = row - ROW_S1, sv = V[k].acid.sp[si] + dir * (fast ? 8 : 2);
            V[k].acid.sp[si] = (uint8_t)(sv < 0 ? 0 : sv > 127 ? 127 : sv);
            regen_needed = 0;
            break;
        }
        default: regen_needed = 0;
        }
        if (regen_needed) {
            tb3po_generate(&V[k].part);          /* meme graine : la ligne suit les reglages */
            V[k].rng = V[k].part.gen.seed;
        }
    }
    SDL_UnlockAudioDevice(adev);
}

static void ext_start_nf(int cont)                       /* sans message : appelable depuis le fil MIDI */
{
    SDL_LockAudioDevice(adev);
    playing = 1;
    __atomic_store_n(&ext_pend, 0, __ATOMIC_RELAXED);
    ext_tc = 0;
    if (cont) {
        ext_first = 0;                                   /* CONTINUE : on reprend au pas suivant */
    } else {
        idx = 0;
        step_pos = 0;
        bar = 0;
        ext_first = 1;                                   /* START : le premier top joue le pas 1 */
    }
    SDL_UnlockAudioDevice(adev);
}

static void ext_start(int cont)
{
    ext_start_nf(cont);
    flash(cont ? "MIDI CONTINUE" : "MIDI START", "FOLLOWING CLOCK");
}

static void ext_stop_nf(void)
{
    int k;
    ext_armed = 0;
    SDL_LockAudioDevice(adev);
    if (playing) {
        playing = 0;
        for (k = 0; k < NV; k++)
            release_voice(&V[k]);
    }
    __atomic_store_n(&ext_pend, 0, __ATOMIC_RELAXED);
    SDL_UnlockAudioDevice(adev);
}

static void ext_stop(void)
{
    ext_stop_nf();
    flash("MIDI STOP", "WAITING FOR START");
}

static void do_play(void)
{
    if (clock_src == 1 && !playing) {                    /* horloge externe : on ne demarre pas seul ; MIDI START, ou PLAY arme le depart au prochain top */
        ext_armed = !ext_armed;
        if (ext_armed && !mon_clk_live)                  /* aucune horloge ne arrive : on le dit, au lieu de rester muet */
            flash("ARMED - NO CLOCK", "MENU L2 : SOURCE = INTERNAL TO PLAY");
        else
            flash(ext_armed ? "ARMED" : "DISARMED", ext_armed ? "STARTS ON NEXT CLOCK" : "WAITING FOR MIDI START");
        return;
    }
    SDL_LockAudioDevice(adev);
    playing = !playing;
    if (clock_src != 1) {
        uint8_t ss = playing ? 0xFA : 0xFC;
        midi_push(&ss, 1);
        clk_acc = 0;
    }
    if (playing) {
        idx = 0;
        step_pos = 0;
        bar = 0;
    } else {
        int k;
        for (k = 0; k < NV; k++)
            release_voice(&V[k]);
    }
    SDL_UnlockAudioDevice(adev);
    {
        char b[24];
        snprintf(b, sizeof b, "%d BPM", bpm);
        flash(playing ? "PLAY" : "STOP", b);
    }
}

static void do_mute(int k)
{
    SDL_LockAudioDevice(adev);
    V[k].mute = !V[k].mute;
    if (V[k].mute)
        release_voice(&V[k]);
    SDL_UnlockAudioDevice(adev);
    {
        char b[16];
        snprintf(b, sizeof b, "TB%d", k + 1);
        flash(V[k].mute ? "MUTE ON" : "MUTE OFF", b);
    }
}

/* HOLD : son continu a la demande. Gate toujours ouvert, notes liees en legato ; a l'arret du sequenceur, une note tenue
 * est jouee tout de suite (la note sous le curseur) */
static void hold_set(int k, int on)
{
    char b[24];
    SDL_LockAudioDevice(adev);
    V[k].hold = on;
    if (on && !playing) {
        const bpart_t *bp = &V[k].part;
        const bstep_t *st = &bp->step[cursor[k]];
        int n = bstep_gate(st) != G_REST ? st->note : 0, i;
        for (i = 0; i < bp->len && n == 0; i++)
            if (bstep_gate(&bp->step[i]) != G_REST)
                n = bp->step[i].note;
        if (n == 0)
            n = 45;
        n = n + (int)bp->transpose - 24;
        release_voice(&V[k]);
        voice_on(&V[k], n < 0 ? 0 : n > 127 ? 127 : n, 0, 0);
        V[k].sounding = 1;
        V[k].release_at = -1;
    } else if (!on && !playing) {
        release_voice(&V[k]);
    } else if (!on && playing) {
        V[k].release_at = gate_samples(&V[k]);            /* le son redevient une note normale */
    }
    SDL_UnlockAudioDevice(adev);
    snprintf(b, sizeof b, "TB%d", k + 1);
    flash(on ? "HOLD ON" : "HOLD OFF", on ? "CONTINUOUS SOUND" : b);
}

/* ------------------------------------------------------------------ random global */

static int rnd(int lo, int hi)
{
    seed_ctr = seed_ctr * 1664525u + 1013904223u;
    return lo + (int)((seed_ctr >> 8) % (uint32_t)(hi - lo + 1));
}

/* CUTOFF / RESO tels que le stick les tient (reglage + position gardee) : c'est cette valeur que sauvegarde un patch */
static int held_value(int k, int which)
{
    float v = (float)base_par[k][which];
    if (latched[k] && stick_mode == STK_HOLD)
        v += which == 0 ? (-lat_val[k][1]) * 115.0f / 127.0f : lat_val[k][0] * 115.0f / 127.0f;
    return (int)(v < 0.0f ? 0.0f : v > 127.0f ? 127.0f : v + 0.5f);
}

static void set_sound(int k, int row, int v)
{
    if (row == BASS303_CUTOFF) {
        base_par[k][0] = v;
        applied[k][0] = -1;
        latched[k] = 0;
    } else if (row == BASS303_RESO) {
        base_par[k][1] = v;
        applied[k][1] = -1;
        latched[k] = 0;
    } else {
        eset(k, row, v);
    }
}

/* passe au moteur suivant / precedent de la voix k (a appeler avec le verrou audio pris) */
static void engine_switch(int k, int dir)
{
    static const int PRESET[3][BASS303_NPARAMS] = {
        {0},
        /* CUTOFF RESO ENVMOD DECAY ACCENT WAVE TUNE VOLUME DRIVE DRVTYP SLIDE ACCDEC */
        {50, 100, 95, 40, 100, 0, 64, 96, 45, 1, 8, 60},          /* Devilfish : slide court, accents longs, mordant */
        {60, 105, 85, 55, 110, 0, 64, 96, 60, 2, 35, 20}};        /* TD-3 : resonant, brillant, distorsion RAT */
    int pr, r;
    release_voice(&V[k]);
    V[k].eng_i = (V[k].eng_i + NENGS + dir) % NENGS;
    applied[k][0] = applied[k][1] = -1;
    if (ENGS[V[k].eng_i].type == ET_ACID)
        V[k].acid.src = ENGS[V[k].eng_i].id;
    pr = ENGS[V[k].eng_i].type == ET_OPEN ? ENGS[V[k].eng_i].id : PR_NONE;
    if (pr != PR_NONE)
        for (r = 0; r < BASS303_NPARAMS; r++)
            set_sound(k, r, PRESET[pr][r]);
}

static void engine_step(int k, int dir)
{
    SDL_LockAudioDevice(adev);
    engine_switch(k, dir);
    SDL_UnlockAudioDevice(adev);
    snprintf(last_input, sizeof last_input, "303 %c : %s", 'A' + k, ENGS[V[k].eng_i].name);
    last_input_t = SDL_GetTicks();
}

static void patches_write(void)
{
    FILE *f = fopen("patches.dat", "wb");
    uint32_t hdr[3] = {0x33544E46u, 4u, (uint32_t)sizeof(patch_t)};            /* "FNT3", version, taille d'un patch */
    if (!f)
        return;
    fwrite(hdr, sizeof hdr, 1, f);
    fwrite(patches, sizeof patches, 1, f);
    fclose(f);
}

static void patches_read(void)
{
    FILE *f = fopen("patches.dat", "rb");
    uint32_t hdr[3];
    if (!f)
        return;
    if (fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == 0x33544E46u && hdr[1] == 4u && hdr[2] == (uint32_t)sizeof(patch_t))
        if (fread(patches, sizeof patches, 1, f) != 1)
            memset(patches, 0, sizeof patches);
    fclose(f);
}

static void patch_say(const char *what, int k, int n)
{
    char b[32];
    snprintf(b, sizeof b, "TB%d  PATCH %d", k + 1, n + 1);
    flash(!strcmp(what, "SAVED") ? "PATCH SAVED" : !strcmp(what, "LOADED") ? "PATCH LOADED" : "PATCH EMPTY", b);
}

static void patch_save(int k, int n)
{
    patch_t *p = &patches[k][n];
    int r;
    SDL_LockAudioDevice(adev);
    memset(p, 0, sizeof *p);
    p->valid = 1;
    p->eng_i = (uint8_t)V[k].eng_i;
    p->fkind = (uint8_t)V[k].acid.kind;
    p->sus = (uint8_t)V[k].sus;
    p->gatelen = (uint8_t)V[k].gatelen;
    p->hold = (uint8_t)V[k].hold;
    p->att = (uint8_t)V[k].att;
    p->rel = (uint8_t)V[k].rel;
    memcpy(p->sp, V[k].acid.sp, sizeof p->sp);
    for (r = 0; r < BASS303_NPARAMS; r++)
        p->pot[r] = (uint8_t)(r == BASS303_CUTOFF ? held_value(k, 0) : r == BASS303_RESO ? held_value(k, 1) : eget(k, r));
    p->part = V[k].part;
    SDL_UnlockAudioDevice(adev);
    patches_write();
    patch_say("SAVED", k, n);
}

static void patch_load(int k, int n)
{
    const patch_t *p = &patches[k][n];
    int r;
    if (!p->valid || p->eng_i >= NENGS) {
        patch_say("EMPTY", k, n);
        return;
    }
    SDL_LockAudioDevice(adev);
    release_voice(&V[k]);
    V[k].eng_i = p->eng_i;
    if (ENGS[V[k].eng_i].type == ET_ACID)
        V[k].acid.src = ENGS[V[k].eng_i].id;
    memcpy(V[k].acid.sp, p->sp, sizeof p->sp);
    V[k].acid.kind = p->fkind < ACID_NKINDS ? p->fkind : ACID_MOOG;
    V[k].sus = p->sus;
    V[k].gatelen = p->gatelen;
    V[k].hold = p->hold;
    V[k].att = p->att;
    V[k].rel = p->rel;
    for (r = 0; r < BASS303_NPARAMS; r++) {
        if (r == BASS303_CUTOFF) { base_par[k][0] = p->pot[r]; applied[k][0] = -1; }
        else if (r == BASS303_RESO) { base_par[k][1] = p->pot[r]; applied[k][1] = -1; }
        else if (r == BASS303_WAVE) eset(k, r, p->pot[r] == 1 ? 127 : p->pot[r]);      /* anciens patchs : 1 = carre */
        else eset(k, r, p->pot[r]);
    }
    V[k].part = p->part;
    V[k].rng = V[k].part.gen.seed;
    cursor[k] = 0;
    latched[k] = 0;                                      /* le patch porte sa propre valeur */
    SDL_UnlockAudioDevice(adev);
    patch_say("LOADED", k, n);
}

/* son aleatoire d'une voix (verrou audio pris). perturb = 0 : tirage complet ; 1 : petit deplacement autour des
 * reglages actuels (sert a la mutation) */
static int jitter(int cur, int lo, int hi, int perturb)
{
    if (!perturb)
        return rnd(lo, hi);
    cur += rnd(-32, 32);
    return cur < 0 ? 0 : cur > 127 ? 127 : cur;
}

static void sound_random(int k, int perturb)
{
    V[k].gatelen = jitter(V[k].gatelen, 25, 124, perturb);       /* la longueur des notes (GATE) fait partie du random */
    if (is_acid(&V[k]) && (V[k].acid.src != SRC_ONE || is_ext(&V[k]))) {            /* reglages de la source */
        int si, ns = is_ext(&V[k]) ? 3 : 1;
        for (si = 0; si < ns; si++)
            V[k].acid.sp[si] = (uint8_t)jitter(V[k].acid.sp[si], 15, 112, perturb);
    }
    set_sound(k, BASS303_CUTOFF, jitter(base_par[k][0], 25, 105, perturb));
    set_sound(k, BASS303_RESO, jitter(base_par[k][1], 35, 120, perturb));
    set_sound(k, BASS303_ENVMOD, jitter(eget(k, BASS303_ENVMOD), 30, 120, perturb));
    set_sound(k, BASS303_DECAY, jitter(eget(k, BASS303_DECAY), 15, 110, perturb));
    set_sound(k, BASS303_ACCENT, jitter(eget(k, BASS303_ACCENT), 50, 127, perturb));
    set_sound(k, BASS303_DRIVE, perturb ? jitter(eget(k, BASS303_DRIVE), 0, 80, 1) : (rnd(0, 3) == 0 ? 0 : rnd(10, 80)));
    set_sound(k, BASS303_SLIDE, jitter(eget(k, BASS303_SLIDE), 10, 60, perturb));
    set_sound(k, BASS303_ACCDEC, jitter(eget(k, BASS303_ACCDEC), 0, 70, perturb));
    if (!perturb) {                                      /* forme d'onde et type de drive : seulement au tirage complet */
        set_sound(k, BASS303_WAVE, rnd(0, 127));
        set_sound(k, BASS303_DRVTYPE, rnd(1, 2));
    }
}

/* scope : 0 = tout (lignes, generateur, sons, tempo), 1 = lignes et generateur, 2 = sons */
static void randomize(int scope)
{
    int k, root = rnd(0, 11), scale = rnd(0, TB3PO_NSCALES - 1);
    SDL_LockAudioDevice(adev);
    for (k = 0; k < NV; k++) {
        if (scope != 2) {
            tb3po_cfg_t *g = &V[k].part.gen;
            g->root = (uint8_t)root;                    /* les deux lignes dans la meme tonalite */
            g->scale = (uint8_t)scale;
            g->density = (uint8_t)(rnd(45, 90) - (k ? 10 : 0));
            g->accent = (uint8_t)rnd(15, 60);
            g->slide = (uint8_t)rnd(5, 45);
            g->oct_range = (uint8_t)rnd(1, 3);
            g->base_oct = (uint8_t)(k ? rnd(1, 2) : 1);
            g->mutate_bars = (uint8_t)(rnd(0, 3) == 0 ? rnd(2, 4) : 0);
            g->seed = next_seed();
            tb3po_generate(&V[k].part);
            V[k].rng = g->seed;
        }
        if (scope != 1)
            sound_random(k, 0);
    }
    if (scope == 0)
        set_tempo(rnd(95, 150));
    SDL_UnlockAudioDevice(adev);
    flash("RANDOM GLOBAL", scope == 0 ? "LINES + SOUNDS + TEMPO" : scope == 1 ? "LINES" : "SOUNDS");
}

/* Y : nouvelle ligne ; X : mutation. Ils suivent la portee de RANDOM : ALL = ligne et son, LINES = ligne seule,
 * SOUND = son seul. */
static void do_new(int k)
{
    SDL_LockAudioDevice(adev);
    if (rand_scope != 2)
        regen(k);
    if (rand_scope != 1)
        sound_random(k, 0);
    SDL_UnlockAudioDevice(adev);
    {
        char b[16];
        snprintf(b, sizeof b, "TB%d", k + 1);
        flash(rand_scope == 0 ? "NEW LINE+SND" : rand_scope == 1 ? "NEW LINE" : "NEW SOUND", b);
    }
}

static void do_mutate(int k)
{
    SDL_LockAudioDevice(adev);
    if (rand_scope != 2)
        tb3po_mutate(&V[k].part, &V[k].rng);
    if (rand_scope != 1)
        sound_random(k, 1);
    SDL_UnlockAudioDevice(adev);
    {
        char b[16];
        snprintf(b, sizeof b, "TB%d", k + 1);
        flash(rand_scope == 0 ? "MUTATE L+S" : rand_scope == 1 ? "MUTATE LINE" : "MUTATE SOUND", b);
    }
}

/* ------------------------------------------------------------------ edition des pas */

static void preview(int k, int note, int accent)
{
    if (playing)
        return;
    SDL_LockAudioDevice(adev);
    voice_on(&V[k], note, accent, 0);
    SDL_UnlockAudioDevice(adev);
    preview_voice = k;
    preview_off = SDL_GetTicks() + 220;
}

static void edit_note(int dir, int octave)
{
    int k = sel_voice, c = cursor[k];
    bstep_t *st = &V[k].part.step[c];
    int d = octave ? 12 * dir : dir, n;
    SDL_LockAudioDevice(adev);
    if (bstep_gate(st) == G_REST) {
        st->flags = (uint8_t)((st->flags & ~BS_GATE_MASK) | G_NOTE);
        d = 0;
    }
    n = (int)st->note + d;
    st->note = (uint8_t)(n < 12 ? 12 : n > 96 ? 96 : n);
    SDL_UnlockAudioDevice(adev);
    preview(k, st->note, (st->flags & BS_ACCENT) != 0);
    {
        char a[24], b[24], nb[8];
        note_label(nb, st->note + V[k].part.transpose - 24);
        if (octave)
            snprintf(a, sizeof a, "OCTAVE %s", dir > 0 ? "+1" : "-1");
        else
            snprintf(a, sizeof a, "NOTE %s", nb);
        snprintf(b, sizeof b, "TB%d  STEP %02d  %s", k + 1, c + 1, nb);
        flash(a, b);
    }
}

static void edit_gate(void)
{
    int k = sel_voice, c = cursor[k];
    bstep_t *st = &V[k].part.step[c];
    int g = (bstep_gate(st) + 1) % 3;
    SDL_LockAudioDevice(adev);
    st->flags = (uint8_t)((st->flags & ~BS_GATE_MASK) | g);
    if (g == G_REST)
        st->flags &= (uint8_t) ~(BS_ACCENT | BS_SLIDE);
    SDL_UnlockAudioDevice(adev);
    if (g == G_NOTE)
        preview(k, st->note, (st->flags & BS_ACCENT) != 0);
    {
        char b[24];
        snprintf(b, sizeof b, "TB%d  STEP %02d", k + 1, c + 1);
        flash(g == G_REST ? "EMPTY STEP" : g == G_NOTE ? "NOTE" : "TIE", b);
    }
}

static void edit_flag(unsigned flag)
{
    int k = sel_voice, c = cursor[k];
    bstep_t *st = &V[k].part.step[c];
    char b[24];
    snprintf(b, sizeof b, "TB%d  STEP %02d", k + 1, c + 1);
    if (bstep_gate(st) == G_REST) {
        flash("EMPTY STEP", "A : ADD A NOTE");
        return;
    }
    SDL_LockAudioDevice(adev);
    st->flags ^= (uint8_t)flag;
    SDL_UnlockAudioDevice(adev);
    if (flag == BS_ACCENT)
        preview(k, st->note, (st->flags & BS_ACCENT) != 0);
    if (flag == BS_ACCENT)
        flash((st->flags & BS_ACCENT) ? "ACCENT ON" : "ACCENT OFF", b);
    else
        flash((st->flags & BS_SLIDE) ? "SLIDE ON" : "SLIDE OFF", b);
}

/* decale la sequence du TB k d'un pas (dir = +1 : vers la droite, plus tard ; -1 : vers la gauche, plus tot). Les notes, accents,
 * slides et tie suivent : le debut de la ligne se deplace par rapport au premier temps. Le curseur suit. */
static void rotate_core(int k, int dir)
{
    bpart_t *bp = &V[k].part;
    bstep_t old[NSTEPS];
    int len = bp->len, i;
    if (len < 2)
        return;
    SDL_LockAudioDevice(adev);
    memcpy(old, bp->step, sizeof old);
    for (i = 0; i < len; i++)
        bp->step[i] = old[((i - dir) % len + len) % len];
    shift_cnt[k] = ((shift_cnt[k] + dir) % len + len) % len;
    cursor[k] = ((cursor[k] + dir) % len + len) % len;
    SDL_UnlockAudioDevice(adev);
}

static void rotate_pattern(int k, int dir)
{
    char a[24], b[32];
    rotate_core(k, dir);
    snprintf(a, sizeof a, "SHIFT %s1", dir > 0 ? "+" : "-");
    snprintf(b, sizeof b, "TB%d  START : STEP %d", k + 1, shift_cnt[k] + 1);
    flash(a, b);
}

/* les deux TB ensemble : ils gardent leur position l'un par rapport a l'autre */
static void rotate_both(int dir)
{
    char a[24], b[32];
    rotate_core(0, dir);
    rotate_core(1, dir);
    snprintf(a, sizeof a, "SHIFT %s1", dir > 0 ? "+" : "-");
    snprintf(b, sizeof b, "TB1 + TB2  STEP %d / %d", shift_cnt[0] + 1, shift_cnt[1] + 1);
    flash(a, b);
}

/* ------------------------------------------------------------------ dessin */

static const uint8_t FONT[59][5] = {   /* ASCII 32..90, colonnes de 5x7, bit 0 = haut */
    {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x56,0x20,0x50},{0x00,0x08,0x07,0x03,0x00},
    {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x2A,0x1C,0x7F,0x1C,0x2A},{0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x80,0x70,0x30,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x00,0x60,0x60,0x00},{0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x72,0x49,0x49,0x49,0x46},{0x21,0x41,0x49,0x4D,0x33},
    {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x31},{0x41,0x21,0x11,0x09,0x07},
    {0x36,0x49,0x49,0x49,0x36},{0x46,0x49,0x49,0x29,0x1E},{0x00,0x00,0x14,0x00,0x00},{0x00,0x40,0x34,0x00,0x00},
    {0x00,0x08,0x14,0x22,0x41},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x59,0x09,0x06},
    {0x3E,0x41,0x5D,0x59,0x4E},{0x7C,0x12,0x11,0x12,0x7C},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x41,0x3E},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x41,0x51,0x73},
    {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x1C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x26,0x49,0x49,0x49,0x32},
    {0x03,0x01,0x7F,0x01,0x03},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63},{0x03,0x04,0x78,0x04,0x03},{0x61,0x59,0x49,0x4D,0x43}};

static SDL_Renderer *R;

/* Palette : toute l'interface est en blanc et en gris. Les couleurs demandees par le dessin sont converties en gris
 * (les oranges deviennent blanc) ; seul l'enregistrement a droit au vert (et l'effacement au rouge). */
static void color(int r, int g, int b)
{
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (mx - mn > 24) {
        if (r > 200 && g > 110 && g < 175 && b < 70) {
            r = g = b = 255;
        } else {
            int y = (3 * r + 6 * g + b) / 10;
            r = g = b = y;
        }
    }
    SDL_SetRenderDrawColor(R, (Uint8)r, (Uint8)g, (Uint8)b, 255);
}
static void color_rec_green(void) { SDL_SetRenderDrawColor(R, 40, 255, 90, 255); }
static void color_rec_red(void) { SDL_SetRenderDrawColor(R, 255, 50, 40, 255); }
static void rect(int x, int y, int w, int h) { SDL_Rect rc = {x, y, w, h}; SDL_RenderFillRect(R, &rc); }
static void frame(int x, int y, int w, int h) { SDL_Rect rc = {x, y, w, h}; SDL_RenderDrawRect(R, &rc); }

static int text_w(int sc, const char *s) { return (int)strlen(s) * 6 * sc - sc; }

/* Police : JetBrains Mono (SIL OFL), rendue avec stb_truetype. Taille = 10 x l'echelle : l'avance de chaque lettre
 * vaut exactement 6 x l'echelle, comme l'ancienne police en pixels, et la hauteur des capitales 7,3 x l'echelle.
 * Repli : l'ancienne police en pixels (menu L2 ou fichier absent). */
typedef struct { SDL_Texture *tex; stbtt_bakedchar bc[96]; int ok; } fontset_t;
static fontset_t FS[6];
static unsigned char *ttf_data;

static void fonts_init(void)
{
    FILE *f = fopen("jetbrainsmono_med.ttf", "rb");
    long n;
    int sc;
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    ttf_data = (unsigned char *)malloc((size_t)n);
    if (!ttf_data || fread(ttf_data, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        return;
    }
    fclose(f);
    for (sc = 1; sc <= 5; sc++) {
        const int bw = 512, bh = 512;
        unsigned char *bmp = (unsigned char *)calloc((size_t)bw * bh, 1);
        SDL_Surface *sf;
        int i;
        if (!bmp)
            continue;
        if (stbtt_BakeFontBitmap(ttf_data, 0, 10.0f * (float)sc, bmp, bw, bh, 32, 96, FS[sc].bc) <= 0) {
            free(bmp);
            continue;
        }
        sf = SDL_CreateRGBSurfaceWithFormat(0, bw, bh, 32, SDL_PIXELFORMAT_RGBA32);
        if (sf) {
            for (i = 0; i < bw * bh; i++) {
                uint8_t *d = (uint8_t *)sf->pixels + (size_t)(i / bw) * sf->pitch + (size_t)(i % bw) * 4;
                d[0] = d[1] = d[2] = 255;
                d[3] = bmp[i];
            }
            FS[sc].tex = SDL_CreateTextureFromSurface(R, sf);
            if (FS[sc].tex) {
                SDL_SetTextureBlendMode(FS[sc].tex, SDL_BLENDMODE_BLEND);
                FS[sc].ok = 1;
            }
            SDL_FreeSurface(sf);
        }
        free(bmp);
    }
}

static void text(int x, int y, int sc, const char *s)
{
    if (use_ttf && sc >= 1 && sc <= 5 && FS[sc].ok) {
        Uint8 r, g, b, a;
        const int base = y + 7 * sc;                      /* le bas des capitales tombe sur la meme ligne que l'ancienne police */
        SDL_GetRenderDrawColor(R, &r, &g, &b, &a);
        SDL_SetTextureColorMod(FS[sc].tex, r, g, b);
        for (; *s; s++, x += 6 * sc) {
            int c = (unsigned char)*s;
            const stbtt_bakedchar *q;
            SDL_Rect src, dst;
            if (c >= 'a' && c <= 'z')
                c -= 32;                                  /* tout l'affichage est en majuscules */
            if (c < 32 || c > 126)
                c = '?';
            if (c == ' ')
                continue;
            q = &FS[sc].bc[c - 32];
            src.x = q->x0; src.y = q->y0; src.w = q->x1 - q->x0; src.h = q->y1 - q->y0;
            dst.x = x + (int)(q->xoff + 0.5f); dst.y = base + (int)(q->yoff + 0.5f); dst.w = src.w; dst.h = src.h;
            SDL_RenderCopy(R, FS[sc].tex, &src, &dst);
        }
        return;
    }
    for (; *s; s++, x += 6 * sc) {
        int c = (unsigned char)*s, col, row;
        if (c >= 'a' && c <= 'z')
            c -= 32;
        if (c < 32 || c > 90)
            c = '?';
        for (col = 0; col < 5; col++) {
            uint8_t bits = FONT[c - 32][col];
            for (row = 0; row < 7; row++)
                if (bits & (1u << row))
                    rect(x + col * sc, y + row * sc, sc, sc);
        }
    }
}

/* le logo ED SATURA : image (masque de transparence 8 bits, logo_head.raw / logo_full.raw), teintee a l'affichage ;
 * a defaut, un logo dessine en pixels */
typedef struct { SDL_Texture *tex; int w, h; } logo_t;
static logo_t LOGO_HEAD, LOGO_FULL, LOGO_NAME_S, LOGO_NAME_B;     /* logo Ed satura (petit, grand) et nom de l'application (petit, grand) */

static void load_logo(logo_t *L, const char *file)
{
    FILE *f = fopen(file, "rb");
    uint8_t hdr[4];
    uint8_t *px;
    SDL_Surface *sf;
    int i;
    L->tex = NULL;
    if (!f)
        return;
    if (fread(hdr, 1, 4, f) != 4) { fclose(f); return; }
    L->w = hdr[0] | hdr[1] << 8;
    L->h = hdr[2] | hdr[3] << 8;
    px = (uint8_t *)malloc((size_t)L->w * L->h);
    if (!px || fread(px, 1, (size_t)L->w * L->h, f) != (size_t)L->w * L->h) { free(px); fclose(f); return; }
    fclose(f);
    sf = SDL_CreateRGBSurfaceWithFormat(0, L->w, L->h, 32, SDL_PIXELFORMAT_RGBA32);
    if (sf) {
        for (i = 0; i < L->w * L->h; i++) {
            uint8_t *d = (uint8_t *)sf->pixels + (size_t)(i / L->w) * sf->pitch + (size_t)(i % L->w) * 4;
            d[0] = d[1] = d[2] = 255;
            d[3] = px[i];
        }
        L->tex = SDL_CreateTextureFromSurface(R, sf);
        if (L->tex)
            SDL_SetTextureBlendMode(L->tex, SDL_BLENDMODE_BLEND);
        SDL_FreeSurface(sf);
    }
    free(px);
}

static void draw_logo(const logo_t *L, int x, int y, int r, int g, int b)
{
    SDL_Rect dst = {x, y, L->w, L->h};
    SDL_SetTextureColorMod(L->tex, (Uint8)r, (Uint8)g, (Uint8)b);
    SDL_RenderCopy(R, L->tex, NULL, &dst);
}

static int axis_down(int axis) { return pad && SDL_GameControllerGetAxis(pad, (SDL_GameControllerAxis)axis) > 16000; }
static int btn_down(int b) { return pad && SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)b); }

static void logo(int x, int y)
{
    if (LOGO_HEAD.tex) {
        draw_logo(&LOGO_HEAD, x, y, 255, 255, 255);
        return;
    }
    {
        int sc = 3, w = text_w(sc, "ED") + 12;
        color(255, 140, 0);
        rect(x, y, w, 7 * sc + 8);
        color(10, 10, 14);
        text(x + 6, y + 4, sc, "ED");
        color(255, 255, 255);
        text(x + w + 8, y + 4, sc, "SATURA");
    }
}

#define SPLASH_MS 4400

static float splash_fl = 0.0f;                           /* eclair (0..1) repris par les LED ; < 0 : noir complet */

/* logo dessine en 3D : rectangle decoupe en grille, tourne autour de Y (lacet) et de X (tangage), projete en perspective.
 * (cx, cy) : centre a l'ecran ; sc : echelle ; zl : decalage en profondeur avant rotation (epaisseur) ; couleur et alpha pour la teinte. */
static void draw_logo_3d(const logo_t *L, float cx, float cy, float sc, float yaw, float pitch, float zl, int r, int g, int b, int al)
{
    enum { NX = 8, NY = 3 };
    static SDL_Vertex vt[(NX + 1) * (NY + 1)];
    static int idx[NX * NY * 6];
    static int ready = 0;
    const float w = (float)L->w * sc, h = (float)L->h * sc, D = 900.0f;
    const float cyw = cosf(yaw), syw = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    int ix, iy, n = 0;
    if (!ready) {
        for (iy = 0; iy < NY; iy++)
            for (ix = 0; ix < NX; ix++) {
                const int a = iy * (NX + 1) + ix, b2 = a + 1, c = a + NX + 1, d = c + 1;
                idx[n++] = a; idx[n++] = b2; idx[n++] = c;
                idx[n++] = c; idx[n++] = b2; idx[n++] = d;
            }
        ready = 1;
    }
    for (iy = 0; iy <= NY; iy++)
        for (ix = 0; ix <= NX; ix++) {
            const float u = (float)ix / NX, v = (float)iy / NY;
            const float x = (u - 0.5f) * w, y = (v - 0.5f) * h;
            const float x1 = x * cyw + zl * syw, z1 = -x * syw + zl * cyw;
            const float y2 = y * cp - z1 * sp, z2 = y * sp + z1 * cp;
            const float ps = D / (D + z2);
            SDL_Vertex *p = &vt[iy * (NX + 1) + ix];
            p->position.x = cx + x1 * ps;
            p->position.y = cy + y2 * ps;
            p->tex_coord.x = u;
            p->tex_coord.y = v;
            p->color.r = (Uint8)r; p->color.g = (Uint8)g; p->color.b = (Uint8)b; p->color.a = (Uint8)(al > 255 ? 255 : al < 0 ? 0 : al);
        }
    SDL_RenderGeometry(R, L->tex, vt, (NX + 1) * (NY + 1), idx, NX * NY * 6);
}

/* trois couches (rouge, vert, bleu) en 3D, floues puis nettes, avec une epaisseur (extrusion) qui disparait en fusionnant :
 * additionnees, elles finissent en blanc pur */
static void tri_logo3d(const logo_t *L, float cx, float cy, float p, float rad, float rot, int alpha, float maxblur, float sc, float yaw, float pitch, float depth, float zb)
{
    static const int C[3][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
    int c, i, k;
    const float q = 1.0f - p, r = rad * q;
    const float bl = maxblur * q * q;
    const int taps = bl >= 0.6f ? 13 : 1;
    (void)rot;
    SDL_SetTextureBlendMode(L->tex, SDL_BLENDMODE_ADD);
    if (depth > 1.0f) {                                  /* epaisseur : copies grises empilees derriere le logo (effet bloc 3D) */
        for (k = 8; k >= 1; k--) {
            const int g = 18 + (8 - k) * 3;
            draw_logo_3d(L, cx, cy, sc, yaw, pitch, depth * (float)k / 8.0f, g, g, g + 6, alpha);
        }
    }
    for (c = 0; c < 3; c++) {
        static const float DX[3] = {-1.0f, 0.0f, 1.0f}, DY[3] = {0.08f, 0.0f, -0.08f};     /* separation horizontale (aberration d'objectif), sans rotation */
        static const float DLY[3] = {0.0f, 0.04f, 0.08f};                                   /* dephasage : chaque couche arrive avec un retard (rouge, vert, puis bleu) */
        const float pc = (p - DLY[c]) / (1.0f - DLY[2]) < 0.0f ? 0.0f : (p - DLY[c]) / (1.0f - DLY[2]) > 1.0f ? 1.0f : (p - DLY[c]) / (1.0f - DLY[2]);
        const float rc = rad * (1.0f - pc) * (1.0f - pc * 0.0f);
        const float ox = cx + DX[c] * rc, oy = cy + DY[c] * rc;
        const int al = (alpha > 255 ? 255 : alpha < 0 ? 0 : alpha) / taps;
        draw_logo_3d(L, ox, oy, sc, yaw, pitch, 0.0f, C[c][0], C[c][1], C[c][2], al);
        if (taps > 1) {
            for (i = 0; i < 6; i++) {                    /* flou : copies decalees ET a des echelles voisines (flou de zoom : le logo se tire vers l'avant) */
                const float t = (float)i * 1.0471976f;
                const float s1 = sc * (1.0f + zb * (0.5f - (float)((i * 2) % 12) / 11.0f));
                const float s2 = sc * (1.0f + zb * (0.5f - (float)((i * 2 + 1) % 12) / 11.0f));
                draw_logo_3d(L, ox + cosf(t) * bl * 0.55f, oy + sinf(t) * bl * 0.07f, s1, yaw, pitch, 0.0f, C[c][0], C[c][1], C[c][2], al);
                draw_logo_3d(L, ox + cosf(t + 0.5236f) * bl * 1.1f, oy + sinf(t + 0.5236f) * bl * 0.14f, s2, yaw, pitch, 0.0f, C[c][0], C[c][1], C[c][2], al);
            }
        }
    }
    SDL_SetTextureBlendMode(L->tex, SDL_BLENDMODE_BLEND);
}

/* intro minimale : trois couches (rouge, vert, bleu), floues et ecartees, qui se rapprochent lentement, deviennent nettes et fusionnent
 * en blanc. A plat, sans son, sans aucun effet. */
static void draw_splash(Uint32 now, Uint32 since)
{
    static int skip = -1;
    int tt, a;
    float p, ez, zs, zb;
    char *t = "ACID 303 X2";
    if (skip < 0) skip = getenv("ACID_SPLASH_T") ? atoi(getenv("ACID_SPLASH_T")) : 0;
    tt = (int)(now - since) + skip;
    a = tt * 255 / 700;
    p = (float)(tt - 500) / 3300.0f;                     /* la fusion dure environ 3,3 s */
    p = p < 0.0f ? 0.0f : p > 1.0f ? 1.0f : p;
    p = p * p * (3.0f - 2.0f * p);
    ez = (float)tt / 3800.0f;                            /* zoom : les logos partent tres gros et tres flous, puis se posent a leur taille en ralentissant, avec un flou de zoom */
    ez = ez < 0.0f ? 0.0f : ez > 1.0f ? 1.0f : ez;
    ez = 1.0f - (1.0f - ez) * (1.0f - ez) * (1.0f - ez);
    zs = 1.0f + 0.22f * (1.0f - ez);                     /* au depart : un peu plus gros (x1,22), puis le logo se pose a sa taille */
    zb = 0.10f * (1.0f - ez) * (1.0f - ez);              /* ecart d'echelle des copies : fort au debut, nul a l'arrivee */
    splash_p = p;
    splash_fl = 0.0f;
    color(0, 0, 0);
    SDL_RenderClear(R);
    if (LOGO_FULL.tex)
        tri_logo3d(&LOGO_FULL, (float)W / 2.0f, 4.0f + (float)LOGO_FULL.h / 2.0f, p, 9.0f, 5.0f, a, 9.0f, zs, 0.0f, 0.0f, 0.0f, zb);
    if (LOGO_NAME_B.tex)
        tri_logo3d(&LOGO_NAME_B, (float)W / 2.0f, 334.0f + (float)LOGO_NAME_B.h / 2.0f, p, 16.0f, -7.0f, a, 13.0f, zs, 0.0f, 0.0f, 0.0f, zb);
    else {
        color(255, 255, 255);
        text((W - text_w(3, APP_NAME)) / 2, 380, 3, APP_NAME);
    }
    {
        char ver[64];
        color(220, 220, 225);
        text((W - text_w(1, t)) / 2, 440, 1, t);
        snprintf(ver, sizeof ver, "VERSION %s  BUILD %s", APP_VERSION, __DATE__);
        color(150, 150, 165);
        text((W - text_w(1, ver)) / 2, 454, 1, ver);
    }
    SDL_RenderPresent(R);
}

/* piano roll d'une 303 : la hauteur des barres = la hauteur des notes, la barre rouge = accent,
 * le trait cyan relie une note a la suivante quand il y a un slide, le fond barre les temps */
