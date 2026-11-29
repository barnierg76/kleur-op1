// Kleur for the OP-1 Field: the module motion, the second of the four in the chain (kleur_chain.cpp calls it).
// Five effects: double, vibrato, phaser, tremolo and shift. The chain hands over the effect, its amount (A in the
// plug-in: a speed, a time or an interval) and its tone (B: the depth). The arithmetic follows the plug-in's module
// Motion. What moves slowly (an LFO, the wow) is worked out once a block of 64 frames and drawn straight through
// the block.

#include "vp.h"
#include "kleur_tables.h"
#include "kleur.h"

enum { DOUBLE = 1, VIBRATO, PHASER, TREMOLO, SHIFT, TYPES = SHIFT };
enum { LINE = KLEUR_MOTION_LINE, MASK = LINE - 1, STAGES = 6, WINDOW_BITS = 24 };   // het venster van shift: 4096 frames in 4096sten

struct Motion {
    VpKnobs k;
    VpLine line[2];
    VpWalk walk[2];
    u32 phase;              // de LFO
    s32 was[2];             // per kant wat het vorige blok als laatste had: een vertraging, een coefficient of een versterking
    s32 ap[2][STAGES];
    s32 fb[2];
    u32 shift_phase;        // pitch: de plek in het venster, 4096sten van een frame
    s32 shift_step;         // pitch: 1 - verhouding, Q12, glijdend
};
static_assert(sizeof(Motion) <= KLEUR_HEAD, "de kop van kleur motion");

static void begin(Motion* s) {
    for (int c = 0; c < 2; ++c) {
        s->line[c].w = s->line[c].filled = 0;
        s->walk[c].value = s->walk[c].target = s->walk[c].count = 0;
        s->walk[c].rng.s = 0x51u + (u32)c * 7919u;
        s->was[c] = 0;
        for (int i = 0; i < STAGES; ++i) s->ap[c][i] = 0;
        s->fb[c] = 0;
    }
    s->phase = 0;
    s->shift_phase = 0;
    s->shift_step = 0;
}

static inline s32* line_of(Motion* s, int c) { return (s32*)((char*)s + KLEUR_HEAD) + c * LINE; }

// Een kant door een vertraging die van `from` naar `to` schuift (4096sten van een frame): `dry` maal het frame plus
// `wet` maal de tap.
static void tapped(Motion* s, int* side, int c, u32 frames, s32 from, s32 to, s32 dry, s32 wet, s32 mix, u32 fine) {
    s32* buf = line_of(s, c);
    VpLine line = s->line[c];
    s32 d = from, step = (to - from) >> 6;
    for (u32 i = 0; i < frames; ++i) {
        s32 x = vp_in(side[i]);
        vp_line_write(buf, MASK, &line, x);
        d += step;
        s32 tap = fine ? vp_line_read_h(buf, MASK, &line, (u32)d) : vp_line_read(buf, MASK, &line, (u32)d);
        side[i] = vp_mixed(x, vp_mq15(x, dry) + vp_mq15(tap, wet), mix);
    }
    vp_line_done(&line, frames, LINE);
    s->line[c] = line;
    s->was[c] = to;
}

// Dubbelen: korte, licht ontstemde taps, van strak dubbel tot slap-back.
static void doubling(Motion* s, int* left, int* right, u32 frames, s32 a, s32 b, u32 fresh, s32 mix) {
    s32 base = vp_map(a, BE_DBL_LO, BE_DBL_HI);
    s32 wet = vp_mq15(22938, b);                                        // 0.7 B
    for (int c = 0; c < 2; ++c) {
        s32 t = c ? vp_mq15(base, 30474) : base;                        // rechts 0.93 keer zo ver
        s32 to = t + vp_mq15(vp_mq15(t, 1311), vp_walk(&s->walk[c], BE_WARBLE_INTERVAL, frames));   // x (1 + 0.04 wow)
        tapped(s, c ? right : left, c, frames, fresh ? to : s->was[c], to, 32767, wet, mix, 0);
    }
}

// Vibrato: de toonhoogte golft; bij veel diepte komt er de wankel van band bij.
static void vibrato(Motion* s, int* left, int* right, u32 frames, s32 a, s32 b, u32 fresh, s32 mix) {
    s->phase += (u32)vp_map(a, BE_VIB_LO, BE_VIB_HI);
    s32 depth = vp_mq15(BE_VIB_DEPTH, b);
    s32 warble = vp_clamp((b - 21299) * 3 - vp_mq15(b - 21299, 6554), 0, 32767);     // (B - 0.65) x 2.8
    for (int c = 0; c < 2; ++c) {
        s32 lfo = vp_sin(s->phase + (c ? 300647711u : 0u)) >> 12;       // rechts 0.07 omloop verder; Q15
        s32 w = vp_mq15(vp_mq15(depth, vp_walk(&s->walk[c], BE_WARBLE_INTERVAL, frames)), warble);
        s32 to = BE_VIB_CENTRE + vp_mq15(depth, vp_clamp(lfo, -32767, 32767)) + w + vp_mq15(w, 6554);   // wankel x 1.2
        if (to < (2 << 12)) to = 2 << 12;
        tapped(s, c ? right : left, c, frames, fresh ? to : s->was[c], to, 0, 32767, mix, 1);
    }
}

// Phaser: zes allpass-trappen met terugkoppeling.
static void phaser(Motion* s, int* left, int* right, u32 frames, s32 b, s32 a_q8, u32 fresh, s32 mix) {
    s->phase += vp_tabu(BE_PH_INC, (u32)a_q8);
    s32 back = vp_mq15(18022, b);                                       // 0.55 B
    s32 depth = 16384 + (b >> 1);                                       // 0.5 + 0.5 B
    for (int c = 0; c < 2; ++c) {
        int* side = c ? right : left;
        s32 lfo = vp_sin(s->phase + (c ? 0x40000000u : 0u));            // rechts een kwart omloop verder
        s32 to = vp_tab(BE_PH_A, (u32)vp_clamp((lfo + VP_ONE) >> 14, 0, 64 << 8));
        s32 coef = fresh ? to : s->was[c], step = (to - coef) >> 6;
        s32 fb = s->fb[c];
        s32* z = s->ap[c];
        for (u32 i = 0; i < frames; ++i) {
            s32 x = vp_in(side[i]);
            coef += step;
            s32 y = x + vp_mq15(fb, back);
            for (int st = 0; st < STAGES; ++st) {
                s32 out = z[st] - vp_mq15(y, coef);
                z[st] = y + vp_mq15(out, coef);
                y = out;
            }
            fb = vp_sat27(y);
            s32 wet = x + vp_mq15(fb, depth);
            side[i] = vp_mixed(x, vp_mq15(wet, 22938), mix);            // x 0.7
        }
        s->fb[c] = fb;
        s->was[c] = to;
    }
}

// Tremolo: van sinus tot blokgolf, links en rechts een fractie uit elkaar.
static void tremolo(Motion* s, int* left, int* right, u32 frames, s32 a, s32 b, u32 fresh, s32 mix) {
    s->phase += (u32)vp_map(vp_mq15(a, a), BE_TR_LO, BE_TR_HI);
    s32 d = b - 18022;
    s32 morph = vp_clamp(2 * d + vp_mq15(d, 6554), 0, 32767);           // (B - 0.55) x 2.2
    s32 depth = vp_min(b + (b >> 1), 32767);                            // 1.5 B
    VpGain drive;
    vp_gain_set(&drive, 2048u + (u32)vp_mq15(14 * 2048, morph));        // 1 + 14 morph
    s32 norm = vp_tab(BE_TR_NORM, (u32)vp_mq15(25600, morph));          // Q14
    for (int c = 0; c < 2; ++c) {
        int* side = c ? right : left;
        s32 v = vp_sin(s->phase + (c ? 515396076u : 0u));               // rechts 0.12 omloop verder
        if (morph > 327) v = (s32)((u32)vp_mq15(vp_tanh(vp_gain(v, &drive)), norm) << 1);
        s32 to = 32767 - vp_mq15(depth, vp_clamp((VP_ONE - v) >> 13, 0, 32767));   // 1 - diepte x (1 - lfo) / 2
        s32 gain = fresh ? to : s->was[c], step = (to - gain) >> 6;
        for (u32 i = 0; i < frames; ++i) {
            s32 x = vp_in(side[i]);
            gain += step;
            side[i] = vp_mixed(x, vp_mq15(x, gain), mix);
        }
        s->was[c] = to;
    }
}

// A tap's window: half a sine over the window's length, Q15.
static inline s32 window(u32 phase) { return vp_min(vp_sin(phase << 7) >> 12, 32767); }

// Toonhoogte: een octaaf omhoog of omlaag in negen stappen, glijdend, met twee kruisende taps over een venster.
static void shift(Motion* s, int* left, int* right, u32 frames, s32 a, s32 b, s32 mix) {
    s32 target = BE_SHIFT_STEP[vp_clamp((a * 9) >> 15, 0, 8)];
    s->shift_step += vp_clamp(target - s->shift_step, -99, 99);         // 0.06 s voor een hele verhouding
    u32 phase = s->shift_phase;
    const u32 wrap = (1u << WINDOW_BITS) - 1u, half = 1u << (WINDOW_BITS - 1);
    // Each tap's window is half a sine over its way through the line, and the sine costs more than everything else
    // in the frame. Over one block a window moves by a sixty-fourth of its length at most, so it is worked out at the
    // block's first and last frame and drawn straight between them. Only in a block where a tap jumps back to the
    // start (its window is 0 there) is it worked out frame by frame: one block in a hundred or so.
    u32 first = (phase + (u32)s->shift_step) & wrap, last = (phase + frames * (u32)s->shift_step) & wrap;
    u32 first2 = (first + half) & wrap, last2 = (last + half) & wrap;
    u32 smooth = frames == (u32)VP_FRAMES && (s->shift_step >= 0 ? last >= first && last2 >= first2 : last <= first && last2 <= first2);
    s32 from1 = window(first), from2 = window(first2);
    s32 step1 = (window(last) - from1) >> 6, step2 = (window(last2) - from2) >> 6;
    from1 -= step1;                                                     // the loop steps before it reads: the first frame has its own window
    from2 -= step2;
    for (int c = 0; c < 2; ++c) {
        int* side = c ? right : left;
        s32* buf = line_of(s, c);
        VpLine line = s->line[c];
        phase = s->shift_phase;
        if (smooth) {                                                   // the windows drawn straight through the block
            s32 w1 = from1, w2 = from2;
            for (u32 i = 0; i < frames; ++i) {
                s32 x = vp_in(side[i]);
                vp_line_write(buf, MASK, &line, x);
                phase = (phase + (u32)s->shift_step) & wrap;
                w1 += step1;
                w2 += step2;
                s32 one = vp_mq15(vp_line_read_h(buf, MASK, &line, phase), w1);
                s32 two = vp_mq15(vp_line_read_h(buf, MASK, &line, (phase + half) & wrap), w2);
                side[i] = vp_mixed(x, x + vp_mq15(one + two - x, b), mix);
            }
        } else for (u32 i = 0; i < frames; ++i) {                       // a tap jumps in this block: its window frame by frame
            s32 x = vp_in(side[i]);
            vp_line_write(buf, MASK, &line, x);
            phase = (phase + (u32)s->shift_step) & wrap;
            u32 other = (phase + half) & wrap;
            s32 one = vp_mq15(vp_line_read_h(buf, MASK, &line, phase), window(phase));
            s32 two = vp_mq15(vp_line_read_h(buf, MASK, &line, other), window(other));
            side[i] = vp_mixed(x, x + vp_mq15(one + two - x, b), mix);
        }
        vp_line_done(&line, frames, LINE);
        s->line[c] = line;
    }
    s->shift_phase = phase;
}

extern "C" void kleur_motion_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_motion_process");
extern "C" void kleur_motion_process(const Op1fEffectBlock* now) {
    if (now->bytes < (u32)VP_BLOCK_LEVEL_8 || now->state == 0) return;
    Motion* s = (Motion*)now->state;
    u32 fresh = vp_knobs(&s->k, now->values, now->fresh, TYPES);
    if (fresh) begin(s);
    u32 frames = now->frames > (u32)VP_FRAMES ? (u32)VP_FRAMES : now->frames;
    s32 a = vp_q15(s->k.a), b = vp_q15(s->k.b), mix = 32767;
    switch (s->k.type) {
        case DOUBLE: doubling(s, now->left, now->right, frames, a, b, fresh, mix); break;
        case VIBRATO: vibrato(s, now->left, now->right, frames, a, b, fresh, mix); break;
        case PHASER:  phaser(s, now->left, now->right, frames, b, s->k.a, fresh, mix); break;
        case TREMOLO: tremolo(s, now->left, now->right, frames, a, b, fresh, mix); break;
        default:      shift(s, now->left, now->right, frames, a, b, mix); break;
    }
}
