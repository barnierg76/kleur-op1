// Kleur for the OP-1 Field: the module colour, the first of the four in the chain (kleur_chain.cpp calls it).
// Five effects: drive, glow, fuzz, sing and bloom. The chain hands over the effect, its amount (A in the plug-in)
// and its tone (B). The arithmetic follows the plug-in's module Colour, turned into fixed point (vp.h says why and
// how). Everything the module remembers stands in its part of the place's working memory.

#include "vp.h"
#include "kleur_tables.h"
#include "kleur.h"

enum { DRIVE = 1, GLOW, FUZZ, SING, BLOOM, TYPES = BLOOM };

struct Colour {
    VpKnobs k;
    s32 lp[2], hp[2];
    VpDc dc[2];
    s32 comp[2], fast[2], slow[2];
    VpSvf svf[2];
    s32 fb[2];
    s32 gr;                 // glow: de versterking van het vorige blok, Q15
    s32 bloom;              // bloom: 0 tot 2^30
    s32 fb_amt;             // sing: de terugkoppeling van het vorige blok, Q15
    s32 was[2][3];          // drive: de versterkingen aan het eind van het vorige blok, per kant; 0 voor nog geen
    s32 lift;              // glow: hetzelfde voor zijn versterking
};
static_assert(sizeof(Colour) <= KLEUR_COLOUR_BYTES, "het werkgeheugen van kleur colour");

static void begin(Colour* s) {
    for (int c = 0; c < 2; ++c) {
        s->lp[c] = s->hp[c] = 0;
        s->dc[c].x1 = s->dc[c].y1 = 0;
        s->comp[c] = s->fast[c] = s->slow[c] = 0;
        s->svf[c].ic1 = s->svf[c].ic2 = 0;
        s->fb[c] = 0;
    }
    for (int c = 0; c < 2; ++c) s->was[c][0] = s->was[c][1] = s->was[c][2] = 0;
    s->lift = 0;
    s->gr = 32767;
    s->bloom = 0;
    s->fb_amt = 0;
}

// Buizenachtige drive: twee zachte trappen, niveau gecorrigeerd, toonfilter.
static void drive(Colour* s, int* side, int c, u32 frames, s32 a, s32 b, s32 a_q8, s32 mix) {
    // de drie versterkingen lopen binnen het blok van hun vorige waarde naar hun nieuwe: een draai maakt geen trapjes
    u32 g_to = 2048u + (u32)vp_mq15(18 * 2048, a);                      // 1 + 18 A
    s32 g2_to = 8192 + vp_mq15(12288, a);                               // 1 + 1.5 A, Q13
    s32 comp_to = vp_tab(KA_DRIVE_COMP, (u32)a_q8);                     // Q14
    s32* was = s->was[c];
    if (was[0] <= 0) { was[0] = (s32)g_to; was[1] = g2_to; was[2] = comp_to; }
    VpGainRamp g;
    vp_gain_ramp_set(&g, (u32)was[0], g_to);
    s32 g2 = was[1], g2_step = (g2_to - g2) >> 6, comp = was[2], comp_step = (comp_to - comp) >> 6;
    was[0] = (s32)g_to; was[1] = g2_to; was[2] = comp_to;
    s32 tone = vp_lpc(vp_map(b, KA_TONE_LO, KA_TONE_HI));
    s32 lp = s->lp[c];
    VpDc dc = s->dc[c];
    for (u32 i = 0; i < frames; ++i) {
        s32 x = vp_in(side[i]);
        g2 += g2_step;
        comp += comp_step;
        s32 y = vp_tanh(vp_gain_ramp(x, &g));
        y = vp_tanh((s32)((u32)vp_mq15(y, g2) << 2));
        y = (s32)((u32)vp_mq15(y, comp) << 1);
        y = vp_lp(&lp, y, tone);
        y = vp_dc(&dc, y);
        side[i] = vp_mixed(x, y, mix);
    }
    s->lp[c] = lp;
    s->dc[c] = dc;
}

// Voorversterker: zachte compressie, een beetje verzadiging, presence.
static void glow(Colour* s, int* left, int* right, u32 frames, s32 a, s32 b, s32 mix) {
    s32 thresh = (s32)(0.25 * VP_ONE) - vp_mq15((s32)(0.15 * VP_ONE), a);
    // de omhullende aan het eind van het vorige blok bepaalt de versterking van dit blok: 0.45 + 0.55 x drempel / omhullende
    s32 env = vp_max(s->comp[0], s->comp[1]);
    s32 target = 32767;
    if (env > thresh) target = 14746 + vp_mq15(18022, vp_min((s32)vp_udiv((u32)thresh << 4, (u32)env >> 11), 32767));   // the rounding can pass 1 by a hair
    s32 gr = s->gr, gr_step = (target - gr) >> 6;
    s32 gain_to = 8192 + vp_mq15(7373, a);                              // 1 + 0.9 A, Q13
    if (s->lift <= 0) s->lift = gain_to;
    s32 gain_step = (gain_to - s->lift) >> 6;
    s32 sheen = vp_mq15(5898, a);                                       // 0.18 A, Q15
    s32 tone = vp_lpc(vp_map(b, KA_TONE_LO, KA_TONE_HI));
    s32 presence = 13107 + vp_mq15(19661, b);                           // 0.4 + 0.6 B, Q15
    int* sides[2] = { left, right };
    for (int c = 0; c < 2; ++c) {
        int* side = sides[c];
        s32 lp = s->lp[c], e = s->comp[c], g = gr, gain = s->lift;
        for (u32 i = 0; i < frames; ++i) {
            s32 x = vp_in(side[i]);
            vp_env(&e, x, 7, 12);                                       // ongeveer 3 ms op, 93 ms af
            g += gr_step;
            gain += gain_step;
            s32 y = (s32)((u32)vp_mq15(vp_mq15(x, g), gain) << 2);
            y += vp_mq15(vp_tanh(3 * y), sheen);
            s32 low = vp_lp(&lp, y, tone);
            side[i] = vp_mixed(x, low + vp_mq15(y - low, presence), mix);
        }
        s->lp[c] = lp;
        s->comp[c] = e;
    }
    s->gr = gr + (gr_step << 6);
    s->lift = gain_to;
}

// Vintage fuzz: asymmetrisch, met bias en toon.
static void fuzz(Colour* s, int* side, int c, u32 frames, s32 a, s32 b, s32 a_q8, s32 mix) {
    VpGain g;
    vp_gain_set(&g, 4u * 2048u + (u32)vp_mq15(90 * 2048, a));          // 4 + 90 A
    s32 bias = vp_mq15((s32)(0.12 * VP_ONE), a);
    s32 tanh_bias = vp_tab(KA_FUZZ_TB, (u32)a_q8);
    s32 comp = vp_tab(KA_FUZZ_COMP, (u32)a_q8);                         // Q14
    s32 tone = vp_lpc(vp_map(b, KA_TONE_LO, KA_TONE_HI));
    s32 lp = s->lp[c], hp = s->hp[c];
    VpDc dc = s->dc[c];
    for (u32 i = 0; i < frames; ++i) {
        s32 x = vp_in(side[i]);
        s32 t = x - (vp_lp(&hp, x, KA_HP_A) >> 1);                      // het laag strakker voor de clip
        s32 y = vp_tanh(vp_gain(t + bias, &g)) - tanh_bias;
        y = vp_clamp(y + (y >> 3) + (y >> 4) + (y >> 6), -VP_ONE, VP_ONE);      // x 1.2, begrensd
        y = (s32)((u32)vp_mq15(y, comp) << 1);
        y = vp_lp(&lp, y, tone);
        y = vp_dc(&dc, y);
        side[i] = vp_mixed(x, y, mix);
    }
    s->lp[c] = lp;
    s->hp[c] = hp;
    s->dc[c] = dc;
}

// Resonant filter met fuzz en terugkoppeling: aangehouden, synth-achtig gehuil. De terugkoppeling volgt de
// omhullende van wat binnenkomt; pas boven A = 0.8 gaat het vanzelf door.
static void sing(Colour* s, int* side, int c, u32 frames, s32 a, s32 a_q8, s32 b_q8, s32 mix) {
    VpSvfCoef coef;
    vp_svf_set(&coef, vp_tab(KA_SING_G, (u32)b_q8), vp_tab(KA_SING_K, (u32)a_q8));
    VpGain g;
    vp_gain_set(&g, 4u * (2u * 2048u + (u32)vp_mq15(30 * 2048, a)));    // (2 + 30 A) x 4: het filter rekent op een kwart
    s32 drone = vp_clamp((a - 26214) * 5, 0, 32767);                   // (A - 0.8) x 5
    s32 amount = vp_mq15(27853, a);                                    // 0.85 A
    VpSvf f = s->svf[c];
    VpDc dc = s->dc[c];
    s32 e = s->fast[c], fb = s->fb[c];
    for (u32 i = 0; i < frames; ++i) {
        s32 x = vp_in(side[i]);
        s32 env = vp_env(&e, x, 5, 10);                                 // ongeveer 1 ms op, 23 ms af
        s32 gate = vp_clamp(env >> 12, 0, 1310) * 25;                   // omhullende x 25, tot 1, Q15
        s32 open = drone + vp_mq15(gate, 32767 - drone);
        s32 lp, bp, hp;
        vp_svf(&f, &coef, (x >> 2) + (vp_mq15(vp_mq15(fb, amount), open) >> 2), &lp, &bp, &hp);
        fb = vp_tanh(vp_gain(bp, &g));
        s32 y = vp_dc(&dc, fb - (fb >> 2));                             // x 0.75
        side[i] = vp_mixed(x, y, mix);
    }
    s->svf[c] = f;
    s->dc[c] = dc;
    s->fast[c] = e;
    s->fb[c] = fb;
}

// Volumezwellen: een nieuwe aanslag zet het volume op nul, daarna komt het in de stijgtijd van A terug.
static void bloom(Colour* s, int* left, int* right, u32 frames, s32 b, s32 a_q8, s32 mix) {
    s32 sens = 28672 - vp_mq15(15565, b);                               // 3.5 - 1.9 B, Q13
    s32 inc = vp_tab(KA_BLOOM_INC, (u32)a_q8) >> 6;                     // per frame, Q30
    s32 fl = s->fast[0], fr = s->fast[1], sl = s->slow[0], sr = s->slow[1];
    s32 gain = s->bloom;
    for (u32 i = 0; i < frames; ++i) {
        s32 l = vp_in(left[i]), r = vp_in(right[i]);
        s32 fast = vp_max(vp_env(&fl, l, 5, 10), vp_env(&fr, r, 5, 10));
        s32 slow = vp_max(vp_env(&sl, l, 11, 14), vp_env(&sr, r, 11, 14));       // ongeveer 46 ms op, 370 ms af
        if (fast > (s32)(0.01 * VP_ONE) && gain > (s32)(0.6 * (1 << 30)) && fast > (s32)((u32)vp_mq15(slow, sens) << 2)) gain = 0;
        gain += inc;
        if (gain > (1 << 30)) gain = 1 << 30;
        s32 g = gain >> 15;                                             // Q15
        s32 shaped = (((g * g) >> 15) * (98304 - 2 * g)) >> 15;         // g^2 (3 - 2 g)
        if (shaped > 32767) shaped = 32767;
        left[i] = vp_mixed(l, vp_mq15(l, shaped), mix);
        right[i] = vp_mixed(r, vp_mq15(r, shaped), mix);
    }
    s->fast[0] = fl; s->fast[1] = fr; s->slow[0] = sl; s->slow[1] = sr;
    s->bloom = gain;
}

extern "C" void kleur_colour_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_colour_process");
extern "C" void kleur_colour_process(const Op1fEffectBlock* now) {
    if (now->bytes < (u32)VP_BLOCK_LEVEL_8 || now->state == 0) return;
    Colour* s = (Colour*)now->state;
    if (vp_knobs(&s->k, now->values, now->fresh, TYPES)) begin(s);
    u32 frames = now->frames > (u32)VP_FRAMES ? (u32)VP_FRAMES : now->frames;
    s32 a = vp_q15(s->k.a), b = vp_q15(s->k.b), mix = 32767;
    switch (s->k.type) {
        case DRIVE:
            drive(s, now->left, 0, frames, a, b, s->k.a, mix);
            drive(s, now->right, 1, frames, a, b, s->k.a, mix);
            break;
        case GLOW:
            glow(s, now->left, now->right, frames, a, b, mix);
            break;
        case FUZZ:
            fuzz(s, now->left, 0, frames, a, b, s->k.a, mix);
            fuzz(s, now->right, 1, frames, a, b, s->k.a, mix);
            break;
        case SING:
            sing(s, now->left, 0, frames, a, s->k.a, s->k.b, mix);
            sing(s, now->right, 1, frames, a, s->k.a, s->k.b, mix);
            break;
        default:
            bloom(s, now->left, now->right, frames, b, s->k.a, mix);
            break;
    }
}
