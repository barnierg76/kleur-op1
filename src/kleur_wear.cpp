// Kleur for the OP-1 Field: the module wear, the last of the four in the chain (kleur_chain.cpp calls it).
// Five effects: filter, press (a compressor that starts to overdrive), warble (a worn tape), fault (a motor that
// gives up) and static (interference on the line). The chain hands over the effect, its amount (A in the plug-in)
// and its tone (B). The arithmetic follows the plug-in's module Wear. What happens by chance (a dropout, a stutter)
// starts on a block boundary of 64 frames, within 1.5 ms.

#include "vp.h"
#include "kleur_tables.h"
#include "kleur.h"

enum { FILTER = 1, PRESS, WARBLE, FAULT, STATIC, TYPES = STATIC };
enum { LINE = KLEUR_WEAR_LINE, MASK = LINE - 1, HOLD = 53 };       // 53 frames: de zoem van 832 Hz van een vastgehouden frame

struct Wear {
    VpKnobs k;
    VpSvf svf[2];
    s32 comp[2], lp[2];
    VpLine line[2];
    VpWalk wow[2], flutter[2];
    VpRng rng;
    s32 gr;                     // press: de versterking van het vorige blok, Q15
    s32 was[2];                 // warble: de vertraging van het vorige blok
    s32 tilt[2];                // filter: de kanteling aan het eind van het vorige blok, per kant; -1 voor nog geen
    s32 was_in, was_makeup;     // press: de versterkingen aan het eind van het vorige blok; 0 voor nog geen
    s32 drop, drop_target;      // warble: het niveau onder een uitval, Q15
    // fault
    s32 state, count, len, phase, slice, repeats;
    s32 lag;                    // hoe ver de band achter is, in 4096sten van een frame
    // static
    s32 int_count, int_mode, int_len, int_phase, hold_at;
    s32 hold[2];
};
static_assert(sizeof(Wear) <= KLEUR_HEAD, "de kop van kleur wear");

static inline s32* line_of(Wear* s, int c) { return (s32*)((char*)s + KLEUR_HEAD) + c * LINE; }

static void begin(Wear* s) {
    for (int c = 0; c < 2; ++c) {
        s->svf[c].ic1 = s->svf[c].ic2 = 0;
        s->comp[c] = s->lp[c] = 0;
        s->line[c].w = s->line[c].filled = 0;
        s->wow[c].value = s->wow[c].target = s->wow[c].count = 0;
        s->wow[c].rng.s = 0x77u + (u32)c * 311u;
        s->flutter[c].value = s->flutter[c].target = s->flutter[c].count = 0;
        s->flutter[c].rng.s = 0x99u + (u32)c * 53u;
        s->was[c] = 0;
        s->hold[c] = 0;
    }
    s->tilt[0] = s->tilt[1] = -1;
    s->was_in = s->was_makeup = 0;
    s->rng.s = 0xBADC0DEu;
    s->gr = 32767;
    s->drop = s->drop_target = 32767;
    s->state = s->count = s->len = s->phase = s->repeats = s->lag = 0;
    s->slice = 2000;
    s->int_count = s->int_mode = s->int_len = s->int_phase = s->hold_at = 0;
}

// base x (lo + toeval x span), lo en span in Q15, samen hoogstens 2.
static inline s32 scattered(VpRng* rng, s32 base, s32 lo, s32 span) {
    return vp_mq15(base, lo) + vp_mq15(base, vp_mq15(span, vp_rnd15(rng)));
}

// Filter: B schuift van laagdoorlaat via een kantelgebied naar hoogdoorlaat; aan de randen komt er resonantie bij.
static void filter(Wear* s, int* side, int c, u32 frames, s32 a, s32 b, s32 mix) {
    s32 edge = vp_min(2 * vp_abs(b - 16384), 32767);
    u32 q = 2896u + (u32)vp_mq15(9011, edge);                           // 0.707 + 2.2 rand, Q12
    VpSvfCoef coef;
    vp_svf_set(&coef, vp_tang(vp_map(a, SL_FILT_LO, SL_FILT_HI)), (s32)vp_udiv(1u << 25, q));
    s32 tilt_to = vp_clamp((b - 13107) * 5, 0, 32767);                  // (B - 0.4) x 5
    if (s->tilt[c] < 0) s->tilt[c] = tilt_to;
    s32 tilt = s->tilt[c], tilt_step = (tilt_to - tilt) >> 6;           // de kanteling loopt binnen het blok mee
    s->tilt[c] = tilt_to;
    VpSvf f = s->svf[c];
    for (u32 i = 0; i < frames; ++i) {
        s32 x = vp_in(side[i]);
        s32 lp, bp, hp;
        vp_svf(&f, &coef, x, &lp, &bp, &hp);
        tilt += tilt_step;
        s32 t = vp_clamp(tilt, 0, 32767);
        // de plug-in telt in het hele kantelgebied 0.15 van het droge geluid erbij, wat aan de twee randen een sprong is;
        // hier loopt dat van niets aan de randen naar 0.15 in het midden
        s32 through = vp_mq15(4915, vp_min(2 * vp_min(t, 32767 - t), 32767));
        s32 y = lp + vp_mq15(hp - lp, t) + vp_mq15(x, through);
        side[i] = vp_mixed(x, y, mix);
    }
    s->svf[c] = f;
}

// Een hardhandige compressor die in overdrive kantelt.
static void press(Wear* s, int* left, int* right, u32 frames, s32 a, s32 b, s32 mix) {
    u32 in_to = 2048u + (u32)vp_mq15(7 * 2048, a);                      // 1 + 7 A
    const s32 thresh = (s32)(0.18 * VP_ONE);
    s32 env = vp_max(s->comp[0], s->comp[1]), target = 32767;
    if (env > thresh) target = vp_tab(SL_POW085, vp_udiv((u32)thresh << 4, (u32)env >> 11) >> 1);   // (drempel / omhullende)^0.85
    s32 gr = s->gr, gr_step = (target - gr) >> 6;
    s32 makeup_to = 8192 + vp_mq15(13107, a);                           // 1 + 1.6 A, Q13
    if (s->was_in <= 0) { s->was_in = (s32)in_to; s->was_makeup = makeup_to; }
    s32 makeup_step = (makeup_to - s->was_makeup) >> 6;
    for (int c = 0; c < 2; ++c) {
        int* side = c ? right : left;
        s32 e = s->comp[c], g = gr, makeup = s->was_makeup;
        VpGainRamp in;                                                  // de versterkingen lopen binnen het blok mee: een draai maakt geen trapjes
        vp_gain_ramp_set(&in, (u32)s->was_in, in_to);
        for (u32 i = 0; i < frames; ++i) {
            s32 x = vp_in(side[i]);
            makeup += makeup_step;
            s32 driven = vp_gain_ramp(x, &in);
            vp_env(&e, driven, 6, 12);                                  // ongeveer 1.5 ms op, 93 ms af
            g += gr_step;
            s32 y = (s32)((u32)vp_clamp(vp_mq15(vp_mq15(driven, g), makeup), -0x07ffffff, 0x07ffffff) << 2);   // tot 4.0
            s32 gritty = vp_tanh(y + vp_mq15(y, 26214));                // tanh(1.8 y)
            gritty -= gritty >> 2;                                      // x 0.75
            side[i] = vp_mixed(x, vp_mq15(vp_mq15(y, 18022), 32767 - b) + vp_mq15(gritty, b), mix);
        }
        s->comp[c] = e;
    }
    s->gr = gr + (gr_step << 6);
    s->was_in = (s32)in_to;
    s->was_makeup = makeup_to;
}

// Bandslijtage: wow en flutter, dof worden, uitvallers, een beetje verzadiging.
static void warble(Wear* s, int* left, int* right, u32 frames, s32 a, s32 b, u32 fresh, s32 mix) {
    s32 depth = vp_mq15(SL_CAS_DEPTH, vp_mq15(a, a));
    s32 tone = vp_lpc(vp_map(b, SL_CAS_LO, SL_CAS_HI));
    // Een uitval wordt waarschijnlijker naarmate de band verder versleten is: een per tien seconden op een verse
    // band, twee per seconde op een kapotte. Het niveau zakt in een paar milliseconden en komt langzaam terug.
    if (vp_rnd(&s->rng) < 623314u + (u32)vp_mq15(13712900, vp_mq15(b, b))) s->drop_target = 4915 + vp_mq15(13107, vp_rnd15(&s->rng));
    s->drop_target = vp_min(s->drop_target + SL_DROP_RISE, 32767);
    s32 drop_to = s->drop + vp_mq15(s->drop_target - s->drop, SL_DROP_COEF);
    s32 drop_step = (drop_to - s->drop) >> 6;
    for (int c = 0; c < 2; ++c) {
        int* side = c ? right : left;
        s32* buf = line_of(s, c);
        VpLine line = s->line[c];
        s32 wow = vp_mq15(vp_walk(&s->wow[c], SL_WOW_INTERVAL, frames), 26214);            // x 0.8
        s32 flutter = vp_mq15(vp_walk(&s->flutter[c], SL_FLUTTER_INTERVAL, frames), 9830); // x 0.3
        s32 to = SL_CAS_CENTRE + vp_mq15(depth, wow) + vp_mq15(depth, flutter);
        s32 d = fresh ? to : s->was[c], step = (to - d) >> 6, lp = s->lp[c], drop = s->drop;
        for (u32 i = 0; i < frames; ++i) {
            s32 x = vp_in(side[i]);
            vp_line_write(buf, MASK, &line, x);
            d += step;
            drop += drop_step;
            s32 w = vp_line_read(buf, MASK, &line, (u32)d);
            w = vp_mq15(vp_tanh(w + vp_mq15(w, 9830)), 27853);          // tanh(1.3 w) x 0.85
            side[i] = vp_mixed(x, vp_mq15(vp_lp(&lp, w, tone), drop), mix);
        }
        vp_line_done(&line, frames, LINE);
        s->line[c] = line;
        s->lp[c] = lp;
        s->was[c] = to;
    }
    s->drop = s->drop + (drop_step << 6);
}

// Een motor die het opgeeft: haperen, de band die stilvalt en weer op gang komt, de toonhoogte die even inzakt.
static void fault(Wear* s, int* left, int* right, u32 frames, s32 a, s32 b, s32 mix) {
    enum { RUNS = 0, STUTTER, STOP, SAG };
    if (s->state == RUNS) {
        s->count -= (s32)frames;
        if (s->count <= 0) {                                            // de volgende storing; A is hoe vaak er iets stukgaat
            s->count = scattered(&s->rng, 17640 + vp_mq15(114660, 32767 - a), 16384, 32767);     // (0.4 + 2.6 (1 - A)) s x (0.5 tot 1.5)
            s32 roll = vp_rnd15(&s->rng);
            s->state = roll < 13107 ? STUTTER : roll < 24576 ? STOP : SAG;
            s->phase = 0;
            s->repeats = 0;
            s->lag = 0;
            s->len = vp_max(scattered(&s->rng, 3528 + vp_mq15(16317, b), 19661, 26214), 64);     // (0.08 tot 0.45) s x (0.6 tot 1.4)
            s->slice = 1323 + vp_mq15(2646, b);                         // 0.03 tot 0.09 s
        }
    }
    s32 gain = 32767, lag_step = 0;
    if (s->state == STUTTER) {
        gain = 31130;                                                   // 0.95
    } else if (s->state == STOP || s->state == SAG) {
        s32 bow = vp_sin(vp_udiv((u32)s->phase << 15, (u32)s->len) << 16) >> 12;       // sin(pi x voortgang), Q15
        bow = vp_clamp(bow, 0, 32767);
        if (s->state == STOP) {
            s32 up = 32767 - bow;
            s32 speed = 1638 + vp_mq15(31130, (up * up) >> 15);         // 0.05 + 0.95 (1 - boog)^2
            lag_step = (32768 - speed) >> 3;
            gain = 13107 + vp_mq15(19661, speed);                       // 0.4 + 0.6 snelheid
        } else {
            lag_step = vp_mq15(bow, vp_mq15(11469, b)) >> 3;            // boog x 0.35 B
        }
    }
    for (int c = 0; c < 2; ++c) {
        int* side = c ? right : left;
        s32* buf = line_of(s, c);
        VpLine line = s->line[c];
        s32 lag = s->lag, at = s->phase, repeats = s->repeats, slice = s->slice;
        for (u32 i = 0; i < frames; ++i) {
            s32 x = vp_in(side[i]);
            vp_line_write(buf, MASK, &line, x);
            u32 d = 4u << 12;
            if (s->state == STUTTER) {                                  // steeds hetzelfde stukje opnieuw
                d += (u32)(slice + repeats) << 12;
                if (++at >= slice) { at = 0; repeats += slice; }
            } else {
                lag += lag_step;
                d += (u32)lag;
            }
            side[i] = vp_mixed(x, vp_mq15(vp_line_read(buf, MASK, &line, d), gain), mix);
        }
        vp_line_done(&line, frames, LINE);
        s->line[c] = line;
        if (c) { s->lag = lag; if (s->state == STUTTER) { s->phase = at; s->repeats = repeats; } }
    }
    if (s->state == STUTTER) {
        s->len -= (s32)frames;                                          // de plek in het stukje staat in `phase`; `len` telt af
        if (s->len <= 0) { s->state = RUNS; s->lag = 0; }
    } else if (s->state != RUNS) {
        s->phase += (s32)frames;
        if (s->phase >= s->len) { s->state = RUNS; s->lag = 0; }
    }
}

// Storing op de lijn: wegvallen, een zoemend vastgehouden frame, of een stoot grove stappen.
static void static_noise(Wear* s, int* left, int* right, u32 frames, s32 a, s32 b, s32 b_q8, s32 mix) {
    enum { DROPOUT = 1, BUZZ, CRUSH };
    s->int_count -= (s32)frames;
    if (s->int_count <= 0) {                                            // A is hoe dicht de storingen op elkaar zitten
        s->int_count = scattered(&s->rng, 2205 + vp_mq15(39690, 32767 - a), 13107, 32767);       // (0.05 + 0.9 (1 - A)) s x (0.4 tot 1.4)
        if (s->int_count < (s32)frames) s->int_count = (s32)frames;
        s32 roll = vp_rnd15(&s->rng);
        s->int_mode = roll < 11469 ? DROPOUT : roll < 22938 ? BUZZ : CRUSH;
        s->int_phase = 0;
        s->int_len = scattered(&s->rng, 662 + vp_mq15(6395, b), 16384, 32767);                   // (0.015 tot 0.16) s x (0.5 tot 1.5)
        s->hold_at = 0;
    }
    s32 steps = SL_STEPS[(u32)b_q8 >> 8], inv = SL_STEPS_INV[(u32)b_q8 >> 8];
    s32 phase = s->int_phase, len = s->int_len, hold_at = s->hold_at;
    s32 hold_l = s->hold[0], hold_r = s->hold[1];
    for (u32 i = 0; i < frames; ++i) {
        s32 l = vp_in(left[i]), r = vp_in(right[i]);
        s32 wl = l, wr = r;
        if (phase < len) {
            if (s->int_mode == DROPOUT) {
                wl = wr = 0;
            } else if (s->int_mode == BUZZ) {
                if (hold_at == 0) { hold_l = l; hold_r = r; }
                if (++hold_at >= HOLD) hold_at = 0;
                wl = vp_mq15(hold_l, 26214);                            // x 0.8
                wr = vp_mq15(hold_r, 26214);
            } else {                                                    // afgerond op `steps` stappen per kant
                wl = (((vp_sat27(l) >> 3) * steps + (1 << 23)) >> 24) * inv;
                wr = (((vp_sat27(r) >> 3) * steps + (1 << 23)) >> 24) * inv;
            }
            ++phase;
        }
        left[i] = vp_mixed(l, wl, mix);
        right[i] = vp_mixed(r, wr, mix);
    }
    s->int_phase = phase;
    s->hold_at = hold_at;
    s->hold[0] = hold_l;
    s->hold[1] = hold_r;
}

extern "C" void kleur_wear_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_wear_process");
extern "C" void kleur_wear_process(const Op1fEffectBlock* now) {
    if (now->bytes < (u32)VP_BLOCK_LEVEL_8 || now->state == 0) return;
    Wear* s = (Wear*)now->state;
    u32 fresh = vp_knobs(&s->k, now->values, now->fresh, TYPES);
    if (fresh) begin(s);
    u32 frames = now->frames > (u32)VP_FRAMES ? (u32)VP_FRAMES : now->frames;
    s32 a = vp_q15(s->k.a), b = vp_q15(s->k.b), mix = vp_q15(s->k.mix);
    switch (s->k.type) {
        case FILTER:
            filter(s, now->left, 0, frames, a, b, mix);
            filter(s, now->right, 1, frames, a, b, mix);
            break;
        case PRESS:   press(s, now->left, now->right, frames, a, b, mix); break;
        case WARBLE: warble(s, now->left, now->right, frames, a, b, fresh, mix); break;
        case FAULT:   fault(s, now->left, now->right, frames, a, b, mix); break;
        default:       static_noise(s, now->left, now->right, frames, a, b, s->k.b, mix); break;
    }
}
