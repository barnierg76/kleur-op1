// How loud it comes out, and how much of it is held at full scale: a loud tone through every type of every module
// by itself, and through the chain as it starts. tests/levels.py builds and runs it.
//
// The input is three sine waves with a peak a little under full scale, as loud as a sound on the unit can be. For
// each case the program prints the output's level against the input's, its peak, and how many of its frames sit at
// full scale. Frames at full scale are clipping: the sound was louder than the unit can pass and was cut flat.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "build_r6e_card.h"

extern "C" void kleur_process(const Op1fEffectBlock* now);
extern "C" void kleur_frame(const Op1fFrame* now);
extern volatile unsigned kleur_types[18], kleur_tones[18];

extern "C" int op1f_paint_text(void*, int, int, const char*, unsigned, int) { return 0; }
extern "C" void op1f_paint_box(void*, int, int, int, int, unsigned) {}
extern "C" void op1f_paint_mask(void*, int, int, int, int, const unsigned char*, int, unsigned) {}
extern "C" int op1f_param_heard(const Op1fCard*, unsigned, unsigned, unsigned, int* out) { *out = 0; return 0; }
extern "C" void op1f_log(int, const char*, int, const char*, ...) {}
extern "C" int op1f_value_get(const Op1fCard*, unsigned, unsigned, const char*, char*, unsigned) { return OP1F_NO_FILE; }
extern "C" int op1f_value_set(const Op1fCard*, unsigned, unsigned, const char*, const char*) { return 0; }
static Op1fAsk asks[2];
extern "C" const Op1fCard op1f_card_kleur = { 0x44524143, 64, 10, 3, "kleur", kleur_frame, 0, 0, 0, 0, 0, asks, 2 };

static const double SR = 44100.0;
enum { PLACE = 3, STATE_WORDS = 4 * 1024 * 1024 / 4 };
static const char* MODULE[4] = { "colour", "motion", "space", "wear" };
static const char* TYPE[4][5] = { { "drive", "glow", "fuzz", "sing", "bloom" }, { "double", "vibrato", "phaser", "tremolo", "shift" },
                                  { "bucket", "tape", "plate", "scatter", "reverse" }, { "filter", "press", "warble", "fault", "static" } };

struct Result { double gain_db, peak_db, held; };

// Six seconds of the tone at `peak` of full scale through the chain; the last four are measured.
static Result measure(unsigned types, unsigned tones, const int* amounts, double peak) {
    std::vector<uint32_t> state(STATE_WORDS, 0u);
    kleur_types[PLACE] = types;
    kleur_tones[PLACE] = tones;
    double in2 = 0, out2 = 0, most = 0;
    size_t held = 0, counted = 0, at = 0;
    for (size_t b = 0; b < (size_t)(6.0 * SR / 64); ++b) {
        int32_t l[64], r[64], dry[64];
        for (int i = 0; i < 64; ++i, ++at) {
            double t = at / SR;
            double v = peak / 0.28 * (0.12 * sin(2 * M_PI * 110.0 * t) + 0.09 * sin(2 * M_PI * 277.2 * t) + 0.07 * sin(2 * M_PI * 440.0 * t));
            l[i] = r[i] = dry[i] = (int32_t)lrint(v * 2147483647.0);
        }
        int v[4] = { amounts[0], amounts[1], amounts[2], amounts[3] };
        Op1fEffectBlock blk = { 44, PLACE, 64, l, r, v, 1, b == 0 ? 1u : 0u, 60211200u, 0, state.data() };
        kleur_process(&blk);
        if (at < (size_t)(2.0 * SR)) continue;
        for (int i = 0; i < 64; ++i) {
            double x = dry[i] / 2147483648.0, y = l[i] / 2147483648.0;
            in2 += x * x; out2 += y * y;
            if (fabs(y) > most) most = fabs(y);
            if (fabs(y) > 0.999) ++held;
            ++counted;
        }
    }
    return { 10.0 * log10(fmax(out2, 1e-12) / fmax(in2, 1e-12)), 20.0 * log10(fmax(most, 1e-6)), 100.0 * held / fmax(1.0, (double)counted) };
}

int main() {
    const unsigned off = 1u | (1u << 4) | (1u << 8) | (1u << 12), mid = 50u * 0x204081u;
    const double PEAKS[2] = { 0.9, 0.45 };
    printf("%-24s | %27s | %27s\n", "", "input peak -1 dB", "input peak -7 dB");
    printf("%-24s | %8s %8s %9s | %8s %8s %9s\n", "module / type", "level", "peak", "clipped", "level", "peak", "clipped");
    for (int m = 0; m < 4; ++m) for (int t = 1; t <= 5; ++t) {
        char name[40];
        snprintf(name, sizeof name, "%s / %s", MODULE[m], TYPE[m][t - 1]);
        printf("%-24s |", name);
        for (double peak : PEAKS) {
            int amounts[4] = { 50, 50, 50, 50 };
            unsigned types = (off & ~(15u << (4 * m))) | ((unsigned)(t | 8) << (4 * m));
            Result r = measure(types, mid, amounts, peak);
            printf(" %+7.1f %+7.1f %8.1f%% |", r.gain_db, r.peak_db, r.held);
        }
        printf("\n");
    }
    struct { const char* name; unsigned types; } CHAINS[3] = {
        { "chain: drive + tape", (1 | 8) | (3 << 4) | ((2 | 8) << 8) | (3 << 12) },
        { "chain: + phaser", (1 | 8) | ((3 | 8) << 4) | ((2 | 8) << 8) | (3 << 12) },
        { "chain: + warble", (1 | 8) | ((3 | 8) << 4) | ((2 | 8) << 8) | ((3 | 8) << 12) },
    };
    for (auto& c : CHAINS) {
        printf("%-24s |", c.name);
        for (double peak : PEAKS) {
            int amounts[4] = { 50, 40, 45, 50 };
            Result r = measure(c.types, mid, amounts, peak);
            printf(" %+7.1f %+7.1f %8.1f%% |", r.gain_db, r.peak_db, r.held);
        }
        printf("\n");
    }
    return 0;
}
