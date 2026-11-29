// kleur.h: what the sources of the pack `kleur` share.
//
// Kleur is one effect with four modules in a row, as in the plug-in: colour, motion, space, wear. The
// unit's four knobs are the four modules' amounts (knob A of the plug-in), and those are the effect's four values:
// the unit keeps them, and its LFOs move them. What a module has besides (which of its five types it is, whether it
// is on, and its second value, knob B of the plug-in) is the pack's own: kept with each sound and with the master
// through level 7, and held here in two words a place, which the page writes and the sound work reads.

#ifndef KLEUR_H
#define KLEUR_H

#include "vp.h"
#include "vp_tables.h"

enum { KLEUR_MODULES = 4, KLEUR_TYPES = 5 };
enum { KLEUR_COLOUR = 0, KLEUR_MOTION = 1, KLEUR_SPACE = 2, KLEUR_WEAR = 3 };

// The working memory of a place: the chain's own few words, then each module's, one behind the other.
enum {
    KLEUR_HEAD = 1024,
    KLEUR_COLOUR_BYTES = KLEUR_HEAD,
    KLEUR_MOTION_LINE = 1 << 14,                                   // 0.37 s a side
    KLEUR_MOTION_BYTES = KLEUR_HEAD + 2 * 4 * KLEUR_MOTION_LINE,
    KLEUR_SPACE_LINE = 1 << 16,                                  // 1.49 s a side: the echoes
    KLEUR_SPACE_CAP = 1 << 18,                                   // 5.9 s of stereo in 16 bits: scatter and reverse
    KLEUR_SPACE_BYTES = KLEUR_HEAD * 2 + 2 * 4 * KLEUR_SPACE_LINE + 4 * VP_PL_WORDS + 4 * KLEUR_SPACE_CAP,
    KLEUR_WEAR_LINE = 1 << 16,
    KLEUR_WEAR_BYTES = KLEUR_HEAD + 2 * 4 * KLEUR_WEAR_LINE,
    KLEUR_CHAIN_HEAD = 1024,
    KLEUR_BYTES = KLEUR_CHAIN_HEAD + KLEUR_COLOUR_BYTES + KLEUR_MOTION_BYTES + KLEUR_SPACE_BYTES + KLEUR_WEAR_BYTES,
};

// A place's settings. `types` has four bits a module: its type, 1 to 5, and 8 when the module is on. `tones` has
// seven bits a module: its second value, 0 to 100. A word of 0 means nothing was set yet: the starting values.
// Places 0 to 7 are the synth's sounds, 8 to 15 the drum's, 16 the master; 17 stands for a place inside another pack.
enum { KLEUR_PLACES = 18, KLEUR_ON = 8,
       KLEUR_TYPES_START = (1 | KLEUR_ON) | (3 << 4) | ((2 | KLEUR_ON) << 8) | (3 << 12),      // drive and tape on; phaser and warble ready
       KLEUR_TONES_START = 50 | (50 << 7) | (50 << 14) | (50 << 21) };
extern volatile u32 kleur_types[KLEUR_PLACES], kleur_tones[KLEUR_PLACES];
static inline u32 kleur_place(u32 place) { return place < 17u ? place : 17u; }

// The four modules, each as an effect of its own would be called: values {type, A, B, mix}.
extern "C" void kleur_colour_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_colour_process");
extern "C" void kleur_motion_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_motion_process");
extern "C" void kleur_space_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_space_process");
extern "C" void kleur_wear_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_wear_process");

// The pack's card, written by tools/pack_build.py from recipe.json.
extern "C" const Op1fCard op1f_card_kleur OP1F_NAMED("op1f_card_kleur");

#endif
