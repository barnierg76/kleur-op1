// Kleur for the OP-1 Field: the effect itself. Four modules in a row, each on or off: colour, motion,
// space, wear, as in BARNIR's plug-in Kleur. A module that is off costs nothing.
//
// The four values the unit hands over are the modules' amounts. Which type each module is, whether it is on and its
// second value come from the place's two words of settings (kleur.h), which the page keeps.
//
// Nothing switches at once. A module that comes on fades in over a few blocks, one that goes off fades out, and one
// that gets another type fades out, changes, and fades in again: a switch in the middle of a sound would be a click.

#include "kleur.h"

enum { FULL = 32767, STEP = FULL / 6 + 1 };               // a fade takes six blocks, 9 ms

struct Chain {
    u32 running;                // a bit a module that ran in the last block: one that starts, starts afresh
    u32 warming;                // a bit a module that started and is still fading in: its input fades in with it
    u32 type[KLEUR_MODULES];    // the type each module runs now
    s32 level[KLEUR_MODULES];   // how far each module is faded in, 0 to FULL
    s32 dry[2][VP_FRAMES];      // what went into a module that is fading
    // the level: what goes in and what comes out, and the trim that keeps the second from passing the first
    s32 in_level, out_level;    // the mean size of a frame, Q23: up at once, down over seconds
    s32 trim;                   // what the output is turned down by, Q15
};
static_assert(sizeof(Chain) <= KLEUR_CHAIN_HEAD, "the chain's own words");

enum { QUIET = 26000 };                                   // a mean size of -50 dB: below it nothing is measured

// The mean size of a block's frames, both sides, Q23. Every other frame is looked at: the level it feeds moves over
// tenths of a second, and half the frames say the same for half the work.
static s32 level_of(const int* left, const int* right, u32 frames) {
    u32 sum = 0;
    for (u32 i = 0; i < frames; i += 2) sum += (u32)(vp_abs(left[i] >> 8) + vp_abs(right[i] >> 8)) >> 1;
    return (s32)(sum >> 5);
}
// A level that follows: up in 0.2 s, down over three seconds. Slow enough up that it is the sound's body that is
// measured and not its loudest moment: a sound that was squashed flat has no such moments, and would be let through
// louder than it went in.
static inline void follow(s32* level, s32 now) {
    s32 d = now - *level;
    *level += d > 0 ? (d + 127) >> 7 : -(*level >> 11);
}

extern "C" void kleur_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_process");
extern "C" void kleur_process(const Op1fEffectBlock* now) {
    typedef void (*Module)(const Op1fEffectBlock*);
    static const Module MODULE[KLEUR_MODULES] = { kleur_colour_process, kleur_motion_process, kleur_space_process, kleur_wear_process };
    static const u32 AT[KLEUR_MODULES] = {
        KLEUR_CHAIN_HEAD,
        KLEUR_CHAIN_HEAD + KLEUR_COLOUR_BYTES,
        KLEUR_CHAIN_HEAD + KLEUR_COLOUR_BYTES + KLEUR_MOTION_BYTES,
        KLEUR_CHAIN_HEAD + KLEUR_COLOUR_BYTES + KLEUR_MOTION_BYTES + KLEUR_SPACE_BYTES,
    };
    if (now->bytes < (u32)VP_BLOCK_LEVEL_8 || now->state == 0) return;
    Chain* chain = (Chain*)now->state;
    if (now->fresh) {
        chain->running = chain->warming = 0;
        for (u32 m = 0; m < (u32)KLEUR_MODULES; ++m) chain->level[m] = 0;
        chain->in_level = chain->out_level = 0;
        chain->trim = FULL;
    }
    u32 frames = now->frames > (u32)VP_FRAMES ? (u32)VP_FRAMES : now->frames;
    u32 place = kleur_place(now->place);
    u32 types = kleur_types[place], tones = kleur_tones[place];
    if (types == 0) { types = (u32)KLEUR_TYPES_START; tones = (u32)KLEUR_TONES_START; }
    s32 in_now = level_of(now->left, now->right, frames);
    u32 ran = 0;
    for (u32 m = 0; m < (u32)KLEUR_MODULES; ++m) {
        u32 bits = (types >> (4u * m)) & 15u, bit = 1u << m;
        u32 wanted = (u32)vp_clamp((int)(bits & 7u), 1, KLEUR_TYPES);
        s32 from = chain->level[m];
        if (from == 0) chain->type[m] = wanted;           // silent: free to become another type
        s32 target = (bits & (u32)KLEUR_ON) && chain->type[m] == wanted ? FULL : 0;
        if (from == 0 && target == 0) { chain->running &= ~bit; continue; }
        s32 to = from + vp_clamp(target - from, -STEP, STEP);
        u32 fading = from != FULL || to != FULL;
        if (fading) for (u32 i = 0; i < frames; ++i) { chain->dry[0][i] = now->left[i]; chain->dry[1][i] = now->right[i]; }
        if (!(chain->running & bit)) chain->warming |= bit;
        if (to < from || !fading) chain->warming &= ~bit;
        if (chain->warming & bit) {                       // a line that starts recording in the middle of a wave would click when it is read
            s32 step = (to - from) >> 6;
            for (int c = 0; c < 2; ++c) {
                int* side = c ? now->right : now->left;
                s32 level = from;
                for (u32 i = 0; i < frames; ++i) { level += step; side[i] = vp_mq15(side[i], vp_clamp(level, 0, FULL)); }
            }
        }

        int values[4];
        values[0] = (int)chain->type[m];
        values[1] = now->values[m];
        values[2] = (int)((tones >> (7u * m)) & 127u);
        values[3] = 100;
        Op1fEffectBlock one;
        one.bytes = now->bytes;
        one.place = now->place;
        one.frames = now->frames;
        one.left = now->left;
        one.right = now->right;
        one.values = values;
        one.on = now->on;
        one.fresh = (chain->running & bit) ? 0u : 1u;
        one.period = now->period;
        one.playing = now->playing;
        one.state = (char*)now->state + AT[m];
        MODULE[m](&one);
        chain->running |= bit;
        ran = 1;

        if (fading) {                                     // from what went in to what came out, as far as the module is in
            s32 step = (to - from) >> 6;
            for (int c = 0; c < 2; ++c) {
                int* side = c ? now->right : now->left;
                const s32* dry = chain->dry[c];
                s32 level = from;
                for (u32 i = 0; i < frames; ++i) {
                    level += step;
                    s32 d = vp_in(dry[i]);
                    side[i] = vp_out(d + vp_mq15(vp_in(side[i]) - d, vp_clamp(level, 0, FULL)));
                }
            }
        }
        chain->level[m] = to;
        if (to == 0) chain->running &= ~bit;
    }
    if (!ran) {                                           // nothing on: the sound as it came
        chain->in_level = chain->out_level = 0;
        if (chain->trim == FULL) return;
        // the last module has just gone: the trim it needed lets go over a few blocks, not at once
        s32 open = chain->trim + vp_clamp(FULL - chain->trim, 0, FULL / 16 + 1);
        s32 step = (open - chain->trim) >> 6;
        for (int c = 0; c < 2; ++c) {
            int* side = c ? now->right : now->left;
            s32 trim = chain->trim;
            for (u32 i = 0; i < frames; ++i) { trim += step; side[i] = vp_mq15(side[i], vp_clamp(trim, 0, FULL)); }
        }
        chain->trim = open;
        return;
    }

    // The level. Drive, fuzz, a phaser or an echo on top of a sound make it louder, and on the unit there is no room
    // above full scale for that: whatever follows the effect is driven harder. So the output is turned down, slowly,
    // by as much as it came out louder than the sound went in, and never turned up. Both levels rise at once and fall
    // over seconds, so that a tail ringing on after the sound has stopped is not taken for loudness and ducked; with
    // next to nothing coming in, the trim stays where it was.
    follow(&chain->in_level, in_now);
    follow(&chain->out_level, level_of(now->left, now->right, frames));
    s32 trim_to = chain->trim;
    if (chain->in_level > QUIET) {
        s32 wanted = FULL;
        if (chain->out_level > chain->in_level) wanted = (s32)vp_udiv((u32)chain->in_level << 7, (u32)chain->out_level >> 8);
        wanted = vp_clamp(wanted, FULL / 8, FULL);
        trim_to += (wanted - trim_to + (wanted > trim_to ? 63 : 0)) >> 6;        // a time constant of 64 blocks, 93 ms
    }
    if (chain->trim != FULL || trim_to != FULL) {
        // both ends lie between an eighth and the whole, and 64 steps never pass the far end by more than 63: no clamp
        s32 step = (trim_to - chain->trim) >> 6;
        for (int c = 0; c < 2; ++c) {
            int* side = c ? now->right : now->left;
            s32 trim = chain->trim;
            for (u32 i = 0; i < frames; ++i) { trim += step; side[i] = vp_mq15(side[i], trim); }
        }
    }
    chain->trim = trim_to;
}
