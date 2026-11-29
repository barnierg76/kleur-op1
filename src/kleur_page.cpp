// Kleur for the OP-1 Field: the page (T3 on a sound, or T3 on the mixer for the master), the keys and knobs it
// takes, and the settings it keeps with each sound.
//
// Four columns, one above each knob, one for each module: colour, motion, space, wear.
//   turn a knob            the module's amount (the unit does this itself: it is the effect's own value, so the
//                          LFOs can move it and the unit keeps it)
//   click a knob           the module on or off
//   shift and click        the module's next type, and on
//   shift and turn         the module's second value, `tone` on the page (knob B of the plug-in)
// On, type and tone are the pack's own. They are kept with each synth and drum sound and with the master as two
// whole numbers, `kleur_types` and `kleur_tones` (level 7), and stand in two words a place for the sound work.
//
// Threads: `input` comes on the firmware's key thread and only counts; `shown` and `changed` only note; the frame
// function, on the display thread, does everything else.

#include "kleur.h"
#include "vp_page.h"

enum { FRAME_LEVEL_4 = 40, ASK = 0, MASTER = 16, FIRST_CLICK = 54, TEXT = 16 };

volatile u32 kleur_types[KLEUR_PLACES], kleur_tones[KLEUR_PLACES];

static const char MODULE[KLEUR_MODULES][10] = { "colour", "motion", "space", "wear" };
static const char TYPE[KLEUR_MODULES][KLEUR_TYPES][10] = {
    { "drive", "glow", "fuzz", "sing", "bloom" },
    { "double", "vibrato", "phaser", "tremolo", "shift" },
    { "bucket", "tape", "plate", "scatter", "reverse" },
    { "filter", "press", "warble", "fault", "static" },
};
static const char KEY_TYPES[] = "kleur_types", KEY_TONES[] = "kleur_tones";
static const char LOG_FILE[] = "op1f/kleur.cpp";

// ---------------------------------------------------------------- what the other threads leave for the frame

static volatile u32 shown_where, shown_how;
static volatile u32 clicks[KLEUR_MODULES], shift_clicks[KLEUR_MODULES];
static volatile s32 turned[KLEUR_MODULES];
static volatile u32 to_load;                              // a bit a place whose kept values are to be read

static struct {
    u32 started;
    u32 clicks[KLEUR_MODULES], shift_clicks[KLEUR_MODULES];
    s32 turned[KLEUR_MODULES];
    u32 to_keep;                                          // a bit a place whose values are to be written
    u32 said;
} page;

extern "C" void kleur_shown(unsigned where, unsigned how) OP1F_NAMED("kleur_shown");
extern "C" void kleur_shown(unsigned where, unsigned how) {
    shown_where = where;
    shown_how = how;
}

extern "C" void kleur_changed(unsigned where, unsigned which, unsigned how) OP1F_NAMED("kleur_changed");
extern "C" void kleur_changed(unsigned where, unsigned which, unsigned how) {
    if (how == (unsigned)OP1F_KEPT_SAVED) return;
    u32 place = where == (unsigned)OP1F_KEEP_SYNTH ? which : where == (unsigned)OP1F_KEEP_DRUM ? 8u + which : where == (unsigned)OP1F_KEEP_MASTER ? (u32)MASTER : 99u;
    if (place <= (u32)MASTER) to_load |= 1u << place;
}

extern "C" int kleur_input(const Op1fInput* event) OP1F_NAMED("kleur_input");
extern "C" int kleur_input(const Op1fInput* event) {
    if (!event->mine || !(shown_how & (u32)OP1F_SHOWN_UP)) return 0;
    if (event->what == (unsigned)OP1F_TURN) {
        if (!event->shift || event->key >= (unsigned)KLEUR_MODULES) return 0;      // a plain turn is the unit's: the module's amount
        turned[event->key] += event->turn;
        return 1;
    }
    if (event->key < (unsigned)FIRST_CLICK || event->key >= (unsigned)(FIRST_CLICK + KLEUR_MODULES)) return 0;
    u32 knob = event->key - (unsigned)FIRST_CLICK;
    if (event->what == (unsigned)OP1F_DOWN) ++clicks[knob];
    else if (event->what == (unsigned)OP1F_DOWN_SHIFT) ++shift_clicks[knob];
    return 1;
}

// ---------------------------------------------------------------- the settings: kept, read, changed

static inline unsigned where_of(u32 place) { return place == (u32)MASTER ? (unsigned)OP1F_KEEP_MASTER : place >= 8u ? (unsigned)OP1F_KEEP_DRUM : (unsigned)OP1F_KEEP_SYNTH; }
static inline unsigned which_of(u32 place) { return place == (u32)MASTER ? 0u : place & 7u; }

// A word of types as it may stand: every module a type of 1 to 5.
static u32 types_in_order(u32 types) {
    for (u32 m = 0; m < (u32)KLEUR_MODULES; ++m) {
        u32 type = (types >> (4u * m)) & 7u;
        if (type < 1u || type > (u32)KLEUR_TYPES) return 0;
    }
    return (types >> 16) == 0;
}
static u32 tones_in_order(u32 tones) {
    for (u32 m = 0; m < (u32)KLEUR_MODULES; ++m) if (((tones >> (7u * m)) & 127u) > 100u) return 0;
    return (tones >> 28) == 0;
}

// A place's kept values read into its two words. Answers 0 when the base says not now: asked again at the next frame.
static u32 load(u32 place) {
    char text[TEXT];
    u32 types = (u32)KLEUR_TYPES_START, tones = (u32)KLEUR_TONES_START, got = 0;
    int answer = op1f_value_get(&op1f_card_kleur, where_of(place), which_of(place), KEY_TYPES, text, sizeof text);
    if (answer == OP1F_NOT_NOW) return 0;
    if (answer > 0 && vp_digits(text, &got) && types_in_order(got)) types = got;
    answer = op1f_value_get(&op1f_card_kleur, where_of(place), which_of(place), KEY_TONES, text, sizeof text);
    if (answer == OP1F_NOT_NOW) return 0;
    if (answer > 0 && vp_digits(text, &got) && tones_in_order(got)) tones = got;
    kleur_types[place] = types;
    kleur_tones[place] = tones;
    return 1;
}

static u32 keep(u32 place) {
    char text[TEXT];
    vp_number(text, kleur_types[place]);
    int answer = op1f_value_set(&op1f_card_kleur, where_of(place), which_of(place), KEY_TYPES, text);
    if (answer == OP1F_NOT_NOW) return 0;
    if (answer == 0) {
        vp_number(text, kleur_tones[place]);
        answer = op1f_value_set(&op1f_card_kleur, where_of(place), which_of(place), KEY_TONES, text);
        if (answer == OP1F_NOT_NOW) return 0;
    }
    if (answer != 0 && page.said < 4u) { ++page.said; op1f_log(2, LOG_FILE, 1, "kleur: the settings of place %u were not kept: the base answered %d", place, answer); }
    return 1;
}

// What the owner did on the page since the last frame, done to the place whose page is up.
static void take_input(u32 place) {
    u32 types = kleur_types[place], tones = kleur_tones[place], before_types = types, before_tones = tones;
    if (types == 0) { types = (u32)KLEUR_TYPES_START; tones = (u32)KLEUR_TONES_START; }
    for (u32 m = 0; m < (u32)KLEUR_MODULES; ++m) {
        u32 shift = 4u * m, bits = (types >> shift) & 15u;
        u32 c = clicks[m], sc = shift_clicks[m];
        if ((c - page.clicks[m]) & 1u) bits ^= (u32)KLEUR_ON;                       // an even number of clicks changes nothing
        page.clicks[m] = c;
        for (u32 n = sc - page.shift_clicks[m]; n != 0u && n < 64u; --n) {
            u32 type = bits & 7u;
            bits = (type >= (u32)KLEUR_TYPES ? 1u : type + 1u) | (u32)KLEUR_ON;
        }
        page.shift_clicks[m] = sc;
        types = (types & ~(15u << shift)) | (bits << shift);
        s32 steps = (turned[m] - page.turned[m]) >> 10;                             // 1024 a step of the knob
        if (steps != 0) {
            page.turned[m] += steps << 10;
            s32 tone = vp_clamp((s32)((tones >> (7u * m)) & 127u) + 2 * steps, 0, 100);
            tones = (tones & ~(127u << (7u * m))) | ((u32)tone << (7u * m));
        }
    }
    if (types != before_types || tones != before_tones) {
        kleur_types[place] = types;
        kleur_tones[place] = tones;
        page.to_keep |= 1u << place;
    }
}

// Clicks and turns made while no page of ours could take them are forgotten.
static void forget_input() {
    for (u32 m = 0; m < (u32)KLEUR_MODULES; ++m) {
        page.clicks[m] = clicks[m];
        page.shift_clicks[m] = shift_clicks[m];
        page.turned[m] = turned[m];
    }
}

// ---------------------------------------------------------------- the picture

static void paint(void* canvas, u32 where, u32 how) {
    char number[TEXT];
    u32 place = kleur_place(where);
    u32 types = kleur_types[place], tones = kleur_tones[place];
    if (types == 0) { types = (u32)KLEUR_TYPES_START; tones = (u32)KLEUR_TONES_START; }

    op1f_paint_box(canvas, 0, 0, VP_SCREEN_W, VP_SCREEN_H, VP_PAPER);
    op1f_paint_text(canvas, 13, 9, "kleur", VP_PINK, 2);
    op1f_paint_text(canvas, 15, 10, "kleur", VP_AQUA, 2);
    op1f_paint_text(canvas, 14, 9, "kleur", VP_WHITE, 2);
    if (how & (u32)OP1F_SHOWN_OFF) op1f_paint_text(canvas, 84, 9, "off", VP_ORANGE, 2);

    for (u32 m = 0; m < (u32)KLEUR_MODULES; ++m) {
        int cx = VP_COLUMN_FIRST + (int)m * VP_COLUMN_PITCH;
        u32 bits = (types >> (4u * m)) & 15u, on = bits & (u32)KLEUR_ON;
        unsigned ink = on ? VP_INK[m] : (unsigned)VP_FAINT;
        int amount = 0;
        int heard = op1f_param_heard(&op1f_card_kleur, ASK, where, m, &amount) == 0;
        vp_ring(canvas, cx, 74, heard ? vp_part(amount, 20) : 0, ink, on != 0u);
        if (heard) vp_number(number, (u32)vp_clamp(amount, 0, 100)); else { number[0] = '-'; number[1] = 0; }
        vp_text(canvas, cx, 67, number, on ? (unsigned)VP_WHITE : (unsigned)VP_FAINT, 2);
        const char* type = TYPE[m][vp_clamp((int)(bits & 7u), 1, KLEUR_TYPES) - 1];
        if (on) vp_text_misreg(canvas, cx, 116, type, VP_WHITE, 2);
        else vp_text(canvas, cx, 116, type, VP_FAINT, 2);
        vp_dots(canvas, cx, 140, vp_part((int)((tones >> (7u * m)) & 127u), 10), ink);
        vp_text(canvas, cx, 152, MODULE[m], VP_DIM, 1);
        op1f_paint_box(canvas, cx - 20, 168, 40, 4, VP_KNOB[m]);
    }
    vp_text(canvas, VP_SCREEN_W / 2, 206, "click on/off   shift+click type   shift+turn tone", VP_FAINT, 1);
}

extern "C" void kleur_frame(const Op1fFrame* now) OP1F_NAMED("kleur_frame");
extern "C" void kleur_frame(const Op1fFrame* now) {
    if (now->bytes < (u32)FRAME_LEVEL_4) return;
    if (!page.started) {                                  // the first frame: every place's kept values are read
        page.started = 1;
        to_load |= (1u << (MASTER + 1)) - 1u;
        kleur_types[KLEUR_PLACES - 1] = (u32)KLEUR_TYPES_START;
        kleur_tones[KLEUR_PLACES - 1] = (u32)KLEUR_TONES_START;
    }
    for (u32 place = 0; place <= (u32)MASTER && to_load != 0u; ++place) {
        u32 bit = 1u << place;
        if ((to_load & bit) && load(place)) { to_load &= ~bit; page.to_keep &= ~bit; }
    }
    u32 how = shown_how, where = shown_where;
    u32 up = (how & (u32)OP1F_SHOWN_UP) && now->page == &op1f_card_kleur;
    if (up && where <= (u32)MASTER && !(to_load & (1u << where))) take_input(where);
    else forget_input();
    for (u32 place = 0; place <= (u32)MASTER && page.to_keep != 0u; ++place) {
        u32 bit = 1u << place;
        if ((page.to_keep & bit) && keep(place)) page.to_keep &= ~bit;
    }
    if (up && now->canvas != 0) paint(now->canvas, where, how);
}
