// A hunt for clicks: a smooth tone through every type of every module while things change, and a look at the
// output for jumps. tests/clicks.py builds and runs it.
//
// The input is three sine waves, so the output's second difference (how sharply it bends from frame to frame) is
// small and steady while nothing changes. A click is a bend far sharper than the type makes by itself. For every
// module and type the program measures that sharpest bend while the module just runs, and again around each kind of
// change: the module switched off and on, its type changed and changed back, its amount turned slowly, turned in
// one jump, and its tone turned. It prints the worst bend of each change as so many times the steady one.
// Types that make jumps of their own on purpose (fault, static, scatter) are marked: there a high number is
// their nature.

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
static bool jumpy(int m, int t) { return (m == 2 && t == 4) || (m == 3 && (t == 4 || t == 5)); }

struct Rig {
    std::vector<uint32_t> state;
    std::vector<int32_t> out;        // the left side, all of it
    size_t at = 0;
    bool fresh = true;
    Rig() : state(STATE_WORDS, 0u) {}
    // so many seconds of the tone, the four amounts as given
    void run(double seconds, const int* amounts) {
        size_t blocks = (size_t)(seconds * SR / 64);
        for (size_t b = 0; b < blocks; ++b) {
            int32_t l[64], r[64];
            for (int i = 0; i < 64; ++i, ++at) {
                double t = at / SR;
                double v = 0.12 * sin(2 * M_PI * 110.0 * t) + 0.09 * sin(2 * M_PI * 277.2 * t) + 0.07 * sin(2 * M_PI * 440.0 * t);
                l[i] = r[i] = (int32_t)lrint(v * 2147483647.0);
            }
            int v[4] = { amounts[0], amounts[1], amounts[2], amounts[3] };
            Op1fEffectBlock blk = { 44, PLACE, 64, l, r, v, 1, fresh ? 1u : 0u, 60211200u, 0, state.data() };
            kleur_process(&blk);
            fresh = false;
            out.insert(out.end(), l, l + 64);
        }
    }
    // the sharpest bend between two places in the output, as a fraction of full scale
    double bend(size_t from, size_t to) const {
        double worst = 0;
        for (size_t i = from < 2 ? 2 : from; i < to && i < out.size(); ++i) {
            double d = fabs((double)out[i] - 2.0 * out[i - 1] + (double)out[i - 2]) / 2147483648.0;
            if (d > worst) worst = d;
        }
        return worst;
    }
};

int main() {
    printf("%-22s %9s | %7s %7s %7s %7s %7s   (the sharpest bend around a change, as times the steady one)\n", "module / type", "steady", "on/off", "type", "turn", "jump", "tone");
    int loud = 0;
    for (int m = 0; m < 4; ++m) for (int t = 1; t <= 5; ++t) {
        Rig rig;
        int amounts[4] = { 50, 50, 50, 50 };
        auto set = [&](int type, bool on, int tone) {
            unsigned types = 1u | (1u << 4) | (1u << 8) | (1u << 12);
            types = (types & ~(15u << (4 * m))) | ((unsigned)(type | (on ? 8 : 0)) << (4 * m));
            kleur_types[PLACE] = types;
            kleur_tones[PLACE] = (unsigned)tone * 0x204081u;
        };
        set(t, true, 50);
        rig.run(3.0, amounts);
        size_t settled = rig.out.size();
        rig.run(3.0, amounts);
        double steady = rig.bend(settled, rig.out.size());
        if (steady < 1e-5) steady = 1e-5;

        size_t a = rig.out.size();
        for (int k = 0; k < 4; ++k) { set(t, false, 50); rig.run(0.4, amounts); set(t, true, 50); rig.run(0.6, amounts); }
        double on_off = rig.bend(a, rig.out.size()) / steady;

        a = rig.out.size();
        for (int k = 0; k < 4; ++k) { set(t % 5 + 1, true, 50); rig.run(0.5, amounts); set(t, true, 50); rig.run(0.5, amounts); }
        size_t back = rig.out.size();
        rig.run(1.0, amounts);
        // the other type bends as it likes: the measure is the worst of its own steady bend and this type's
        double other = rig.bend(a, back);
        (void)other;
        Rig alone;                                         // what the other type bends by itself
        set(t % 5 + 1, true, 50); alone.run(4.0, amounts);
        double other_steady = alone.bend((size_t)(2.0 * SR), alone.out.size());
        set(t, true, 50);
        double type = rig.bend(a, back) / fmax(steady, other_steady);

        a = rig.out.size();
        for (int v = 0; v <= 200; ++v) { amounts[m] = v <= 100 ? v : 200 - v; rig.run(0.02, amounts); }
        double turn = rig.bend(a, rig.out.size()) / steady;
        amounts[m] = 50; rig.run(1.0, amounts);

        a = rig.out.size();
        for (int k = 0; k < 3; ++k) { amounts[m] = 100; rig.run(0.5, amounts); amounts[m] = 0; rig.run(0.5, amounts); }
        double jump = rig.bend(a, rig.out.size()) / steady;
        amounts[m] = 50; rig.run(1.0, amounts);

        a = rig.out.size();
        for (int v = 0; v <= 100; ++v) { set(t, true, (v <= 50 ? v : 100 - v) * 2); rig.run(0.03, amounts); }
        double tone = rig.bend(a, rig.out.size()) / steady;

        char name[40];
        snprintf(name, sizeof name, "%s / %s", MODULE[m], TYPE[m][t - 1]);
        bool flag = on_off > 6 || type > 6;
        if (flag && !jumpy(m, t)) ++loud;
        printf("%-22s %9.5f | %7.1f %7.1f %7.1f %7.1f %7.1f %s%s\n", name, steady, on_off, type, turn, jump, tone,
               jumpy(m, t) ? "  (jumps by nature)" : "", flag && !jumpy(m, t) ? "  <-- look" : "");
    }
    printf("\n%d type(s) with a sharp bend at a switch\n", loud);
    return 0;
}
