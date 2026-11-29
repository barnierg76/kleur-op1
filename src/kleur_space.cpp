// Kleur for the OP-1 Field: the module space, the third of the four in the chain (kleur_chain.cpp calls it).
// Five effects: bucket (a bucket-brigade echo), tape (a tape echo), plate (a plate reverb), scatter (grains from
// the recent past) and reverse. The chain hands over the effect, its amount (A in the plug-in: the time) and its
// tone (B: mix and feedback together). The arithmetic follows the plug-in's module Space and its plate reverb.
//
// The times follow the unit's tempo, as the plug-in does with sync on: A picks one of six parts of the beat (1/4,
// 1/3, 1/2, 3/4, 1, 1.5), inside the limits of the effect. For plate, A is the length of the reverb.

#include "vp.h"
#include "vp_grain.h"
#include "vp_plate.h"
#include "kleur_tables.h"
#include "kleur.h"

enum { BUCKET = 1, TAPE, PLATE, SCATTER, REVERSE, TYPES = REVERSE };
enum { LINE = KLEUR_SPACE_LINE, MASK = LINE - 1, CAP = KLEUR_SPACE_CAP, CAP_MASK = CAP - 1, VOICES = 6 };

struct Space {
    VpKnobs k;
    VpLine line[2];
    s32 lp[2], hp[2];
    VpDc dc[2];
    VpWalk walk[2];
    u32 phase;                  // de LFO van bucket
    s32 time;                   // de vertraging nu, in 4096sten van een frame: schuift naar de gekozen tijd
    s32 was[2];
    VpPlate plate;              // de galm (vp_plate.h)
    // scatter en reverse
    VpCap cap;
    VpRng rng;
    u32 count;                  // scatter: frames sinds de laatste worp; reverse: de plek in het stuk
    u32 chunk;                  // reverse: de lengte van het stuk dat nu loopt
    VpVoice voice[VOICES];
    s32 acc[2][VP_FRAMES];
};
static_assert(sizeof(Space) <= 2 * KLEUR_HEAD, "de kop van kleur space");

static inline s32* line_of(Space* s, int c) { return (s32*)((char*)s + 2 * KLEUR_HEAD) + c * LINE; }
static inline s32* plate_of(Space* s) { return (s32*)((char*)s + 2 * KLEUR_HEAD) + 2 * LINE; }
static inline s16* cap_of(Space* s) { return (s16*)((s32*)((char*)s + 2 * KLEUR_HEAD) + 2 * LINE + VP_PL_WORDS); }

static void begin(Space* s) {
    for (int c = 0; c < 2; ++c) {
        s->line[c].w = s->line[c].filled = 0;
        s->lp[c] = s->hp[c] = 0;
        s->dc[c].x1 = s->dc[c].y1 = 0;
        s->walk[c].value = s->walk[c].target = s->walk[c].count = 0;
        s->walk[c].rng.s = 0xA1u + (u32)c * 131u;
        s->was[c] = 0;
    }
    s->phase = 0;
    s->time = 0;
    vp_plate_begin(&s->plate);
    s->cap.head = s->cap.filled = 0;
    s->rng.s = 0xC0FFEEu;
    s->count = 0;
    s->chunk = 0;
    for (int i = 0; i < VOICES; ++i) s->voice[i].active = 0;
}

// De gekozen tijd in frames: een deel van de tel, tussen least en most.
static u32 time_of(u32 period, s32 a, u32 least, u32 most) {
    u32 beat = vp_beat(period), t;
    switch (vp_clamp((a * 6) >> 15, 0, 5)) {
        case 0:  t = beat >> 2; break;
        case 1:  t = (u32)vp_mu16((s32)beat, 21845u); break;
        case 2:  t = beat >> 1; break;
        case 3:  t = beat - (beat >> 2); break;
        case 4:  t = beat; break;
        default: t = beat + (beat >> 1); break;
    }
    return t < least ? least : t > most ? most : t;
}

// De vertraging schuift naar zijn doel als band die van snelheid wisselt: hoogstens 2.5 frames per frame.
static s32 glide(Space* s, u32 frames_target, u32 fresh, u32 frames) {
    s32 target = (s32)(frames_target << 12);
    s32 most = (s32)(frames * 10240u);
    if (fresh || s->time == 0) s->time = target;
    else s->time += vp_clamp(target - s->time, -most, most);
    return s->time;
}

// Bucket-brigade-echo: donkere herhalingen, een lichte zweving, en bovenin B een echo die zichzelf blijft voeden.
static void bucket(Space* s, const Op1fEffectBlock* now, u32 frames, s32 a, s32 b, u32 fresh, s32 mix) {
    s32 t = glide(s, time_of(now->period, a, 1764u, 28665u), fresh, frames);          // 0.04 tot 0.65 s
    s->phase += RU_CAS_LFO_INC;
    s32 base = t + vp_mq15(vp_mq15(t, 115), vp_clamp(vp_sin(s->phase) >> 12, -32767, 32767));   // x (1 + 0.0035 lfo)
    s32 back = vp_min((b + vp_mq15(b, 3932)) >> 1, 17039);              // 1.12 B, hoogstens 1.04; Q14
    s32 level = 8192 + vp_mq15(18022, b);                               // 0.25 + 0.55 B
    for (int c = 0; c < 2; ++c) {
        int* side = c ? now->right : now->left;
        s32* buf = line_of(s, c);
        VpLine line = s->line[c];
        s32 to = c ? base + vp_mq15(base, 426) : base;                  // rechts 1.013 keer zo ver
        s32 d = fresh ? to : s->was[c], step = (to - d) >> 6, lp = s->lp[c];
        for (u32 i = 0; i < frames; ++i) {
            s32 x = vp_in(side[i]);
            d += step;
            s32 tap = vp_line_read(buf, MASK, &line, (u32)d);
            vp_line_write(buf, MASK, &line, vp_tanh(x + (s32)((u32)vp_mq15(vp_lp(&lp, tap, RU_BBD_A), back) << 1)));
            side[i] = vp_mixed(x, x + vp_mq15(tap, level), mix);
        }
        vp_line_done(&line, frames, LINE);
        s->line[c] = line;
        s->lp[c] = lp;
        s->was[c] = to;
    }
}

// Versleten bandecho: helderder, in een band gefilterd, met wow en verzadiging.
static void tape(Space* s, const Op1fEffectBlock* now, u32 frames, s32 a, s32 b, u32 fresh, s32 mix) {
    s32 t = glide(s, time_of(now->period, a, 3528u, 52920u), fresh, frames);          // 0.08 tot 1.2 s
    s32 back = vp_mq15(27853, b);                                       // 0.85 B
    s32 level = 6554 + vp_mq15(19661, b);                               // 0.2 + 0.6 B
    for (int c = 0; c < 2; ++c) {
        int* side = c ? now->right : now->left;
        s32* buf = line_of(s, c);
        VpLine line = s->line[c];
        s32 base = c ? vp_mq15(t, 32276) : t;                           // rechts 0.985 keer zo ver
        s32 to = base + vp_mq15(vp_mq15(base, 131), vp_walk(&s->walk[c], RU_WOW_INTERVAL, frames));   // x (1 + 0.004 wow)
        s32 d = fresh ? to : s->was[c], step = (to - d) >> 6, lp = s->lp[c], hp = s->hp[c];
        VpDc dc = s->dc[c];
        for (u32 i = 0; i < frames; ++i) {
            s32 x = vp_in(side[i]);
            d += step;
            s32 tap = vp_lp(&lp, vp_line_read(buf, MASK, &line, (u32)d), RU_TAPE_LP_A);
            tap -= vp_mq15(vp_lp(&hp, tap, RU_TAPE_HP_A), 19661);       // min 0.6 keer het laag
            s32 in = x + vp_mq15(tap, back);
            vp_line_write(buf, MASK, &line, vp_tanh(in + (in >> 5) + (in >> 6)));      // x 1.05
            side[i] = vp_mixed(x, vp_dc(&dc, x + vp_mq15(tap, level)), mix);
        }
        vp_line_done(&line, frames, LINE);
        s->line[c] = line;
        s->lp[c] = lp;
        s->hp[c] = hp;
        s->dc[c] = dc;
        s->was[c] = to;
    }
}

// Plaatgalm (vp_plate.h): A is de lengte, B hoeveel ervan. Zolang zijn geheugen nog niet leeg is, gaat het geluid droog voorbij.
static void plate(Space* s, int* left, int* right, u32 frames, s32 a, s32 b, s32 a_q8, s32 mix) {
    if (mix == 0) { vp_plate_clear(&s->plate, plate_of(s)); return; }   // het geluid zoals het kwam
    s32 dry = 32767 - vp_mq15(13107, b);                                // 1 - 0.4 B
    s32 keep = 32767 - vp_mq15(mix, 32767 - dry);
    if (!vp_plate_clear(&s->plate, plate_of(s))) {                      // nog niet leeg: alvast op het niveau dat het straks heeft
        for (u32 i = 0; i < frames; ++i) { left[i] = vp_mq15(left[i], keep); right[i] = vp_mq15(right[i], keep); }
        return;
    }
    vp_plate_run(&s->plate, plate_of(s), left, right, frames, vp_map(a, 14746, 30147), vp_tab(VP_PL_DAMP, (u32)a_q8), keep, vp_mq15(b, mix));
}

// Scatter: uit het recente verleden worden stukjes gegooid, soms een octaaf of kwint anders, soms achterstevoren.
static void scatter(Space* s, const Op1fEffectBlock* now, u32 frames, s32 a, s32 b, s32 mix) {
    s16* cap = cap_of(s);
    s32* acc_l = s->acc[0];
    s32* acc_r = s->acc[1];
    for (u32 i = 0; i < frames; ++i) acc_l[i] = acc_r[i] = 0;
    for (int v = 0; v < VOICES; ++v) vp_voice_render(&s->voice[v], cap, CAP_MASK, acc_l, acc_r, frames);

    s32 back = vp_mq15(11469, b);                                       // 0.35 B
    s32 dry = 32767 - (b >> 1);                                         // 1 - 0.5 B
    for (u32 i = 0; i < frames; ++i) {
        s32 l = vp_in(now->left[i]), r = vp_in(now->right[i]);
        s32 wl = vp_sat27(acc_l[i]), wr = vp_sat27(acc_r[i]);
        vp_cap_write(cap, CAP_MASK, &s->cap, vp_tanh(l + vp_mq15(wl, back)), vp_tanh(r + vp_mq15(wr, back)));
        now->left[i] = vp_mixed(l, vp_mq15(l, dry) + vp_mq15(wl, b), mix);
        now->right[i] = vp_mixed(r, vp_mq15(r, dry) + vp_mq15(wr, b), mix);
    }
    vp_cap_done(&s->cap, frames, CAP);

    u32 window = time_of(now->period, a, 5292u, 88200u);               // 0.12 tot 2 s
    s->count += frames;
    if (s->count < (window >> 1)) return;
    s->count = 0;
    if (vp_rnd15(&s->rng) >= 8192 + vp_mq15(22938, b)) return;          // kans 0.25 + 0.7 B
    VpVoice* v = vp_voice_free(s->voice, VOICES);
    if (v == 0) return;
    u32 len = (u32)vp_mq15((s32)window, 11469 + (vp_rnd15(&s->rng) >> 1));          // venster x (0.35 + 0.5 toeval)
    u32 behind = len + (u32)vp_mq15((s32)window, vp_rnd15(&s->rng));
    static const signed char PITCH[6] = { 0, 0, 12, -12, 7, 0 };
    int semis = PITCH[((vp_rnd(&s->rng) >> 16) * 6u) >> 16];
    if (b > 26214 && vp_rnd15(&s->rng) < 9830) semis += 12;             // boven B = 0.8 nog een octaaf erbij
    if (!vp_voice_start(v, &s->cap, behind, len, (u32)VP_RATIO[semis + 12], (u32)vp_mq15((s32)len, 9830), (u32)vp_mq15((s32)len, 13107))) return;
    v->reverse = vp_rnd15(&s->rng) < 9830;
    v->loops = 1 + (s32)(vp_rnd(&s->rng) >> 31);
    v->gain_loop = 22938;                                               // 0.7
    v->gain = 24576;                                                    // 0.75
    vp_voice_pan(v, 6554 + vp_mq15(19661, vp_rnd15(&s->rng)));
}

// Reverse: stukken van het recente verleden achterstevoren, onder een venster dat de tikken wegneemt.
static void reverse(Space* s, const Op1fEffectBlock* now, u32 frames, s32 a, s32 b, s32 mix) {
    s16* cap = cap_of(s);
    u32 wanted = time_of(now->period, a, 11025u, 88200u);              // 0.25 tot 2 s
    if (s->chunk == 0) { s->chunk = wanted; s->count = 0; }
    u32 chunk = s->chunk, phase = s->count;
    u32 edge = (u32)vp_mq15((s32)chunk, 3932);                         // 0.12 van het stuk
    u32 inv = vp_udiv(0x80000000u, edge ? edge : 1u);
    s32 dry = 32767 - vp_mq15(18022, b);                                // 1 - 0.55 B
    for (u32 i = 0; i < frames; ++i) {
        s32 l = vp_in(now->left[i]), r = vp_in(now->right[i]);
        vp_cap_write(cap, CAP_MASK, &s->cap, l, r);
        if (++phase >= chunk) phase = 0;
        u32 behind = 2u * chunk - phase;                                // achteruit door het vorige stuk
        s32 wl = 0, wr = 0;
        if (behind + 2u <= s->cap.filled) {
            const s16* f = cap + (((s->cap.head - 1u - behind) & (u32)CAP_MASK) << 1);
            wl = (s32)f[0] << 12;
            wr = (s32)f[1] << 12;
        }
        s32 g = 32767;
        if (phase < edge) g = (s32)((phase * inv) >> 16);
        else if (phase + edge > chunk) g = (s32)(((chunk - phase) * inv) >> 16);
        g = vp_min((((g * g) >> 15) * (98304 - 2 * g)) >> 15, 32767);
        g = vp_mq15(g, b);
        now->left[i] = vp_mixed(l, vp_mq15(l, dry) + vp_mq15(wl, g), mix);
        now->right[i] = vp_mixed(r, vp_mq15(r, dry) + vp_mq15(wr, g), mix);
    }
    vp_cap_done(&s->cap, frames, CAP);
    s->count = phase;
    if (phase < frames) s->chunk = wanted;                              // een nieuw stuk mag een andere lengte hebben
}

extern "C" void kleur_space_process(const Op1fEffectBlock* now) OP1F_NAMED("kleur_space_process");
extern "C" void kleur_space_process(const Op1fEffectBlock* now) {
    if (now->bytes < (u32)VP_BLOCK_LEVEL_8 || now->state == 0) return;
    Space* s = (Space*)now->state;
    u32 fresh = vp_knobs(&s->k, now->values, now->fresh, TYPES);
    if (fresh) begin(s);
    u32 frames = now->frames > (u32)VP_FRAMES ? (u32)VP_FRAMES : now->frames;
    s32 a = vp_q15(s->k.a), b = vp_q15(s->k.b), mix = vp_q15(s->k.mix);
    switch (s->k.type) {
        case BUCKET: bucket(s, now, frames, a, b, fresh, mix); break;
        case TAPE:   tape(s, now, frames, a, b, fresh, mix); break;
        case PLATE:   plate(s, now->left, now->right, frames, a, b, s->k.a, mix); break;
        case SCATTER: scatter(s, now, frames, a, b, mix); break;
        default:      reverse(s, now, frames, a, b, mix); break;
    }
}
