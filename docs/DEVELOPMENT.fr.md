# FENTANYL-o3 — notes de développement

Application pour Anbernic RG40XX V (ROCKNIX, aarch64). Deux voix TB-303, séquenceur, générateur, synthé, MIDI.
Manuel utilisateur : `MANUAL.html` (anglais). Ancien manuel : `MANUEL.fr.html`.

## Fichiers (dans `acid/`)
| Fichier | Rôle |
|---|---|
| `acid303_v3_head.c` + `acid303_v3_tail.c` | Source de l'appli, concaténés en `acid303_v3.c` (`cat head tail > acid303_v3.c`). Head = globales, LED, MIDI, audio, patchs, réglages. Tail = dessin, menu, pages, entrées, boucle principale. |
| `acid_voice.c/.h` | Voix à filtre 24 dB (MOOG / DIODE / SVF / BAND), sources internes ou Plaits. |
| `../src/fm1-x0x/firmware/src/dsp/bass303.c/.h` | Open303 de X0X (modifié : WAVE 0..127 = mélange scie/carré, champs `wb_x1/wb_y1`). Originaux : `bass303.c.orig`, `bass303.h.orig`. |
| `mi/` | Plaits (Mutable Instruments) + réverb, objets compilés dans `mi/obj-arm` et `mi/obj-mac`. |
| `lib/libSDL2-2.0.so.0` | SDL2 copiée depuis la console (liaison ARM). |
| `logo_*.raw`, `jetbrainsmono_med.ttf`, `stb_truetype.h` | Ressources. |
| `FENTANYL-o3.sh` | Lanceur ROCKNIX (copié dans `/storage/roms/ports/`). |
| `*.bakN`, `*.bak` | Sauvegardes avant chaque grosse modification. |

## Compiler
```bash
X=<workspace>/src/fm1-x0x/firmware/src; T=(-target aarch64-linux-gnu.2.36)
cat acid303_v3_head.c acid303_v3_tail.c > acid303_v3.c
# test natif (Mac)
clang -O2 -Wall -I$X/dsp -I$X/seq -I. $(sdl2-config --cflags) -c acid303_v3.c -o app3-mac.o
clang -O2 -I. -I$X/dsp -c acid_voice.c -o acid-mac.o
clang++ app3-mac.o acid-mac.o b303-mac.o tb3po-mac.o mi/obj-mac/*.o $(sdl2-config --libs) -lm -o acid303-mac
# console (ARM, Zig)
zig cc "${T[@]}" -O2 -Wno-date-time -I$X/dsp -I$X/seq -I. -I/opt/homebrew/include/SDL2 -D_REENTRANT -c acid303_v3.c -o app-arm.o
zig cc "${T[@]}" -O2 -I. -I$X/dsp -c acid_voice.c -o acid-arm.o
zig cc "${T[@]}" -O2 -I$X/dsp -I$X/seq -c $X/dsp/bass303.c -o b303-arm.o     # seulement si bass303 change
zig c++ "${T[@]}" app-arm.o acid-arm.o b303-arm.o tb3po-arm.o mi/obj-arm/*.o lib/libSDL2-2.0.so.0 -lm -o acid303
```

## Déployer sur la console
Clé SSH : `<your-ssh-key>` (déjà autorisée), `root@<console-ip>`.
```bash
K=<your-ssh-key>
ssh -i $K root@<console-ip> 'pkill acid303'
scp -i $K acid303 MANUAL.html root@<console-ip>:/storage/roms/ports/acid303/
ssh -i $K root@<console-ip> 'export XDG_RUNTIME_DIR=/var/run/0-runtime-dir WAYLAND_DISPLAY=wayland-1 SWAYSOCK=/var/run/0-runtime-dir/sway-ipc.0.sock; cd /storage/roms/ports/acid303; nohup ./acid303 >log.txt 2>&1 </dev/null & sleep 2; swaymsg "[app_id=\"acid303\"] fullscreen enable"'
```
Entrée dans la liste ROCKNIX : un script `FENTANYL-o3.sh` (nom en majuscules) dans `/storage/roms/ports/` ; `systemctl restart essway` pour rafraîchir. Capture de l'écran réel : `grim /tmp/s.png` (avec `XDG_RUNTIME_DIR` et `WAYLAND_DISPLAY`).

## Fichiers créés à l'exécution (dans le dossier de l'appli, sur la console)
`patches.dat` (8 patchs par TB), `settings.dat` (menu L2 : tempo, click, MIDI, source + interface, canaux, VACTROL, GLIDE, police, sortie, STICK). Lecture tolérante : un `settings.dat` plus court (ancienne version) reste valable, les champs ajoutés valent 0.

## Variables d'environnement de test (Mac ou console)
`ACID_DEMO=1` (deux lignes générées au lieu du projet vide : captures d'écran), `ACID_SHOT=fichier.bmp` (capture après 20 images, quitte), `ACID_SPLASH=1` + `ACID_SPLASH_T=ms` (image de l'intro à un instant donné), `ACID_PAGE`, `ACID_TB`, `ACID_MENU=1`, `ACID_MON=1` (moniteur MIDI ouvert), `ACID_AUTOPLAY=1`, `ACID_ENG=n`, `ACID_BATT=n` (batterie simulée), `ACID_MIDI=1` + `ACID_MIDI_DEV=/tmp/fifo` (entrée MIDI simulée), `ACID_DEBUG=1` (état sur stderr toutes les 0,5 s), `ACID_RAW=1` (octets MIDI non-horloge), `ACID_STICKTEST=1`, `ACID_PRESSTEST=1` (réglages de la liste), `ACID_SELFTEST=1` (patchs), `ACID_FLASH`, `ACID_CLICK`, `ACID_OUT`, `ACID_VACT`, `ACID_GLIDE`, `ACID_SUSTAIN`, `ACID_GATE`, `ACID_DECAY`, `ACID_HOLD`, `ACID_PANEL`.

## Points de conception à connaître
- **Boutons :** SDL nomme les boutons façon Xbox, la console est étiquetée façon Nintendo → `phys_button()` échange A↔B et X↔Y.
- **Couleurs :** interface blanc / gris. Vert et rouge seulement pour l'enregistrement, le stroboscope du tempo, les glissandos et les flashs (`color_rec_green()`, `color_rec_red()`).
- **Audio :** callback SDL 44,1 kHz stéréo, blocs de 128 (variable `ACID_BUF` pour changer) ; les réglages venant du stick sont calculés par bloc (`apply_mod`) puis lissés par échantillon dans `acid_render` (CUTOFF, RESO).
- **Stick :** `stkf[]` (virgule flottante, zone morte retirée) pour le direct ; `stk[]` (entier) pour l'enregistrement. Modes `stick_mode` (menu STICK) : `STK_HOLD` (défaut) = au relâchement, la position tenue (`lat_hist`, ~90 ms avant) est gardée comme décalage (`lat_val`, `latched`), non cumulative, relâchée par un clic ; `STK_SET` = la position est ajoutée à `base_par` (cumulatif) ; `STK_SPRING` = modulation temporaire. `eff_par` = valeur effective (réglage + stick), affichée par la liste et le panneau ; `held_value()` = ce que sauvegarde un patch. Test : `ACID_STICKMODE=0|1|2` + `ACID_STICKTEST=1` + `ACID_DEBUG=1` (affiche base / eff / held).
- **Horloge externe :** `clock_src == 1` → la séquence avance d'un pas tous les 6 tops reçus (`ext_pend`), attend MIDI START (`ext_start/ext_stop`, versions sans message `*_nf` appelées par le fil MIDI), PLAY arme (`ext_armed`). `ext_pend` est lu/écrit en atomique (le fil MIDI incrémente, la callback décrémente). Rien n'est renvoyé vers le port dans ce mode.
- **MIDI :** ALSA rawmidi (`/dev/snd/midiC*D*`) lu par un **fil dédié** (`midi_thread`, `poll()` 1 ms, priorité SCHED_FIFO 40 si permise) : horloge, START/CONTINUE/STOP traités à l'arrivée par `midi_rt_byte`, heures `CLOCK_MONOTONIC` en µs pour le tempo ; tous les octets passent au fil principal par la file `rxq` (`midi_ui_byte` : moniteur, voyants, CC, notes) ; la sortie (`mq`) est écrite par le même fil ; `midi_mu` protège `midi_fd` ; `midi_err` signale une interface disparue. Balayage toutes les 2 s (`midi_refresh`), moniteur (`mon_*`), voyants LED (bleu = horloge, blanc = note, violet = CC).
- **Batterie :** `/sys/class/power_supply/battery/{capacity,status}`, alerte progressive sous 25 % (`batt_level()`, `batt_pulse()`).
- **LED :** anneau de 8 LED via `/dev/ttyS2` (trame `[1, 255, 16×RGB, somme]`), initialisé par `/usr/bin/analog_sticks_ledcontrol`.
- **Alimentation USB :** le port USB-C de la console est en mode hôte (il ne la recharge pas) ; une interface MIDI alimentée par le bus peut exiger un hub alimenté.

## Niveau et piste coupée
- Master : gain 3,0 puis limiteur doux (genou à 0,6, jamais au-dessus de 1,0) dans `audio_cb` ; `master_peak` (affiché par `ACID_DEBUG`) donne la crête. Volume système PipeWire déjà à 1,00 (`wpctl get-volume @DEFAULT_AUDIO_SINK@`) ; le mixeur ALSA `Master` affiche 0 % mais n'agit pas sur le son.
- Piste coupée : voile noir (alpha 215) sur le corps de la voie dans `draw_lane`, « MUTED » en grand. Test : `ACID_MUTE=0|1`.

## Publication (version 1.0)
Dossier `../release/` : `FENTANYL-o3-1.0/` (paquet à installer), `FENTANYL-o3-1.0-source/` (sources complètes GPL-3.0-only : programme, `bass303` modifié avec `MODIFICATIONS.txt`, Plaits / Clouds / stmlib, `build.sh`, `BUILDING.md`), les deux `.zip`, `MANUAL.pdf`, `SHA256SUMS.txt`. Le PDF vient de `MANUAL.html` : `"/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" --headless=new --no-pdf-header-footer --print-to-pdf=MANUAL.pdf file://.../MANUAL.html`. Le binaire livré est celui du `build.sh arm` (lien `-s` : sans symboles ni chemins locaux ; `zig objcopy --strip-all` ne marche pas, « unimplemented »). Version du programme : `APP_VERSION` dans `acid303_v3_head.c` (1.0). Licence des logos Ed satura : **CC BY-NC-ND 4.0** (choisie par l'utilisateur), texte dans `ASSETS-LICENSE.txt` des deux paquets.

## À ne pas faire
- Ne jamais supprimer `settings.dat` / `patches.dat` sur la console pendant un déploiement : ce sont les réglages et les patchs de l'utilisateur. Le format de `settings.dat` est relu de façon tolérante (un fichier plus court reste valable).
- Essais d'enregistrement du stick : `ACID_NOSPLASH=1 ACID_STICKTEST=1 ACID_RECTEST=1 ACID_DEBUG=1` (l'intro avale le premier événement bouton si elle est active).

## Intro
`draw_splash` (head), `SPLASH_MS` 4400 ms : version **minimale** voulue par l'utilisateur. Trois couches RVB (`tri_logo3d` à plat), floues puis nettes, qui fusionnent en blanc. Pas de son, aucun autre effet. Tout le reste a été essayé puis retiré (jugé laid ou cliché : rotation 3D, épaisseur, éclairs, onde de choc, tremblement, son, bandes cinémascope — qui coupaient le haut du logo —, fuites de lumière, filet anamorphique, halo, grain, vignettage). **Ne pas les remettre sans demande.** Anciennes sources : `acid303_v3_head.bak3*`. LED de l'intro : onde rouge seule qui tourne et s'éteint à la fusion (`splash_p`). Test : `ACID_SPLASH=1 ACID_SPLASH_T=ms ACID_SHOT=f.bmp`.

## Port MIDI occupé
Un seul programme peut lire un port MIDI ALSA à la fois (`open()` renvoie `EBUSY`). `midi_busy` (head) est posé quand l'ouverture échoue à cause de cela : le menu SOURCE affiche `PORT BUSY` et l'en-tête du moniteur « PORT BUSY - ANOTHER PROGRAM HOLDS IT ». `midi_refresh` retente toutes les 2 s. Vérifié sur la console pendant qu'une autre appli (gabba) tenait le port. Diagnostic : parcourir `/proc/*/fd` pour `midiC1D0`.

## Flash d'action
`draw_flash` (tail) : la fenêtre d'information qui s'affiche à chaque action est en **haut** de l'écran (y = 3, centrée sur x = 282 dans l'espace libre de la barre entre le tempo et la batterie ; largeur 100–330), et non plus en bas à droite. Test : `ACID_FLASH="ligne1|ligne2"`.

## Démarrage
Le projet démarre **vide** (`memset` des pas des deux voix après `voice_init` dans `main`) ; `rand_scope` vaut 1 (LINES : lignes seulement, sans le son ni le tempo) par défaut. Les patchs, eux, restent sauvegardés.

## Règle des couleurs
Tout passage vers le rouge commence par un bref vert (jamais de rouge qui apparaît seul) : carré du tempo (`strobe_color`), flash des notes dans `draw_lane` (vert 0–30 ms, rouge à 70 ms, retour à la couleur à 170 ms), flash d'action, flash d'effacement des LED (vert 110 ms puis rouge), alerte batterie (`batt_t` : vert puis rouge à chaque temps pour l'icône, le halo, le message, le cadre et l'anneau de LED). Les rouges fixes (tête de lecture, slides, PLAY, poisson, onde rouge de l'intro à la demande de l'utilisateur) ne changent pas. **Respecter cette règle pour tout nouvel effet rouge.**

## Poisson
Un poisson 3D (betta rouge fluo) avait été ajouté dans la barre du haut puis **retiré à la demande de l'utilisateur** ; ne pas le remettre sans demande. Sources dans `acid303_v3_tail.bak45` et suivants.

## Licences
X0X / Open303 / TB-3PO (GPL-3.0 et MIT), Plaits (MIT, Émilie Gillet), JetBrains Mono et Anton (OFL), stb_truetype (domaine public). Le programme est publié sous GPL-3.0.
