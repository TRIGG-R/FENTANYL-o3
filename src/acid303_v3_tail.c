static float beat_age(void);
static void strobe_color(float age, float strength);
/* ------------------------------------------------------------------ interface : pages, sequenceur, synthes, menu */

/* etat des touches de combinaison : A et B en "appui court" (action au relachement) ou "maintenu" (avec haut/bas),
 * R2 maintenu = panneau des patchs, L2 = menu de l'application */
static int a_down = 0, b_down = 0, a_used = 0, b_used = 0, r2_down = 0, r2_used = 0, l2_down = 0;

enum { MN_TEMPO, MN_SOURCE, MN_CLICK, MN_OUT, MN_MIDI, MN_CH1, MN_CH2, MN_VACTROL, MN_GLIDE, MN_FONT, MN_STICK, MN_MON, MN_N };

static const char *page_name(void)
{
    static char buf[24];
    if (page == PG_SEQ)
        return "SEQUENCER";
    snprintf(buf, sizeof buf, "TB%d %s", sel_voice + 1, page == PG_SOUND ? "SYNTH" : "GENERATOR");
    return buf;
}

/* ------------------------------------------------------------------ une voie du sequenceur (grande ou en apercu) */
static void draw_lane(int k, int y0, int h, int big)
{
    voice_t *v = &V[k];
    int i, lo = 127, hi = 0, span, rowh, held = -1, sel = (k == sel_voice);
    const int x0 = 2, cw = 39, strip = big ? 17 : 12;
    const int top = y0 + strip + 1, bot = y0 + h - (big ? 13 : 1), ah = bot - top;
    static const int blk[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    char buf[48];
    for (i = 0; i < v->part.len; i++) {
        const bstep_t *st = &v->part.step[i];
        if (bstep_gate(st) != G_REST) {
            int n = st->note + v->part.transpose - 24;
            lo = n < lo ? n : lo;
            hi = n > hi ? n : hi;
        }
    }
    if (lo > hi) { lo = 33; hi = 45; }
    span = hi - lo + 4;
    if (span < 13) span = 13;
    lo -= (span - (hi - lo + 1)) / 2;
    if (lo < 0) lo = 0;
    rowh = ah / span;
    if (rowh < 4) rowh = 4;
    /* fond : temps, touches noires, octaves */
    color(sel ? 24 : 16, sel ? 22 : 16, sel ? 32 : 24);
    rect(0, y0, 640, h);
    for (i = 0; i < v->part.len; i++)
        if ((i / 4) % 2 == 0) {
            color(30, 30, 42);
            rect(x0 + i * cw, top, cw, ah);
        }
    for (i = 0; i < span; i++) {
        int n = lo + i, y = bot - (i + 1) * rowh;
        if (blk[n % 12]) {
            color(14, 14, 22);
            rect(x0, y, 16 * cw, rowh);
        }
        if (n % 12 == 0) {
            color(70, 70, 90);
            rect(x0, y + rowh - 1, 16 * cw, 1);
            note_label(buf, n);
            color(120, 120, 140);
            text(4, y + 1, 1, buf);
        }
    }
    /* notes */
    for (i = 0; i < v->part.len; i++) {
        const bstep_t *st = &v->part.step[i];
        int g = bstep_gate(st), n, y, x = x0 + i * cw, bh, by;
        if (g == G_REST) { held = -1; continue; }
        if (g == G_TIE && held >= 0) {
            n = held;
        } else {
            n = st->note + v->part.transpose - 24;
            held = n;
        }
        y = bot - (n - lo + 1) * rowh;
        if (v->mute) color(70, 70, 75);
        else if (g == G_TIE) color(105, 105, 105);
        else if (st->flags & BS_ACCENT) color(255, 255, 255);
        else color(165, 165, 165);
        if (playing && i == idx && g == G_NOTE && !v->mute) {          /* la note flashe quand elle joue : rouge, puis sa couleur */
            const float sa = (float)step_pos / (float)SR;
            const int base = (st->flags & BS_ACCENT) ? 255 : 165;
            float cr, cg, cb;
            if (sa < 0.03f) { cr = 40.0f; cg = 255.0f; cb = 90.0f; }                              /* vert d'abord... */
            else if (sa < 0.07f) { const float u = (sa - 0.03f) / 0.04f; cr = 40.0f + 215.0f * u; cg = 255.0f - 215.0f * u; cb = 90.0f - 50.0f * u; }     /* ...puis rouge... */
            else if (sa < 0.17f) { const float u = (sa - 0.07f) / 0.10f; cr = 255.0f + ((float)base - 255.0f) * u; cg = 40.0f + ((float)base - 40.0f) * u; cb = cg; }     /* ...puis la couleur de la note */
            else { cr = cg = cb = (float)base; }
            SDL_SetRenderDrawColor(R, (Uint8)cr, (Uint8)cg, (Uint8)cb, 255);
        }
        bh = rowh - 1 < 9 ? 9 : rowh - 1;
        by = y - (bh - (rowh - 1)) / 2;
        if (by < top) by = top;
        if (by + bh > bot) by = bot - bh;
        rect(x + 1, by, cw - 3, bh);
        if (g == G_NOTE) {
            char nb[8];
            color(40, 40, 40);
            rect(x + 1, by, 3, bh);
            color(0, 0, 0);
            note_label(nb, n);
            text(x + 6, by + (bh - 7) / 2, 1, nb);
        }
        if (st->flags & BS_SLIDE) {
            int nx = (i + 1) % v->part.len, n2 = v->part.step[nx].note + v->part.transpose - 24;
            if (bstep_gate(&v->part.step[nx]) != G_REST) {
                int y2 = bot - (n2 - lo + 1) * rowh, d;
                SDL_Point pts[2];
                color_rec_red();
                for (d = -1; d <= 1; d++) {
                    pts[0].x = x + cw - 3;  pts[0].y = by + bh / 2 + d;
                    pts[1].x = x + cw + 1;  pts[1].y = y2 + rowh / 2 + d;
                    SDL_RenderDrawLines(R, pts, 2);
                }
            }
            color_rec_red();
            rect(x + cw - 11, by - 3, 9, 2);
        }
    }
    /* numeros de pas (grand sequenceur) */
    if (big)
        for (i = 0; i < v->part.len; i++) {
            snprintf(buf, sizeof buf, "%d", i + 1);
            if (playing && i == idx) color_rec_red();
            else color(i % 4 == 0 ? 230 : 110, i % 4 == 0 ? 230 : 110, i % 4 == 0 ? 240 : 125);
            text(x0 + i * cw + (cw - text_w(1, buf)) / 2, bot + 3, 1, buf);
        }
    /* tete de lecture et curseur */
    if (playing && v->part.len) {
        color_rec_red();
        rect(x0 + idx * cw + (cw - 12) / 2, top - 1, 12, 3);              /* reperes rouges de la tete de lecture */
        rect(x0 + idx * cw + (cw - 12) / 2, bot - 1, 12, 3);
        rect(x0 + idx * cw, top, (idx % 4 == 0) ? 3 : 2, ah + (big ? 12 : 0));   /* trait rouge : plus epais sur chaque temps */
        color(255, 255, 255);
        frame(x0 + idx * cw, top, cw - 1, ah + (big ? 12 : 0));
        frame(x0 + idx * cw + 1, top + 1, cw - 3, ah - 2 + (big ? 12 : 0));
    }
    if (page == PG_SEQ && sel) {
        int c = cursor[k];
        color(90, 255, 120);
        frame(x0 + c * cw - 1, top - 1, cw + 1, ah + (big ? 14 : 2));
        frame(x0 + c * cw, top, cw - 1, ah + (big ? 12 : 0));
        rect(x0 + c * cw + cw / 2 - 5, top - 2, 10, 3);
    }
    /* bandeau */
    color(sel ? 255 : 150, sel ? 140 : 150, sel ? 0 : 160);
    rect(0, y0, 640, strip);
    color(0, 0, 0);
    snprintf(buf, sizeof buf, "TB%d", k + 1);
    text(6, y0 + (big ? 1 : 2), big ? 2 : 1, buf);
    {
        static const char *const FN[ACID_NKINDS] = {"DIODE", "MOOG 24", "SVF 12", "BAND"};
        int tx = big ? 52 : 34;
        if (is_acid(v))
            snprintf(buf, sizeof buf, "%s / %s", ENGS[v->eng_i].name, FN[v->acid.kind]);
        else
            snprintf(buf, sizeof buf, "%s", ENGS[v->eng_i].name);
        text(tx, y0 + (strip - 7) / 2, 1, buf);
        snprintf(buf, sizeof buf, "PATCH %d%c", patch_cur[k] + 1, patches[k][patch_cur[k]].valid ? '*' : '-');
        text(260, y0 + (strip - 7) / 2, 1, buf);
        snprintf(buf, sizeof buf, "SEED %08X", (unsigned)v->part.gen.seed);
        text(340, y0 + (strip - 7) / 2, 1, buf);
        if (v->mute)
            text(448, y0 + (strip - 7) / 2, 1, "MUTE");
        else if (v->hold)
            text(448, y0 + (strip - 7) / 2, 1, "HOLD");
        if (stick_held && rec_voice == k) {
            color_rec_green();
            rect(496, y0, 144, strip);
            color(0, 0, 0);
            snprintf(buf, sizeof buf, "FILTER REC %d.%dS", rec_len[k] / MOT_HZ, rec_len[k] % MOT_HZ / 10);
        }
        else if (mot_len[k] > 0)
            snprintf(buf, sizeof buf, "FILTER LOOP %d.%dS", mot_len[k] / MOT_HZ, mot_len[k] % MOT_HZ / 10);
        else
            buf[0] = 0;
        if (buf[0])
            text(500, y0 + (strip - 7) / 2, 1, buf);
    }
    if (big) {                                           /* petit pave XY du stick */
        int px = 606, py = top + 2, ps = 30, rec = stick_held && rec_voice == k;
        color(8, 8, 12);
        rect(px, py, ps, ps);
        if (rec) color_rec_green();
        else color(255, 255, 255);
        frame(px, py, ps, ps);
        if (rec || mot_len[k] > 0 || shown[k][0] || shown[k][1])
            rect(px + ps / 2 + shown[k][0] * (ps / 2 - 3) / 127 - 2, py + ps / 2 + shown[k][1] * (ps / 2 - 3) / 127 - 2, 5, 5);
    }
    if (v->mute) {                                       /* piste coupee : tout le corps de la voie est tres assombri, pour mettre en avant celle qui joue */
        SDL_Rect body = {0, y0 + strip, 640, h - strip};
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(R, 0, 0, 0, 215);
        SDL_RenderFillRect(R, &body);
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
        if (big) {
            color(70, 70, 76);
            text((640 - text_w(4, "MUTED")) / 2, y0 + strip + (h - strip) / 2 - 14, 4, "MUTED");
        }
    }
}

/* ------------------------------------------------------------------ oscilloscope d'un TB */
/* ombres de l'oscilloscope : les images precedentes de l'onde restent en filigrane, une en vert (la plus ancienne) et une
 * en rouge, legerement decalees, comme les repetitions d'un delay discret */
static SDL_Point scope_ghost[NV][2][320];
static int scope_ghost_n[NV][2];
static Uint32 scope_ghost_t[NV];

static void draw_scope(int k, int x, int y, int w, int h)
{
    const int n = 900, mask = SCOPE_N - 1;
    const float *b = scope_buf[k];
    int wi = scope_w[k], start, t, i, mid = y + h / 2;
    float pk = 0.0f, sc, rms = 0.0f;
    SDL_Point pts[320];
    char buf[32];
    if (w > 320) w = 320;
    color(5, 10, 8);
    rect(x, y, w, h);
    color(34, 64, 46);
    for (i = 1; i < 4; i++)
        rect(x + i * w / 4, y + 1, 1, h - 2);
    rect(x + 1, mid, w - 2, 1);
    color(50, 100, 70);
    frame(x, y, w, h);
    start = (wi - n + SCOPE_N) & mask;
    for (t = 0; t < 2400; t++) {                          /* declenchement : front montant par zero */
        int p = (start - t + SCOPE_N * 2) & mask, q = (p - 1 + SCOPE_N) & mask;
        if (b[q] <= 0.0f && b[p] > 0.0f) {
            start = p;
            break;
        }
    }
    for (i = 0; i < n; i++) {
        float a = b[(start + i) & mask];
        float aa = a < 0 ? -a : a;
        if (aa > pk) pk = aa;
        rms += a * a;
    }
    rms = sqrtf(rms / (float)n);
    sc = ((float)h / 2.0f - 4.0f) / (pk > 0.06f ? pk : 0.06f);
    if (sc > 140.0f) sc = 140.0f;
    for (i = 0; i < w; i++) {
        float a = b[(start + (i * n) / w) & mask];
        int yy = mid - (int)(a * sc);
        yy = yy < y + 1 ? y + 1 : yy > y + h - 2 ? y + h - 2 : yy;
        pts[i].x = x + i;
        pts[i].y = yy;
    }
    {
        Uint32 now = SDL_GetTicks();
        SDL_Point tmp[320];
        int g;
        if (now - scope_ghost_t[k] > 110) {                        /* une nouvelle ombre toutes les 110 ms */
            memcpy(scope_ghost[k][1], scope_ghost[k][0], sizeof scope_ghost[k][0]);
            scope_ghost_n[k][1] = scope_ghost_n[k][0];
            memcpy(scope_ghost[k][0], pts, (size_t)w * sizeof pts[0]);
            scope_ghost_n[k][0] = w;
            scope_ghost_t[k] = now;
        }
        for (g = 1; g >= 0; g--) {                                  /* d'abord la plus ancienne (verte), puis la rouge */
            int i, dx = g ? -3 : 3, dy = g ? 2 : -2;
            if (scope_ghost_n[k][g] != w)
                continue;
            for (i = 0; i < w; i++) {
                tmp[i].x = scope_ghost[k][g][i].x + dx;
                tmp[i].y = scope_ghost[k][g][i].y + dy;
                if (tmp[i].y < y + 1) tmp[i].y = y + 1;
                if (tmp[i].y > y + h - 2) tmp[i].y = y + h - 2;
            }
            if (g) SDL_SetRenderDrawColor(R, 20, 118, 52, 255);
            else SDL_SetRenderDrawColor(R, 132, 24, 24, 255);
            SDL_RenderDrawLines(R, tmp, w);
        }
    }
    color(255, 255, 255);
    SDL_RenderDrawLines(R, pts, w);
    snprintf(buf, sizeof buf, "TB%d  LEVEL", k + 1);
    color(120, 160, 135);
    text(x + 4, y + 3, 1, buf);
    {                                                      /* jauge de niveau */
        int bw = (int)(rms * 4.0f * (float)(w - 8));
        bw = bw > w - 8 ? w - 8 : bw;
        color(30, 50, 40);
        rect(x + 4, y + h - 9, w - 8, 4);
        color(rms * 4.0f > 0.85f ? 255 : 200, rms * 4.0f > 0.85f ? 255 : 200, rms * 4.0f > 0.85f ? 255 : 200);
        rect(x + 4, y + h - 9, bw, 4);
    }
}

/* ------------------------------------------------------------------ listes de reglages (pages synthe) */
static int page_rows(int *out)
{
    int n = 0, r;
    const voice_t *v = &V[sel_voice];
    if (page == PG_SOUND) {
        for (r = 0; r < BASS303_NPARAMS; r++)
            out[n++] = r;
        out[n++] = ROW_SUSTAIN;
        out[n++] = ROW_ATTACK;
        out[n++] = ROW_RELEASE;
        out[n++] = ROW_GATE;
        out[n++] = ROW_HOLD;
        out[n++] = ROW_ENGINE;
        if (is_acid(v))
            out[n++] = ROW_FILTER;
        if (is_acid(v) && is_ext(v)) {
            out[n++] = ROW_S1; out[n++] = ROW_S2; out[n++] = ROW_S3;
        } else if (is_acid(v) && v->acid.src != SRC_ONE) {
            out[n++] = ROW_S1;
        }
    } else if (page == PG_GEN) {
        for (r = ROW_GEN0; r <= ROW_RAND; r++)
            if (r != ROW_BPM)
                out[n++] = r;
        out[n++] = ROW_SHIFT;
        out[n++] = ROW_PATCH;
    }
    return n;
}

static int row_visible(int row)
{
    int rows[32], n = page_rows(rows), i;
    for (i = 0; i < n; i++)
        if (rows[i] == row)
            return 1;
    return 0;
}

static const char *src_label(const voice_t *v, int i)
{
    static const char *const EXT[3] = {"HARMON", "TIMBRE", "MORPH"};
    if (is_ext(v))
        return EXT[i];
    return v->acid.src == SRC_TWO ? "DETUNE" : v->acid.src == SRC_FIVE ? "SPREAD" : "SUBLVL";
}

static void row_info(int row, char *label, size_t ln, char *val, size_t vn, int *fracp)
{
    voice_t *v = &V[sel_voice];
    tb3po_cfg_t *g = &v->part.gen;
    int frac = 0;
    (void)ln;
    (void)vn;
    if (row < BASS303_NPARAMS) {
        const x0x_param_t *p = bass303_param(row);
        int n = eget(sel_voice, row);
        if (row == BASS303_CUTOFF && eff_par[sel_voice][0] >= 0) n = eff_par[sel_voice][0];      /* la meme valeur que le panneau du stick : reglage + stick */
        if (row == BASS303_RESO && eff_par[sel_voice][1] >= 0) n = eff_par[sel_voice][1];
        snprintf(label, ln, "%s", p->name);
        if (p->names)
            snprintf(val, vn, "%s", p->names[n]);
        else
            snprintf(val, vn, "%d", n);
        frac = p->max ? n * 100 / p->max : 0;
    } else {
        snprintf(label, ln, "%s", GEN_NAMES[row - ROW_GEN0]);
        switch (row) {
        case ROW_DENS: snprintf(val, vn, "%d", g->density); frac = g->density; break;
        case ROW_ACC: snprintf(val, vn, "%d", g->accent); frac = g->accent; break;
        case ROW_SLIDE: snprintf(val, vn, "%d", g->slide); frac = g->slide; break;
        case ROW_OCT: snprintf(val, vn, "%d", g->oct_range); frac = g->oct_range * 33; break;
        case ROW_ROOT: snprintf(val, vn, "%s", ROOTN[g->root % 12]); frac = g->root * 100 / 11; break;
        case ROW_SCALE: snprintf(val, vn, "%s", TB3PO_SCALE_NAMES[g->scale]); frac = g->scale * 20; break;
        case ROW_MUT: snprintf(val, vn, g->mutate_bars ? "%d BARS" : "OFF", g->mutate_bars); frac = g->mutate_bars * 12; break;
        case ROW_RAND: snprintf(val, vn, "%s", RAND_NAMES[rand_scope]); frac = 0; break;
        case ROW_ENGINE: snprintf(val, vn, "%s", ENGS[v->eng_i].name); frac = v->eng_i * 100 / (NENGS - 1); break;
        case ROW_FILTER: {
            static const char *const FN[ACID_NKINDS] = {"DIODE", "MOOG 24", "SVF 12", "BAND"};
            snprintf(val, vn, "%s", FN[v->acid.kind]);
            frac = (v->acid.kind == ACID_MOOG ? 0 : v->acid.kind == ACID_DIODE ? 1 : v->acid.kind == ACID_SVF ? 2 : 3) * 33;
            break;
        }
        case ROW_SUSTAIN: snprintf(val, vn, "%d", v->sus); frac = v->sus * 100 / 127; break;
        case ROW_GATE:
            if (v->gatelen >= 126) snprintf(val, vn, "FULL");
            else snprintf(val, vn, "%d %%", (int)(10.0f + 88.0f * (float)v->gatelen / 127.0f));
            frac = v->gatelen * 100 / 127;
            break;
        case ROW_ATTACK: {
            float s = 0.0008f * powf(375.0f, (float)v->att / 127.0f) * 1000.0f;
            snprintf(val, vn, s < 10.0f ? "%.1f MS" : "%.0f MS", s);
            frac = v->att * 100 / 127;
            break;
        }
        case ROW_RELEASE: {
            float s = 0.012f * powf(667.0f, (float)v->rel / 127.0f);
            if (s < 1.0f) snprintf(val, vn, "%.0f MS", s * 1000.0f);
            else snprintf(val, vn, "%.1f S", s);
            frac = v->rel * 100 / 127;
            break;
        }
        case ROW_HOLD: snprintf(val, vn, "%s", v->hold ? "ON" : "OFF"); frac = v->hold ? 100 : 0; break;
        case ROW_SHIFT: snprintf(val, vn, "STEP %d", shift_cnt[sel_voice] + 1); frac = v->part.len > 1 ? shift_cnt[sel_voice] * 100 / (v->part.len - 1) : 0; break;
        case ROW_PATCH:
            snprintf(val, vn, "%d%s", patch_cur[sel_voice] + 1, patches[sel_voice][patch_cur[sel_voice]].valid ? " SAVED" : " EMPTY");
            frac = patch_cur[sel_voice] * 100 / (NPATCH - 1);
            break;
        case ROW_S1: case ROW_S2: case ROW_S3:
            snprintf(label, ln, "%s", src_label(v, row - ROW_S1));
            snprintf(val, vn, "%d", v->acid.sp[row - ROW_S1]);
            frac = v->acid.sp[row - ROW_S1] * 100 / 127;
            break;
        default: val[0] = 0; break;
        }
    }
    *fracp = frac;
}

static void flash_row(int row)
{
    char label[16], val[16], a[40];
    int frac;
    row_info(row, label, sizeof label, val, sizeof val, &frac);
    snprintf(a, sizeof a, "%s", label);
    flash(a, val);
}

static void draw_row(int row, int x, int y)
{
    char label[16], val[16];
    int frac = 0, hl = (page != PG_SEQ && !menu_open && row == sel_row);
    row_info(row, label, sizeof label, val, sizeof val, &frac);
    if (hl) {
        color(255, 140, 0);
        rect(x - 4, y - 2, 300, 17);
        color(0, 0, 0);
    } else {
        color(210, 210, 215);
    }
    text(x, y, 2, label);
    text(x + 118, y, 2, val);
    color(hl ? 0 : 80, hl ? 0 : 80, hl ? 0 : 95);
    rect(x + 210, y + 4, 80, 6);
    color(hl ? 255 : 230, hl ? 255 : 150, hl ? 255 : 30);
    rect(x + 210, y + 4, 80 * frac / 100, 6);
}

/* ------------------------------------------------------------------ cases L1 / L2 / R2 / R1 */
static void mod_box(int x, int w, const char *key, const char *l1, const char *l2, int active, int chord)
{
    int tx;
    if (chord) color(255, 255, 255);
    else if (active) color(255, 255, 255);
    else color(28, 28, 38);
    rect(x, 436, w, 30);
    color(active || chord ? 255 : 70, active || chord ? 255 : 70, active || chord ? 255 : 85);
    frame(x, 436, w, 30);
    color(active || chord ? 0 : 255, active || chord ? 0 : 140, 0);
    text(x + 5, 443, 2, key);
    tx = x + 5 + text_w(2, key) + 8;
    color(active || chord ? 0 : 200, active || chord ? 0 : 200, active || chord ? 0 : 215);
    text(tx, 440, 1, l1);
    color(active || chord ? 20 : 120, active || chord ? 20 : 120, active || chord ? 20 : 135);
    text(tx, 452, 1, l2);
}

static void draw_modifiers(void)
{
    int l1 = btn_down(SDL_CONTROLLER_BUTTON_LEFTSHOULDER), r1 = btn_down(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    int chord = l1 && r1;
    const char *s1 = (sel_voice == 0 && page == PG_SOUND) ? "SOUND > GEN" : (sel_voice == 0 && page == PG_GEN) ? "GEN > SEQ" : "SYNTH";
    const char *s2 = (sel_voice == 1 && page == PG_SOUND) ? "SOUND > GEN" : (sel_voice == 1 && page == PG_GEN) ? "GEN > SEQ" : "SYNTH";
    char a[24];
    snprintf(a, sizeof a, "RANDOM %s", RAND_NAMES[rand_scope]);
    mod_box(4, 118, "L1", chord ? a : "TB 1", s1, (sel_voice == 0 && page != PG_SEQ) || l1, chord);
    mod_box(126, 214, "L2", "MENU", menu_open ? "L2 / B : CLOSE" : "TEMPO MIDI CLICK SOURCE", menu_open || l2_down, 0);
    mod_box(348, 166, "R2", page == PG_SEQ ? "PATCHES  (TAP: SLIDE)" : "PATCHES 1-8", "HOLD : VIEW", r2_down, 0);
    mod_box(518, 118, "R1", chord ? a : "TB 2", s2, (sel_voice == 1 && page != PG_SEQ) || r1, chord);
}

/* ------------------------------------------------------------------ panneau des patchs (R2 maintenu) */
static void draw_patch_panel(void)
{
    int n, k = sel_voice;
    char buf[48];
    color(8, 8, 14);
    rect(4, 222, 632, 212);
    color(255, 140, 0);
    frame(4, 222, 632, 212);
    snprintf(buf, sizeof buf, "TB %d PATCHES", k + 1);
    text(14, 230, 2, buf);
    for (n = 0; n < NPATCH; n++) {
        const patch_t *p = &patches[k][n];
        int x = 14 + (n % 4) * 154, y = 254 + (n / 4) * 62, cur = (n == patch_cur[k]);
        if (cur) color(255, 140, 0);
        else color(p->valid ? 50 : 24, p->valid ? 70 : 24, p->valid ? 120 : 34);
        rect(x, y, 146, 54);
        color(cur ? 0 : 255, cur ? 0 : 255, cur ? 0 : 255);
        snprintf(buf, sizeof buf, "%d", n + 1);
        text(x + 8, y + 8, 4, buf);
        color(cur ? 20 : 200, cur ? 20 : 200, cur ? 20 : 215);
        text(x + 44, y + 10, 1, p->valid ? "SAVED" : "EMPTY");
        if (p->valid)
            text(x + 44, y + 24, 1, ENGS[p->eng_i < NENGS ? p->eng_i : 0].name);
    }
    color(255, 255, 255);
    text(14, 384, 2, "L/R  SELECT AND LOAD");
    text(14, 402, 2, "A  LOAD   B  SAVE HERE");
    color(150, 150, 165);
    text(14, 420, 1, "A PATCH KEEPS THE TB ENGINE, FILTER, SETTINGS AND NOTE LINE");
}

/* ------------------------------------------------------------------ menu de l'application (L2) */
static void menu_value(int i, char *val, size_t n)
{
    static const char *const MIDI_NAMES[4] = {"OFF", "INPUT", "OUTPUT", "INPUT+OUTPUT"};
    switch (i) {
    case MN_TEMPO: snprintf(val, n, "%d BPM", bpm); break;
    case MN_SOURCE:
        if (!clock_src)
            snprintf(val, n, "INTERNAL");
        else if (midi_sel >= 0) {
            char *p;
            snprintf(val, n, "%.17s", mports[midi_sel].label);
            if ((p = strstr(val, " (")) != NULL) *p = 0;
        } else
            snprintf(val, n, "%s", midi_busy ? "PORT BUSY" : "NO INTERFACE");
        break;
    case MN_CLICK: snprintf(val, n, "%s", click_on ? "ON" : "OFF"); break;
    case MN_OUT: snprintf(val, n, "%s", out_mode ? "STEREO" : "SPLIT : TB1 L / TB2 R"); break;
    case MN_MIDI: snprintf(val, n, "%s", MIDI_NAMES[midi_mode]); break;
    case MN_CH1: snprintf(val, n, "%d", midi_ch[0] + 1); break;
    case MN_CH2: snprintf(val, n, "%d", midi_ch[1] + 1); break;
    case MN_VACTROL: snprintf(val, n, "%d %%", vactrol_amt); break;
    case MN_FONT: snprintf(val, n, "%s", use_ttf ? "JETBRAINS MONO" : "PIXEL"); break;
    case MN_STICK: snprintf(val, n, "%s", stick_mode == STK_HOLD ? "HOLD POSITION" : stick_mode == STK_SET ? "SET VALUE" : "SPRING"); break;
    case MN_MON: snprintf(val, n, "%s", mon_on ? "ON" : "OFF"); break;
    default: snprintf(val, n, "%d %%", glide_amt); break;
    }
}

static const char *const MENU_LAB[MN_N] = {"TEMPO", "SOURCE", "CLICK", "OUTPUT", "MIDI", "TB1 CHANNEL", "TB2 CHANNEL", "VACTROL", "GLIDE", "FONT", "STICK", "MIDI MONITOR"};

static void menu_flash(void)
{
    char val[48];
    menu_value(menu_row, val, sizeof val);
    flash(MENU_LAB[menu_row], val);
}

static void menu_change(int dx, int fast)
{
    switch (menu_row) {
    case MN_TEMPO:
        SDL_LockAudioDevice(adev);
        set_tempo(bpm + dx * (fast ? 5 : 1));
        SDL_UnlockAudioDevice(adev);
        break;
    case MN_SOURCE: {                                    /* INTERNAL, puis chaque interface MIDI detectee (son horloge) */
        int cnt = 1 + nports, cur = clock_src ? 1 + (midi_sel > 0 ? midi_sel : 0) : 0;
        cur = (cur + cnt + dx) % cnt;
        if (cur == 0) {
            clock_src = 0;
        } else {
            clock_src = 1;
            if (midi_sel != cur - 1)
                midi_open_sel(cur - 1);
            ext_stop();                                  /* on attend le MIDI START de la machine */
        }
        break;
    }
    case MN_CLICK: click_on = !click_on; break;
    case MN_OUT:
        out_mode = !out_mode;
        SDL_LockAudioDevice(adev);
        apply_out_mode();
        SDL_UnlockAudioDevice(adev);
        break;
    case MN_MIDI: midi_mode = (midi_mode + 4 + dx) % 4; break;
    case MN_CH1: midi_ch[0] = (midi_ch[0] + 16 + dx) % 16; break;
    case MN_CH2: midi_ch[1] = (midi_ch[1] + 16 + dx) % 16; break;
    case MN_VACTROL: vactrol_amt = SDL_clamp(vactrol_amt + dx * (fast ? 10 : 5), 0, 100); break;
    case MN_GLIDE: glide_amt = SDL_clamp(glide_amt + dx * (fast ? 10 : 5), 0, 100); break;
    case MN_FONT: use_ttf = !use_ttf; break;
    case MN_STICK: {
        int q;
        static const int ORDER[3] = {STK_HOLD, STK_SET, STK_SPRING};
        int cur = stick_mode == STK_HOLD ? 0 : stick_mode == STK_SET ? 1 : 2;
        stick_mode = ORDER[(cur + 3 + dx) % 3];
        for (q = 0; q < NV; q++) latched[q] = 0;
        break;
    }
    case MN_MON: mon_on = !mon_on; break;
    default: break;
    }
    settings_save();
    menu_flash();
}

static void draw_menu(void)
{
    const char *const *LAB = MENU_LAB;
    char val[48], buf[64];
    int i, x = 70, y0 = 78;
    color(0, 0, 0);
    rect(50, 50, 540, 388);
    color(255, 140, 0);
    frame(50, 50, 540, 388);
    frame(51, 51, 538, 386);
    text(70, 58, 3, "MENU");
    color(150, 150, 165);
    text(200, 66, 1, "L2 OR B TO CLOSE");
    for (i = 0; i < MN_N; i++) {
        int y = y0 + 26 + i * 20, hl = (i == menu_row);
        menu_value(i, val, sizeof val);
        if (hl) {
            color(255, 140, 0);
            rect(x - 6, y - 3, 500, 19);
            color(0, 0, 0);
        } else {
            color(220, 220, 225);
        }
        text(x, y, 2, LAB[i]);
        text(x + 190, y, 2, val);
        if (i == MN_SOURCE && clock_src && midi_sel >= 0) {              /* les trois types de donnees recues : horloge, note, CC */
            const Uint32 nw = SDL_GetTicks();
            const int ix = x + 190 + 12 * (int)strlen(val) + 12, iy = y + 1;
            const int on[3] = {nw - midi_clk_t < 300, nw - midi_note_t < 300, nw - midi_cc_t < 300};
            const Uint8 cr[3] = {60, 255, 190}, cg[3] = {110, 255, 60}, cb[3] = {255, 255, 255};
            int q;
            for (q = 0; q < 3; q++) {
                const int qx = ix + q * 22;
                if (on[q]) SDL_SetRenderDrawColor(R, cr[q], cg[q], cb[q], 255);
                else if (hl) SDL_SetRenderDrawColor(R, 110, 70, 0, 255);
                else SDL_SetRenderDrawColor(R, 70, 70, 82, 255);
                if (q == 0) {                                            /* horloge */
                    frame(qx, iy, 14, 14);
                    rect(qx + 7, iy + 3, 1, 5);
                    rect(qx + 7, iy + 7, 4, 1);
                } else if (q == 1) {                                     /* note */
                    rect(qx + 2, iy + 9, 5, 4);
                    rect(qx + 6, iy + 2, 1, 9);
                    rect(qx + 7, iy + 2, 4, 2);
                } else {                                                 /* CC : trois curseurs */
                    rect(qx + 1, iy + 6, 3, 8);
                    rect(qx + 5, iy + 1, 3, 13);
                    rect(qx + 9, iy + 8, 3, 6);
                }
            }
        }
    }
    if (mon_on) {                                        /* moniteur en temps reel */
        int q;
        color(255, 255, 255);
        snprintf(buf, sizeof buf, "MONITOR  %s", midi_fd >= 0 ? midi_name : midi_busy ? "PORT BUSY - ANOTHER PROGRAM HOLDS IT" : "NO PORT OPEN");
        text(x, 346, 1, buf);
        color(160, 160, 175);
        snprintf(buf, sizeof buf, "RX %lu BYTES  %lu MSGS  SENSE %lu  %s", mon_bytes, mon_msgs, mon_sense,
                mon_bytes == 0 ? "NOTHING RECEIVED" : SDL_GetTicks() - mon_t < 1000 ? "DATA LIVE" : "IDLE");
        text(x, 357, 1, buf);
        {
            const int live = mon_clk_live;                   /* l'horloge : 24 tops par temps, un carre par top */
            for (q = 0; q < 24; q++) {
                if (live && q <= (mon_tick + 23) % 24 && mon_clk > 0) SDL_SetRenderDrawColor(R, q % 6 == 0 ? 255 : 60, q % 6 == 0 ? 255 : 110, 255, 255);
                else SDL_SetRenderDrawColor(R, 36, 36, 50, 255);
                rect(x + q * 10, 369, 8, 6);
            }
            color(live ? 255 : 130, live ? 255 : 130, live ? 255 : 145);
            if (live && midi_bpm_in > 0.0f)
                snprintf(buf, sizeof buf, "CLOCK  BEAT %lu  %.1f BPM  (%lu TICKS)", mon_beat, (double)midi_bpm_in, mon_clk);
            else if (live)
                snprintf(buf, sizeof buf, "CLOCK  BEAT %lu  (%lu TICKS)", mon_beat, mon_clk);
            else
                snprintf(buf, sizeof buf, "CLOCK  NONE  (%lu TICKS SO FAR)", mon_clk);
            text(x + 250, 368, 1, buf);
        }
        color(160, 160, 175);
        text(x, 381, 1, clock_src != 1 ? "SYNC : INTERNAL TEMPO (EXTERNAL CLOCK IGNORED)" : playing ? "SYNC : FOLLOWING EXTERNAL CLOCK (1 STEP = 6 TICKS)" : ext_armed ? "SYNC : ARMED - STARTS ON NEXT CLOCK TICK" : "SYNC : EXTERNAL - WAITING FOR MIDI START (OR PRESS PLAY TO ARM)");
        for (q = 0; q < MON_N; q++) {
            if (!mon_log[q][0]) continue;
            color(q == 0 ? 255 : 200 - q * 18, q == 0 ? 255 : 200 - q * 18, q == 0 ? 255 : 210 - q * 18);
            text(x, 392 + q * 9, 1, mon_log[q]);
        }
    } else {
        color(130, 130, 145);
        snprintf(buf, sizeof buf, "ICONS : CLOCK  NOTE  CC      LAST : CC%d = %d   NOTE %d", midi_cc_num, midi_cc_val, midi_note_num);
        if (midi_cc_num < 0 && midi_note_num < 0)
            snprintf(buf, sizeof buf, "ICONS : CLOCK  NOTE  CC      NOTHING RECEIVED YET");
        text(x, 348, 1, buf);
        if (midi_bpm_in > 0.0f)
            snprintf(buf, sizeof buf, "CLOCK RECEIVED : %d BPM", (int)(midi_bpm_in + 0.5f));
        else
            snprintf(buf, sizeof buf, "NO MIDI CLOCK RECEIVED");
        text(x, 362, 1, buf);
        text(x, 376, 1, "STICK LEDS : BLUE = CLOCK   WHITE = NOTE   VIOLET = CC");
        text(x, 392, 1, "SOURCE : LEFT/RIGHT PICKS INTERNAL OR A MIDI INTERFACE (ITS CLOCK)");
    }
    text(x, 429, 1, "UP/DOWN SELECT   LEFT/RIGHT CHANGE (A : NEXT)");
}

/* ------------------------------------------------------------------ pages */
/* un trait de rouge dans un decor blanc : un voyant qui stroboscope a chaque temps (plus fort sur le premier temps),
 * les reperes de la tete de lecture, et le premier clignotement du flash d'action */
/* age (en secondes) depuis le debut du temps en cours, ou une grande valeur a l'arret */
static float beat_age(void)
{
    if (!playing || step_len <= 0)
        return 9.0f;
    return (float)((idx % 4) * step_len + step_pos) / (float)SR;
}

/* couleur du stroboscope : vert au debut du temps, puis rouge en ~0,11 s, puis le rouge s'eteint */
static void strobe_color(float age, float strength)
{
    float tt = age / 0.11f, fade = (age < 0.16f ? 1.0f : expf(-(age - 0.16f) / 0.22f)) * strength;     /* vert -> rouge franc en 0,11 s, tenu un instant, puis s'eteint */
    int r, g, b;
    if (tt > 1.0f) tt = 1.0f;
    r = (int)((40.0f + 215.0f * tt) * fade);
    g = (int)((255.0f - 215.0f * tt) * fade);
    b = (int)((90.0f - 50.0f * tt) * fade);
    SDL_SetRenderDrawColor(R, (Uint8)(r < 12 && g < 12 ? 22 : r), (Uint8)(g < 8 ? 6 : g), (Uint8)(b < 8 ? 6 : b), 255);
}

/* batterie : lue dans sysfs toutes les 5 s ; ACID_BATT=nn pour les essais */
static void batt_poll(Uint32 now)
{
    static Uint32 last = 0;
    FILE *f;
    char buf[32];
    if (last && now - last < 5000)
        return;
    last = now;
    if (getenv("ACID_BATT")) { batt_pct = atoi(getenv("ACID_BATT")); return; }
    if ((f = fopen("/sys/class/power_supply/battery/capacity", "r")) != NULL) {
        if (fgets(buf, sizeof buf, f)) batt_pct = atoi(buf);
        fclose(f);
    }
    if ((f = fopen("/sys/class/power_supply/battery/status", "r")) != NULL) {
        batt_chg = 0;
        if (fgets(buf, sizeof buf, f)) batt_chg = (buf[0] == 'C');        /* Charging */
        fclose(f);
    }
}

static void draw_battery(Uint32 now)
{
    char buf[16];
    int x = 392, y = 6, fill, k;
    float lv, e, tc;
    batt_poll(now);
    if (batt_pct < 0)
        return;
    lv = batt_level();
    e = batt_pulse(now);
    tc = batt_t(now);
    if (lv > 0.0f) {                                                 /* batterie basse : halo qui pulse au tempo, plus fort et plus rouge quand la charge baisse */
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
        for (k = 1; k <= 5; k++) {
            const int al = (int)(230.0f * e * lv * (1.0f - (float)k / 6.0f));
            SDL_SetRenderDrawColor(R, (Uint8)(40.0f + 215.0f * tc), (Uint8)(255.0f - 215.0f * tc), (Uint8)(90.0f - 50.0f * tc), (Uint8)(al < 0 ? 0 : al));    /* vert puis rouge */
            frame(x - 2 * k, y - 2 * k, 29 + 4 * k, 13 + 4 * k);
        }
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
        {                                                            /* l'icone passe du vert au rouge (ou au rose) a chaque temps */
            const float tr = 255.0f, tg = lv > 0.5f ? 50.0f : 230.0f * (1.0f - lv * 1.6f), tb = lv > 0.5f ? 40.0f : 230.0f * (1.0f - lv * 1.6f);
            SDL_SetRenderDrawColor(R, (Uint8)(40.0f + (tr - 40.0f) * tc), (Uint8)(255.0f + (tg - 255.0f) * tc), (Uint8)(90.0f + (tb - 90.0f) * tc), 255);
        }
    } else {
        color(230, 230, 235);
    }
    frame(x, y, 26, 13);
    rect(x + 26, y + 3, 3, 7);
    fill = (batt_pct * 22) / 100;
    if (lv > 0.0f && fill < 1) fill = 1;
    rect(x + 2, y + 2, fill, 9);
    snprintf(buf, sizeof buf, "%s%d%%", batt_chg ? "+" : "", batt_pct);
    text(x + 36, lv > 0.4f ? y : y + 2, lv > 0.4f ? 2 : 1, buf);
    if (lv > 0.0f) {                                                 /* le message : plus pressant sous 10 % */
        const int crit = batt_pct <= 10;
        const char *msg = crit ? "CHARGE NOW" : "LOW BATTERY";
        const Uint8 mr = (Uint8)(40.0f + 215.0f * tc), mg = (Uint8)(255.0f - 205.0f * tc), mb = (Uint8)(90.0f - 50.0f * tc);
        if (crit && e > 0.45f) {
            SDL_SetRenderDrawColor(R, mr, mg, mb, 255);
            rect(x - 2, y + 18, text_w(1, msg) + 6, 11);
            color(0, 0, 0);
        } else {
            SDL_SetRenderDrawColor(R, mr, mg, mb, 255);
        }
        text(x + 1, y + 20, 1, msg);
    }
}

/* batterie basse : un cadre rouge pulse sur le bord de l'ecran, au tempo ; epais et vif quand la charge est presque vide */
static void draw_batt_overlay(Uint32 now)
{
    const float lv = batt_level();
    int t, i;
    if (lv <= 0.0f)
        return;
    t = 1 + (int)(6.0f * lv * lv);
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
    for (i = 0; i < t; i++) {
        const int al = (int)(255.0f * lv * batt_pulse(now) * 0.9f * (1.0f - (float)i / (float)(t + 1)));
        const float tc2 = batt_t(now);
        SDL_SetRenderDrawColor(R, (Uint8)(40.0f + 215.0f * tc2), (Uint8)(255.0f - 225.0f * tc2), (Uint8)(90.0f - 60.0f * tc2), (Uint8)(al < 0 ? 0 : al));      /* vert puis rouge */
        frame(i, i, 640 - 2 * i, 480 - 2 * i);
    }
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_NONE);
}

static void draw_header(void)
{
    char buf[64];
    logo(3, 1);
    {
        const float age = beat_age();
        const int down = (idx % 16 == 0 || idx / 4 == 0) ? 1 : 0;           /* premier temps de la mesure */
        const float st = down ? 1.0f : 0.8f;
        const int sz = (age < 0.10f && playing) ? (down ? 20 : 17) : 14;
        strobe_color(age, st);
        rect(151 - sz / 2, 13 - sz / 2, sz, sz);                           /* voyant : vert puis rouge en une fraction de seconde */
        if (playing) {                                                      /* barre de progression : la position dans la mesure */
            int i;
            for (i = 0; i < 16; i++) {
                if (i == idx % 16) color_rec_red();
                else SDL_SetRenderDrawColor(R, 44, 14, 14, 255);
                rect(2 + i * 39, 43, 37, 2);
            }
        }
    }
    draw_battery(SDL_GetTicks());
    snprintf(buf, sizeof buf, "%d BPM", bpm);
    color(240, 240, 245);
    text(52, 5, 2, buf);
    if (playing) color_rec_red();
    else color(150, 150, 160);
    text(52, 26, 1, playing ? "PLAY" : clock_src == 1 ? (ext_armed ? "ARMED" : "WAIT START") : "STOP");
    color(120, 120, 135);
    text(clock_src ? 124 : 90, 26, 1, clock_src ? "MIDI CLOCK" : "ACID 303 X2");
    if (LOGO_NAME_S.tex) {                               /* le nom de l'application, dans le style du logo Ed satura */
        draw_logo(&LOGO_NAME_S, 500 + (136 - LOGO_NAME_S.w) / 2, 4, 255, 255, 255);
    } else {
        color(255, 255, 255);
        rect(500, 3, 136, 21);
        color(0, 0, 0);
        text(500 + (136 - text_w(2, APP_NAME)) / 2, 6, 2, APP_NAME);
    }
    color(page == PG_SEQ ? 60 : 90, page == PG_SEQ ? 90 : 255, page == PG_SEQ ? 110 : 120);
    rect(500, 27, 136, 16);
    color(0, 0, 0);
    {
        const char *pn = page_name();
        text(500 + (136 - text_w(1, pn)) / 2, 32, 1, pn);
    }
}

static void draw_rec_badge(void)
{
    if (stick_held && rec_voice >= 0) {
        char buf[32];
        color_rec_green();
        rect(250, 4, 120, 20);
        color(0, 0, 0);
        snprintf(buf, sizeof buf, "REC TB%d", rec_voice + 1);
        text(250 + (120 - text_w(2, buf)) / 2, 7, 2, buf);
    }
}

static void draw_step_strip(int y)
{
    voice_t *v = &V[sel_voice];
    int c = cursor[sel_voice];
    const bstep_t *st = &v->part.step[c];
    int g = bstep_gate(st);
    char buf[40], nb[8];
    color(18, 18, 26);
    rect(0, y, 640, 42);
    color(90, 255, 120);
    snprintf(buf, sizeof buf, "TB%d STEP %02d", sel_voice + 1, c + 1);
    text(10, y + 6, 2, buf);
    if (g == G_REST) {
        color(150, 150, 160);
        text(10, y + 24, 2, "EMPTY");
    } else {
        note_label(nb, st->note + v->part.transpose - 24);
        color(255, 200, 80);
        text(200, y + 6, 4, nb);
        text(300, y + 14, 2, g == G_TIE ? "TIE" : "NOTE");
        color((st->flags & BS_ACCENT) ? 255 : 70, (st->flags & BS_ACCENT) ? 255 : 70, (st->flags & BS_ACCENT) ? 255 : 70);
        text(380, y + 14, 2, "ACCENT");
        if (st->flags & BS_SLIDE) color_rec_red();
        else color(70, 70, 70);
        text(500, y + 14, 2, "SLIDE");
    }
}

static void draw_seq_page(void)
{
    draw_lane(0, 46, 170, 1);
    draw_lane(1, 220, 170, 1);
    draw_step_strip(392);
}

/* courbes de l'enveloppe du TB : amplitude (blanc) et filtre (gris) pour une note, avec la fin du pas et le release */
static void draw_envelope(int k, int x, int y, int w, int h)
{
    const voice_t *v = &V[k];
    const float spd = (float)step_len / (float)SR;
    float gate_t, att, rel, dec, sus = (float)v->sus / 127.0f, total, aa = 0.0f;
    int i;
    SDL_Point pa[300], pf[300];
    char buf[40];
    if (!is_acid(v) || w > 300)
        return;
    att = 0.0008f * powf(375.0f, (float)v->att / 127.0f);
    rel = 0.012f * powf(667.0f, (float)v->rel / 127.0f);
    dec = eget(k, BASS303_DECAY) >= 124 ? 1e9f : 0.12f * powf(12.0f, (float)eget(k, BASS303_DECAY) / 127.0f);
    gate_t = v->hold ? spd * 2.0f : (v->gatelen >= 126 ? spd : spd * (0.10f + 0.88f * (float)v->gatelen / 127.0f));
    total = gate_t + (rel * 3.0f > 0.25f ? rel * 3.0f : 0.25f);
    if (total < spd * 1.5f) total = spd * 1.5f;
    color(8, 8, 12);
    rect(x, y, w, h);
    color(60, 60, 70);
    frame(x, y, w, h);
    {
        int gx = x + (int)((gate_t / total) * (float)w);                 /* fin de la note */
        color(110, 110, 120);
        rect(gx, y + 2, 1, h - 4);
        text(x + 4, y + 3, 1, "ENVELOPE  WHITE : AMP   GREY : FILTER");
    }
    for (i = 0; i < w; i++) {
        float tt = total * (float)i / (float)w, e;
        if (tt <= gate_t) {
            aa = 1.0f - expf(-tt / att);
            e = sus + (1.0f - sus) * expf(-tt / dec);
        } else {
            float a0 = 1.0f - expf(-gate_t / att);
            aa = a0 * expf(-(tt - gate_t) / rel);
            e = (sus + (1.0f - sus) * expf(-gate_t / dec)) * expf(-(tt - gate_t) / rel);
        }
        pa[i].x = x + i;
        pa[i].y = y + h - 4 - (int)(aa * (float)(h - 20));
        pf[i].x = x + i;
        pf[i].y = y + h - 4 - (int)(e * (float)(h - 20));
    }
    color(110, 110, 120);
    SDL_RenderDrawLines(R, pf, w);
    color(255, 255, 255);
    SDL_RenderDrawLines(R, pa, w);
    snprintf(buf, sizeof buf, "%.1f S", total);
    color(130, 130, 145);
    text(x + w - text_w(1, buf) - 4, y + h - 11, 1, buf);
}

static void draw_synth_page(void)
{
    int k = sel_voice, rows[32], n = page_rows(rows), i, pitch, yy = 64;
    char buf[64];
    static const char *const FN[ACID_NKINDS] = {"DIODE", "MOOG 24", "SVF 12", "BAND"};
    color(255, 140, 0);
    rect(0, 46, 640, 14);
    color(0, 0, 0);
    snprintf(buf, sizeof buf, "TB%d  %s   %s", k + 1, page == PG_SOUND ? "SYNTH" : "GENERATOR", ENGS[V[k].eng_i].name);
    text(8, 49, 1, buf);
    pitch = 300 / (n ? n : 1);
    pitch = pitch > 16 ? 16 : pitch < 13 ? 13 : pitch;
    for (i = 0; i < n; i++, yy += pitch)
        draw_row(rows[i], 10, yy);
    /* a droite : oscilloscope + niveaux de filtre + pave du stick */
    draw_scope(k, 334, 64, 300, 132);
    {
        int cut = eff_par[k][0] >= 0 ? eff_par[k][0] : base_par[k][0], res = eff_par[k][1] >= 0 ? eff_par[k][1] : base_par[k][1];
        int px = 334, py = 204;
        color(8, 8, 12);
        rect(px, py, 84, 84);
        if (stick_held && rec_voice == k) color_rec_green();
        else color(255, 255, 255);
        frame(px, py, 84, 84);
        color(255, 255, 255);                                  /* plus de lignes en croix a 50 % : seul le point du stick */
        rect(px + 42 + shown[k][0] * 38 / 127 - 3, py + 42 + shown[k][1] * 38 / 127 - 3, 7, 7);
        color(150, 150, 165);
        text(px + 96, py + 4, 1, "STICK : FILTER");
        color(230, 230, 235);
        snprintf(buf, sizeof buf, "CUTOFF %d", cut);
        text(px + 96, py + 20, 2, buf);
        color(40, 40, 55);
        rect(px + 96, py + 38, 200, 6);
        color(255, 150, 30);
        rect(px + 96, py + 38, 200 * cut / 127, 6);
        snprintf(buf, sizeof buf, "RESO   %d", res);
        color(230, 230, 235);
        text(px + 96, py + 50, 2, buf);
        color(40, 40, 55);
        rect(px + 96, py + 68, 200, 6);
        color(255, 150, 30);
        rect(px + 96, py + 68, 200 * res / 127, 6);
        if (is_acid(&V[k])) {
            color(120, 120, 135);
            snprintf(buf, sizeof buf, "FILTER %s", FN[V[k].acid.kind]);
            text(px + 96, py + 78, 1, buf);
        }
    }
    draw_envelope(k, 334, 292, 300, 70);
    draw_lane(k, 368, 66, 0);                            /* apercu de la ligne du TB */
}

/* le flash : la fonction qui vient d'etre executee, en grand, dans le coin en bas a droite. Il clignote une fois
 * (blanc / noir), reste affiche, puis s'efface. */
static void draw_flash(void)
{
    Uint32 now = SDL_GetTicks(), age = now - flash_start, since = now - flash_t;
    int w, h = 38, x, y = 3, blink, lv = 255;
    if (!flash_a[0] || since > 1500)
        return;
    w = text_w(2, flash_a) + 20;
    if (flash_b[0] && text_w(1, flash_b) + 20 > w)
        w = text_w(1, flash_b) + 20;
    if (w < 100) w = 100;
    if (w > 330) w = 330;
    x = 282 - w / 2;                                     /* en haut, au centre de l'espace libre de la barre (entre le tempo et la batterie) */
    if (x < 4) x = 4;
    if (x + w > 636) x = 636 - w;
    blink = age < 140;                                   /* 0-70 ms : vert, 70-140 ms : rouge, puis blanc */
    if (since > 1100)
        lv = (int)(255 * (1500 - since) / 400);
    if (blink) {                                         /* le flash passe du vert au rouge, puis au blanc */
        if (age < 70) color_rec_green();
        else color_rec_red();
        rect(x, y, w, h);
        color(0, 0, 0);
        text(x + 10, y + 4, 2, flash_a);
        if (flash_b[0])
            text(x + 10, y + 24, 1, flash_b);
    } else {
        color(lv, lv, lv);
        rect(x, y, w, h);
        color(0, 0, 0);
        text(x + 10, y + 4, 2, flash_a);
        color(60, 60, 60);
        if (flash_b[0])
            text(x + 10, y + 24, 1, flash_b);
    }
}

static void draw(void)
{
    char buf[64];
    (void)buf;
    color(10, 10, 14);
    SDL_RenderClear(R);
    draw_header();
    draw_rec_badge();
    if (page == PG_SEQ)
        draw_seq_page();
    else
        draw_synth_page();
    if (r2_down && !menu_open)
        draw_patch_panel();
    if (menu_open)
        draw_menu();
    draw_modifiers();
    color(130, 130, 145);
    if (page == PG_SEQ)
        text(8, 469, 1, "L/R STEP  U/D TB  A STEP  A+U/D NOTE  B ACCENT  B+U/D OCT  R2 SLIDE  SELECT+L/R SHIFT TB  A+B HOLD");
    else
        text(8, 469, 1, "U/D SETTING  L/R VALUE  SELECT SEQUENCER  L1/R1 PAGE  Y NEW  X MUT  M MUTE  R2 PATCHES");
    draw_flash();
    draw_batt_overlay(SDL_GetTicks());
    SDL_RenderPresent(R);
}

/* ------------------------------------------------------------------ entrees */

/* SDL nomme les boutons de face a la maniere Xbox (A bas, B droite, X gauche, Y haut) ; la console porte les
 * etiquettes Nintendo (A droite, B bas, X haut, Y gauche) : on echange A<->B et X<->Y. */
static int phys_button(int b)
{
    switch (b) {
    case SDL_CONTROLLER_BUTTON_A: return SDL_CONTROLLER_BUTTON_B;
    case SDL_CONTROLLER_BUTTON_B: return SDL_CONTROLLER_BUTTON_A;
    case SDL_CONTROLLER_BUTTON_X: return SDL_CONTROLLER_BUTTON_Y;
    case SDL_CONTROLLER_BUTTON_Y: return SDL_CONTROLLER_BUTTON_X;
    default: return b;
    }
}

static void page_button(int k)                           /* L1 (TB1) / R1 (TB2) : SON -> GENERATEUR -> SEQUENCEUR */
{
    if (sel_voice != k || page == PG_SEQ) {
        sel_voice = k;
        page = PG_SOUND;
    } else if (page == PG_SOUND) {
        page = PG_GEN;
    } else {
        page = PG_SEQ;
    }
    if (page != PG_SEQ) {
        int rows[32], n = page_rows(rows);
        sel_row = n ? rows[0] : 0;
    }
    {
        char b[24];
        snprintf(b, sizeof b, "%s", page == PG_SEQ ? "MAIN PAGE" : ENGS[V[sel_voice].eng_i].name);
        flash(page_name(), b);
    }
}

/* direction : dx, dy valent -1, 0 ou 1 (dy = -1 : haut) */
static void dpad(int dx, int dy, int fast)
{
    int k = sel_voice;
    if (menu_open) {
        if (dy) {
            menu_row = (menu_row + MN_N + dy) % MN_N;
            menu_flash();
        }
        if (dx)
            menu_change(dx, fast);
        return;
    }
    if (r2_down) {                                       /* panneau des patchs */
        if (dx) {
            patch_cur[k] = (patch_cur[k] + NPATCH + dx) % NPATCH;
            patch_load(k, patch_cur[k]);
            r2_used = 1;
        }
        return;
    }
    if (page == PG_SEQ && dx && pad && SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_BACK)) {     /* SELECT maintenu + gauche/droite : decale la sequence */
        rotate_pattern(k, dx);                           /* le TB selectionne seulement */
        return;
    }
    if (page == PG_SEQ) {
        if (dx) {
            const bstep_t *st;
            char a[24], b[32], nb[8];
            cursor[k] = (cursor[k] + V[k].part.len + dx) % V[k].part.len;
            st = &V[k].part.step[cursor[k]];
            snprintf(a, sizeof a, "STEP %02d", cursor[k] + 1);
            if (bstep_gate(st) == G_REST) snprintf(b, sizeof b, "TB%d  EMPTY", k + 1);
            else {
                note_label(nb, st->note + V[k].part.transpose - 24);
                snprintf(b, sizeof b, "TB%d  %s %s", k + 1, nb, bstep_gate(st) == G_TIE ? "TIE" : "NOTE");
            }
            flash(a, b);
        }
        if (dy) {
            if (a_down) { edit_note(-dy, 0); a_used = 1; }          /* A + haut/bas : note */
            else if (b_down) { edit_note(-dy, 1); b_used = 1; }     /* B + haut/bas : octave */
            else {                                                  /* sinon : choix de la voie */
                char a[16];
                sel_voice = dy < 0 ? 0 : 1;
                snprintf(a, sizeof a, "TB%d", sel_voice + 1);
                flash(a, ENGS[V[sel_voice].eng_i].name);
            }
        }
    } else {
        if (dy) {
            int rows[32], n = page_rows(rows), i, cur = 0;
            for (i = 0; i < n; i++)
                if (rows[i] == sel_row)
                    cur = i;
            cur = (cur + n + dy) % n;
            sel_row = rows[cur];
            flash_row(sel_row);
        }
        if (dx) {
            change_row(sel_row, dx, fast);
            flash_row(sel_row);
        }
    }
}

static void press(int b)
{
    int k = sel_voice;
    switch (b) {
    case SDL_CONTROLLER_BUTTON_START:
        if (pad && SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_BACK))
            break;                                       /* geste "quitter" : ne pas lancer la lecture */
        do_play();
        break;
    case SDL_CONTROLLER_BUTTON_BACK:                     /* SELECT : retour au sequenceur */
        menu_open = 0;
        page = PG_SEQ;
        flash("SEQUENCER", "MAIN PAGE");
        break;
    case SDL_CONTROLLER_BUTTON_Y: do_new(k); break;
    case SDL_CONTROLLER_BUTTON_X: do_mutate(k); break;
    case SDL_CONTROLLER_BUTTON_GUIDE: do_mute(k); break;                 /* le bouton M, au centre */
    case SDL_CONTROLLER_BUTTON_A:
        a_down = 1;
        a_used = 0;
        if (b_down && page == PG_SEQ && !menu_open) {                /* A + B ensemble : son continu (HOLD) */
            hold_set(k, !V[k].hold);
            a_used = 1;
            b_used = 1;
        }
        else if (menu_open) { menu_change(1, 0); a_used = 1; }
        else if (r2_down) { patch_load(k, patch_cur[k]); a_used = 1; r2_used = 1; }
        else if (page != PG_SEQ) {
            if (sel_row == ROW_PATCH) patch_load(k, patch_cur[k]);
            else if (sel_row == ROW_RAND) randomize(rand_scope);
            a_used = 1;
        }
        break;
    case SDL_CONTROLLER_BUTTON_B:
        b_down = 1;
        b_used = 0;
        if (a_down && page == PG_SEQ && !menu_open) {                /* B + A ensemble : son continu (HOLD) */
            hold_set(k, !V[k].hold);
            a_used = 1;
            b_used = 1;
        }
        else if (menu_open) { menu_open = 0; b_used = 1; }
        else if (r2_down) { patch_save(k, patch_cur[k]); b_used = 1; r2_used = 1; }
        else if (page != PG_SEQ) {
            if (sel_row == ROW_PATCH) patch_save(k, patch_cur[k]);
            b_used = 1;
        }
        break;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
        if (btn_down(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) randomize(rand_scope);      /* L1 + R1 */
        else if (!menu_open) page_button(0);
        break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
        if (btn_down(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) randomize(rand_scope);
        else if (!menu_open) page_button(1);
        break;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: dpad(0, -1, 0); break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: dpad(0, 1, 0); break;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: dpad(-1, 0, 0); break;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: dpad(1, 0, 0); break;
    default: break;
    }
}

static void release(int b)
{
    if (b == SDL_CONTROLLER_BUTTON_A) {
        a_down = 0;
        if (!a_used && page == PG_SEQ && !menu_open && !r2_down)
            edit_gate();                                 /* appui court sur A : vide -> note -> tie */
    } else if (b == SDL_CONTROLLER_BUTTON_B) {
        b_down = 0;
        if (!b_used && page == PG_SEQ && !menu_open && !r2_down)
            edit_flag(BS_ACCENT);                        /* appui court sur B : accent */
    }
}

int main(int argc, char **argv)
{
    SDL_Window *win;
    SDL_AudioSpec want, have;
    int running = 1, i, windowed = 0, r2_prev = 0, l2_prev = 0;
    Uint32 quit_since = 0, rep_t = 0, splash_since = 0;
    int splash = !getenv("ACID_SHOT") || getenv("ACID_SPLASH");
    if (getenv("ACID_NOSPLASH")) splash = 0;                  /* essais : sans intro */
    const char *shot = getenv("ACID_SHOT");
    int frames = 0;
    setvbuf(stderr, NULL, _IOLBF, 0);
    for (i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--windowed"))
            windowed = 1;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    for (i = 0; i < SDL_NumJoysticks(); i++)
        if (SDL_IsGameController(i)) {
            pad = SDL_GameControllerOpen(i);
            if (pad) {
                fprintf(stderr, "gamepad: %s\n", SDL_GameControllerName(pad));
                break;
            }
        }
    if (!pad)
        fprintf(stderr, "no gamepad found (%d joystick(s))\n", SDL_NumJoysticks());
    win = SDL_CreateWindow("FENTANYL-o3", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, W, H,
                           windowed ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (!win) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    R = shot ? NULL : SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!R)
        R = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!R) {
        fprintf(stderr, "renderer: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_RenderSetLogicalSize(R, W, H);
    fonts_init();
    load_logo(&LOGO_HEAD, "logo_head.raw");
    load_logo(&LOGO_FULL, "logo_full.raw");
    load_logo(&LOGO_NAME_S, "logo_name_small.raw");
    load_logo(&LOGO_NAME_B, "logo_name_big.raw");
    SDL_ShowCursor(SDL_DISABLE);

    mi_init();
    patches_read();
    seed_ctr ^= (uint32_t)SDL_GetTicks() * 2246822519u;
    voice_init(0, next_seed());
    voice_init(1, next_seed());
    V[1].part.gen.density = 55;
    memset(V[0].part.step, 0, sizeof V[0].part.step);            /* le projet commence vide : aucune note, les deux lignes sont a ecrire (ou a generer avec Y) */
    memset(V[1].part.step, 0, sizeof V[1].part.step);
    if (getenv("ACID_DEMO")) {                                      /* essai / captures d'ecran : deux lignes generees au lieu d'un projet vide */
        tb3po_generate(&V[0].part);
        tb3po_generate(&V[1].part);
    }
    set_tempo(100);
    settings_load();
    if (getenv("ACID_OUT"))
        out_mode = atoi(getenv("ACID_OUT")) != 0;
    apply_out_mode();
    if (getenv("ACID_ENG")) {                                 /* essai : moteur impose aux deux voix */
        V[0].eng_i = V[1].eng_i = atoi(getenv("ACID_ENG")) % NENGS;
        engine_switch(0, 0);
        engine_switch(1, 0);
    }
    if (getenv("ACID_PAGE")) {                                /* essai : page de depart (0 seq, 1 son, 2 gen) */
        page = atoi(getenv("ACID_PAGE")) % 3;
        sel_voice = getenv("ACID_TB") ? atoi(getenv("ACID_TB")) & 1 : 0;
        if (page != PG_SEQ) {
            int rows[32], n = page_rows(rows);
            sel_row = n ? rows[0] : 0;
        }
    }
    if (getenv("ACID_MON")) mon_on = 1;
    if (getenv("ACID_MENU"))
        menu_open = 1;

    SDL_zero(want);
    want.freq = SR;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = getenv("ACID_BUF") ? atoi(getenv("ACID_BUF")) : 128;      /* petit tampon : moins de latence (2,9 ms a 128) */
    want.callback = audio_cb;
    adev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!adev) {
        fprintf(stderr, "audio: %s\n", SDL_GetError());
        return 1;
    }
    fprintf(stderr, "audio %d Hz, %d channels, buffer %d\n", have.freq, have.channels, have.samples);
    if (getenv("ACID_AUTOPLAY"))
        playing = 1;
    if (getenv("ACID_SELFTEST")) {                       /* test de sauvegarde / rappel des patchs */
        bpart_t before = V[0].part;
        int r, ok = 1, e0 = V[0].eng_i, c0 = eget(0, BASS303_DECAY);
        V[0].acid.sp[0] = 77;
        patch_save(0, 3);
        regen(0);
        V[0].eng_i = 6;
        eset(0, BASS303_DECAY, 5);
        V[0].acid.sp[0] = 11;
        patches_read();
        patch_load(0, 3);
        for (r = 0; r < NSTEPS; r++)
            if (memcmp(&before.step[r], &V[0].part.step[r], sizeof before.step[r]))
                ok = 0;
        fprintf(stderr, "patch self-test: lines %s, engine %s, decay %s, source %s, file %s\n", ok ? "OK" : "ERROR",
                V[0].eng_i == e0 ? "OK" : "ERROR", eget(0, BASS303_DECAY) == c0 ? "OK" : "ERROR",
                V[0].acid.sp[0] == 77 ? "OK" : "ERROR", access("patches.dat", F_OK) == 0 ? "OK" : "ERROR");
        return 0;
    }
    if (getenv("ACID_STICKMODE")) stick_mode = atoi(getenv("ACID_STICKMODE"));     /* essai : 0 HOLD, 1 SPRING, 2 SET */
    if (getenv("ACID_SUSTAIN")) V[0].sus = V[1].sus = atoi(getenv("ACID_SUSTAIN"));     /* essais */
    if (getenv("ACID_GATE")) V[0].gatelen = V[1].gatelen = atoi(getenv("ACID_GATE"));
    if (getenv("ACID_DECAY")) { eset(0, BASS303_DECAY, atoi(getenv("ACID_DECAY"))); eset(1, BASS303_DECAY, atoi(getenv("ACID_DECAY"))); }
    if (getenv("ACID_HOLD")) { V[0].hold = V[1].hold = 1; }
    midi_open();
    midi_thread_start();
    if (getenv("ACID_MIDI")) {                           /* essai : mode MIDI et source horloge impose */
        midi_mode = atoi(getenv("ACID_MIDI")) & 3;
        clock_src = (midi_mode & 1) ? 1 : 0;
    }
    if (getenv("ACID_CLICK"))
        click_on = 1;
    if (getenv("ACID_FLASH")) {                           /* essai : affiche un flash */
        char fa[40], *sep;
        snprintf(fa, sizeof fa, "%s", getenv("ACID_FLASH"));
        sep = strchr(fa, '|');
        if (sep) { *sep = 0; flash(fa, sep + 1); }
    }
    if (getenv("ACID_VACT"))
        vactrol_amt = atoi(getenv("ACID_VACT"));
    if (getenv("ACID_GLIDE"))
        glide_amt = atoi(getenv("ACID_GLIDE"));
    SDL_PauseAudioDevice(adev, 0);
    led_open();

    splash_since = SDL_GetTicks();
    if (getenv("ACID_MUTE")) V[atoi(getenv("ACID_MUTE")) & 1].mute = 1;           /* essai : TB coupe */
    while (running) {
        SDL_Event e;
        Uint32 now = SDL_GetTicks();
        while (SDL_PollEvent(&e)) {
            if (splash && (e.type == SDL_CONTROLLERBUTTONDOWN || e.type == SDL_KEYDOWN)) {
                splash = 0;
                splash_p = -1.0f;
                continue;
            }
            if (e.type == SDL_QUIT)
                running = 0;
            else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
                int pb = phys_button(e.cbutton.button);
                fprintf(stderr, "button %d (%s)\n", e.cbutton.button,
                        SDL_GameControllerGetStringForButton((SDL_GameControllerButton)e.cbutton.button));
                if (e.cbutton.button == SDL_CONTROLLER_BUTTON_LEFTSTICK) {
                    char b[16];
                    SDL_LockAudioDevice(adev);
                    stick_held = 1;
                    stick_moved = 0;
                    rec_voice = sel_voice;
                    rec_len[rec_voice] = 0;
                    SDL_UnlockAudioDevice(adev);
                    snprintf(b, sizeof b, "TB%d", sel_voice + 1);
                    flash("FILTER : REC", b);
                }
                press(pb);
                if (pb == SDL_CONTROLLER_BUTTON_DPAD_LEFT || pb == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ||
                    pb == SDL_CONTROLLER_BUTTON_DPAD_UP || pb == SDL_CONTROLLER_BUTTON_DPAD_DOWN)
                    rep_t = now + 350;
            } else if (e.type == SDL_CONTROLLERBUTTONUP) {
                release(phys_button(e.cbutton.button));
                if (e.cbutton.button == SDL_CONTROLLER_BUTTON_LEFTSTICK && stick_held && rec_voice >= 0) {
                    int rv = rec_voice;
                    SDL_LockAudioDevice(adev);
                    stick_held = 0;
                    rec_voice = -1;
                    if (!stick_moved) {                    /* simple clic : on efface */
                        mot_len[rv] = 0;
                        latched[rv] = 0;                   /* et on lache la position gardee */
                    } else if (rec_len[rv] >= 20) {        /* mouvement : il remplace l'ancien et boucle */
                        latched[rv] = 0;                   /* la boucle enregistree reprend la main */
                        memcpy(mot[rv], rec[rv], (size_t)rec_len[rv] * sizeof rec[rv][0]);
                        mot_len[rv] = rec_len[rv];
                        mot_pos[rv] = 0;
                    }
                    SDL_UnlockAudioDevice(adev);
                    {
                        char b[24];
                        snprintf(b, sizeof b, "TB%d", rv + 1);
                        if (!stick_moved) {
                            led_flash_until = now + 450;
                            flash("FILTER ERASED", b);
                        } else {
                            char d[24];
                            snprintf(d, sizeof d, "TB%d  %d.%d S", rv + 1, mot_len[rv] / MOT_HZ, mot_len[rv] % MOT_HZ / 10);
                            flash("FILTER RECORDED", d);
                        }
                    }
                }
            } else if (e.type == SDL_JOYBUTTONDOWN) {
                fprintf(stderr, "raw joystick: button %d\n", e.jbutton.button);
            } else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                switch (e.key.keysym.sym) {
                case SDLK_ESCAPE: running = 0; break;
                case SDLK_SPACE: press(SDL_CONTROLLER_BUTTON_START); break;
                case SDLK_g: press(SDL_CONTROLLER_BUTTON_Y); break;
                case SDLK_m: press(SDL_CONTROLLER_BUTTON_X); break;
                case SDLK_a: press(SDL_CONTROLLER_BUTTON_A); break;
                case SDLK_b: press(SDL_CONTROLLER_BUTTON_B); break;
                case SDLK_TAB: press(SDL_CONTROLLER_BUTTON_BACK); break;
                case SDLK_1: press(SDL_CONTROLLER_BUTTON_LEFTSHOULDER); break;
                case SDLK_2: press(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER); break;
                case SDLK_l: menu_open = !menu_open; break;
                case SDLK_UP: press(SDL_CONTROLLER_BUTTON_DPAD_UP); break;
                case SDLK_DOWN: press(SDL_CONTROLLER_BUTTON_DPAD_DOWN); break;
                case SDLK_LEFT: press(SDL_CONTROLLER_BUTTON_DPAD_LEFT); break;
                case SDLK_RIGHT: press(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); break;
                default: break;
                }
            } else if (e.type == SDL_KEYUP) {
                if (e.key.keysym.sym == SDLK_a) release(SDL_CONTROLLER_BUTTON_A);
                else if (e.key.keysym.sym == SDLK_b) release(SDL_CONTROLLER_BUTTON_B);
            }
        }
        if (getenv("ACID_RECTEST")) {                          /* essai : clic maintenu a 1,2 s, relache a 2,8 s (le stick est encore pousse, il revient a 3 s) */
            static int dn = 0, up = 0;
            const Uint32 tt = now - splash_since;
            SDL_Event ev;
            memset(&ev, 0, sizeof ev);
            ev.cbutton.button = SDL_CONTROLLER_BUTTON_LEFTSTICK;
            if (!dn && tt > 1200) { dn = 1; ev.type = SDL_CONTROLLERBUTTONDOWN; SDL_PushEvent(&ev); }
            if (!up && tt > 2800) { up = 1; ev.type = SDL_CONTROLLERBUTTONUP; SDL_PushEvent(&ev); }
            if (stick_held && stk[1] != 0) stick_moved = 1;
        }
        if (getenv("ACID_STICKTEST")) {                       /* essai : le stick monte a fond de 1,5 s a 3 s */
            Uint32 tt = now - splash_since;
            stk[0] = 0;
            stk[1] = (tt > 1500 && tt < 3000) ? -127 : 0;
            stkf[0] = 0.0f;
            stkf[1] = (float)stk[1];
        }
        if (pad) {
            int l = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
            int r = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
            int u = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_UP);
            int d = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN);
            int l2 = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000;
            int r2 = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000;
            {                                                       /* stick : pleine resolution, zone morte retiree (la valeur part de zero au bord de la zone : plus de saut) */
                int ax;
                for (ax = 0; ax < 2; ax++) {
                    float v = (float)SDL_GameControllerGetAxis(pad, ax == 0 ? SDL_CONTROLLER_AXIS_LEFTX : SDL_CONTROLLER_AXIS_LEFTY) / 258.0f, m = fabsf(v);
                    m = m <= (float)DEAD ? 0.0f : (m - (float)DEAD) * 127.0f / (127.0f - (float)DEAD);
                    v = v < 0.0f ? -m : m;
                    stkf[ax] = v > 127.0f ? 127.0f : v < -127.0f ? -127.0f : v;
                    stk[ax] = (int)(stkf[ax] + (stkf[ax] < 0.0f ? -0.5f : 0.5f));
                }
            }
            if (stick_held && (stk[0] != 0 || stk[1] != 0))
                stick_moved = 1;
            l2_down = l2;
            if (l2 && !l2_prev) {                              /* L2 : ouvre / ferme le menu */
                menu_open = !menu_open;
                if (menu_open)
                    menu_row = 0;
                flash("MENU", menu_open ? "OPEN  (L2 : CLOSE)" : "CLOSED");
            }
            l2_prev = l2;
            if (r2 && !r2_prev) {
                char b[32];
                r2_down = 1;
                r2_used = 0;
                snprintf(b, sizeof b, "TB%d  PATCH %d %s", sel_voice + 1, patch_cur[sel_voice] + 1, patches[sel_voice][patch_cur[sel_voice]].valid ? "SAVED" : "EMPTY");
                flash("PATCHES", b);
            } else if (!r2 && r2_prev) {
                r2_down = 0;
                if (!r2_used && page == PG_SEQ && !menu_open)
                    edit_flag(BS_SLIDE);                       /* appui court sur R2 : slide */
            }
            r2_prev = r2;
            if (((l | r) || (u | d)) && now > rep_t) {         /* maintien des directions : repetition */
                int dx = r - l, dy = d - u;
                if (page == PG_SEQ && !a_down && !b_down && !r2_down && !menu_open)
                    dy = 0;                                    /* pas de repetition du changement de voie */
                if (dx || dy)
                    dpad(dx, dy, 1);
                rep_t = now + (page == PG_SEQ ? 110 : 70);
            }
            if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_BACK) &&
                SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_START)) {
                if (!quit_since)
                    quit_since = now;
                else if (now - quit_since > 1500)
                    running = 0;
            } else {
                quit_since = 0;
            }
        }
        if (preview_voice >= 0 && now > preview_off) {
            SDL_LockAudioDevice(adev);
            voice_off(&V[preview_voice]);
            SDL_UnlockAudioDevice(adev);
            preview_voice = -1;
        }
        midi_pump(now);
        led_update(now);
        if (splash && now - splash_since < SPLASH_MS) {
            draw_splash(now, splash_since);
            if (shot && ++frames == 20) {
                SDL_Surface *sf = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
                SDL_RenderReadPixels(R, NULL, SDL_PIXELFORMAT_ARGB8888, sf->pixels, sf->pitch);
                SDL_SaveBMP(sf, shot);
                SDL_FreeSurface(sf);
                running = 0;
            }
            SDL_Delay(8);
            continue;
        }
        splash = 0;
        splash_p = -1.0f;
        if (getenv("ACID_PRESSTEST")) {                   /* essai : CUTOFF / RESO par les reglages de la liste */
            static int fr = 0;
            fr++;
            if (fr == 10) { page = PG_SOUND; sel_row = BASS303_CUTOFF; fprintf(stderr, "before base=%d,%d applied=%d,%d\n", base_par[0][0], base_par[0][1], applied[0][0], applied[0][1]); { int i; for (i = 0; i < 10; i++) dpad(1, 0, 0); sel_row = BASS303_RESO; for (i = 0; i < 10; i++) dpad(-1, 0, 0); } }
            if (fr == 120) { fprintf(stderr, "after  base=%d,%d applied=%d,%d shown=%d,%d\n", base_par[0][0], base_par[0][1], applied[0][0], applied[0][1], eget(0, BASS303_CUTOFF), eget(0, BASS303_RESO)); running = 0; }
        }
        draw();
        if (shot && ++frames == 20) {                 /* capture d'ecran pour les tests (ACID_SHOT=fichier.bmp) */
            SDL_Surface *sf = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(R, NULL, SDL_PIXELFORMAT_ARGB8888, sf->pixels, sf->pitch);
            SDL_SaveBMP(sf, shot);
            SDL_FreeSurface(sf);
            running = 0;
        }
        SDL_Delay(8);
    }
    led_off();
    midi_run = 0;
    pthread_join(midi_th, NULL);
    SDL_CloseAudioDevice(adev);
    SDL_Quit();
    return 0;
}
