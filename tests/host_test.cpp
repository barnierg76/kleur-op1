// De pc-test van Kleur: dezelfde bronnen als op de OP-1, hier met de compiler van de pc gebouwd (OP1F_HOST) en
// blok voor blok aangeroepen zoals de base dat doet. tests/run.py bouwt en draait dit, met de sanitizers van clang
// aan: een lees- of schrijfactie buiten het werkgeheugen of een overloop in de rekenkunde stopt de test.
//
// Per effect en per soort:
//   - stilte erin geeft (na de uitloop) stilte eruit;
//   - bij mix 0 komt het geluid eruit zoals het erin ging (op de onderste vier bits na);
//   - een hard signaal met alle knoppen in de hoeken laat niets omslaan: geen sprong van bijna de volle schaal
//     tussen twee frames die er in het signaal niet in zat;
//   - het niveau blijft binnen redelijke grenzen.
// Met --render <map> schrijft het van elke soort een WAV om te beluisteren.

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "build_r6e_card.h"

extern "C" void kleur_colour_process(const Op1fEffectBlock* now);
extern "C" void kleur_motion_process(const Op1fEffectBlock* now);
extern "C" void kleur_space_process(const Op1fEffectBlock* now);
extern "C" void kleur_wear_process(const Op1fEffectBlock* now);
extern "C" void kleur_process(const Op1fEffectBlock* now);
extern "C" void kleur_frame(const Op1fFrame* now);
extern "C" void kleur_shown(unsigned where, unsigned how);
extern "C" void kleur_changed(unsigned where, unsigned which, unsigned how);
extern "C" int kleur_input(const Op1fInput* event);
extern volatile unsigned kleur_types[18], kleur_tones[18];

// ---- wat de base op het apparaat levert, hier nagemaakt
static int heard[4] = { 1, 50, 50, 100 };
static int painted;
extern "C" int op1f_paint_text(void*, int, int, const char* text, unsigned, int scale) { ++painted; return (int)(6 * strlen(text) - 1) * scale; }
extern "C" int op1f_param_heard(const Op1fCard*, unsigned, unsigned, unsigned index, int* out) { *out = heard[index & 3]; return 0; }
extern "C" void op1f_log(int, const char*, int, const char*, ...) {}
extern "C" void op1f_paint_box(void*, int, int, int, int, unsigned) { ++painted; }
extern "C" void op1f_paint_mask(void*, int, int, int, int, const unsigned char*, int, unsigned) { ++painted; }
// The base's store of kept values: one text a key for the place under test.
#include <map>
static std::map<std::string, std::string> kept;
static int not_now;                 // so many calls answer OP1F_NOT_NOW first, as the base does around a load
static std::string kept_name(unsigned where, unsigned which, const char* key) { return std::to_string(where) + "/" + std::to_string(which) + "/" + key; }
extern "C" int op1f_value_get(const Op1fCard*, unsigned where, unsigned which, const char* key, char* out, unsigned room) {
    if (not_now > 0) { --not_now; return OP1F_NOT_NOW; }
    auto it = kept.find(kept_name(where, which, key));
    if (it == kept.end()) return OP1F_NO_FILE;
    if (it->second.size() + 1 > room) return OP1F_TOO_LARGE;
    strcpy(out, it->second.c_str());
    return (int)it->second.size();
}
extern "C" int op1f_value_set(const Op1fCard*, unsigned where, unsigned which, const char* key, const char* text) {
    if (not_now > 0) { --not_now; return OP1F_NOT_NOW; }
    kept[kept_name(where, which, key)] = text;
    return 0;
}

struct Effect { const char* name; void (*process)(const Op1fEffectBlock*); unsigned bytes; const char* types[5]; const char* knobs[2]; };
static const Effect EFFECTS[4] = {
    { "colour", kleur_colour_process, 1024, { "drive", "glow", "fuzz", "sing", "bloom" }, { "maat", "toon" } },
    { "motion", kleur_motion_process, 132096, { "double", "vibrato", "phaser", "tremolo", "shift" }, { "tempo", "diepte" } },
    { "space", kleur_space_process, 1662464, { "bucket", "tape", "plate", "scatter", "reverse" }, { "tijd", "maat" } },
    { "wear", kleur_wear_process, 525312, { "filter", "press", "warble", "fault", "static" }, { "maat", "kleur" } },
};

enum { KLEUR_BYTES_HOST = 1024 + 1024 + 132096 + 1662464 + 525312 };      // KLEUR_BYTES of kleur.h, and `state_bytes` of the recipe
static Op1fAsk asks[2];
extern "C" const Op1fCard op1f_card_kleur = { 0x44524143, 64, 10, 2, "kleur", kleur_frame, 0, 0, 0, 0, 0, asks, 2 };

static const double SR = 44100.0;
static const unsigned PERIOD_120 = 60211200u;       // een 96ste van een tel maal 2^18 bij 120 tellen per minuut

// ---- signalen
typedef std::vector<int32_t> Buf;
struct Stereo { Buf l, r; };

static int32_t q31(double x) { x = x < -1.0 ? -1.0 : x > 0.9999999 ? 0.9999999 : x; return (int32_t)lrint(x * 2147483647.0); }

// Een muzikaal testsignaal: een paar gebroken akkoorden van zaagtand met een filter-achtige uitsterving, een basnoot
// en een tik op elke tel, 120 tellen per minuut. Niets bijzonders, maar genoeg om een effect te horen werken.
static Stereo music(double seconds) {
    size_t n = (size_t)(seconds * SR);
    Stereo s; s.l.resize(n); s.r.resize(n);
    static const int CHORDS[4][4] = { { 57, 60, 64, 69 }, { 53, 57, 60, 65 }, { 55, 59, 62, 67 }, { 52, 55, 59, 64 } };
    double beat = SR * 0.5;
    unsigned seed = 12345;
    for (size_t i = 0; i < n; ++i) {
        double t = (double)i;
        int bar = (int)(t / (beat * 4)) & 3;
        double in_eighth = fmod(t, beat / 2) / SR;
        int step = (int)(t / (beat / 2)) & 7;
        static const int ORDER[8] = { 0, 1, 2, 3, 2, 1, 3, 2 };
        double hz = 440.0 * pow(2.0, (CHORDS[bar][ORDER[step]] - 69) / 12.0);
        double ph = fmod(t * hz / SR, 1.0);
        double pluck = (2.0 * ph - 1.0) * 0.5 + sin(2 * M_PI * ph) * 0.5;
        pluck *= exp(-in_eighth * 9.0) * 0.5;
        double in_bar = fmod(t, beat * 4) / SR;
        double bass = sin(2 * M_PI * t * (hz = 440.0 * pow(2.0, (CHORDS[bar][0] - 24 - 69) / 12.0)) / SR) * exp(-in_bar * 1.2) * 0.35;
        double in_beat = fmod(t, beat) / SR;
        seed = seed * 1664525u + 1013904223u;
        double noise = ((seed >> 8) / 8388608.0 - 1.0);
        double tick = noise * exp(-in_beat * 60.0) * 0.3 + sin(2 * M_PI * 55.0 * in_beat * exp(-in_beat * 8.0) * 3.0) * exp(-in_beat * 14.0) * 0.4;
        double pan = (step & 1) ? 0.35 : 0.65;
        s.l[i] = q31(pluck * (1.0 - pan) * 2 + bass + tick);
        s.r[i] = q31(pluck * pan * 2 + bass + tick);
    }
    return s;
}

static Stereo silence(double seconds) { Stereo s; s.l.assign((size_t)(seconds * SR), 0); s.r = s.l; return s; }

// Hard: een blokgolf en ruis op bijna de volle schaal, met een stilte erin.
static Stereo harsh(double seconds) {
    size_t n = (size_t)(seconds * SR);
    Stereo s; s.l.resize(n); s.r.resize(n);
    unsigned seed = 99;
    for (size_t i = 0; i < n; ++i) {
        double t = i / SR;
        seed = seed * 1664525u + 1013904223u;
        double noise = ((seed >> 8) / 8388608.0 - 1.0);
        double sq = fmod(t * 110.0, 1.0) < 0.5 ? 0.98 : -0.98;
        double sine = sin(2 * M_PI * t * (60.0 + 6000.0 * t / seconds)) * 0.98;
        int part = (int)(t * 2.0) % 4;
        double v = part == 0 ? sq : part == 1 ? noise * 0.98 : part == 2 ? sine : 0.0;
        s.l[i] = q31(v);
        s.r[i] = q31(part == 1 ? -v : v);
    }
    return s;
}

static int failures;

// ---- een effect draaien zoals de base: blokken van 64 frames, een werkgeheugen dat leeg begint
struct Run {
    const Effect* fx;
    enum { GUARD = 256 };            // bewaakte woorden voor en achter het werkgeheugen: wie erbuiten schrijft, valt op
    std::vector<uint32_t> state;
    bool fresh = true;
    explicit Run(const Effect* e) : fx(e), state(e->bytes / 4 + 2 * GUARD, 0u) {
        for (int i = 0; i < GUARD; ++i) state[i] = state[state.size() - 1 - i] = 0xDEADBEEFu;
    }
    ~Run() {
        for (int i = 0; i < GUARD; ++i)
            if (state[i] != 0xDEADBEEFu || state[state.size() - 1 - i] != 0xDEADBEEFu) { printf("  FOUT: %s schreef buiten zijn werkgeheugen\n", fx->name); ++failures; break; }
    }
    void block(int32_t* l, int32_t* r, const int* values, unsigned period = PERIOD_120) {
        Op1fEffectBlock b = { 44, 0, 64, l, r, values, 1, fresh ? 1u : 0u, period, 0, state.data() + GUARD };
        fx->process(&b);
        fresh = false;
    }
    Stereo run(const Stereo& in, const int* values, unsigned period = PERIOD_120) {
        Stereo out = in;
        size_t blocks = in.l.size() / 64;
        out.l.resize(blocks * 64); out.r.resize(blocks * 64);
        for (size_t b = 0; b < blocks; ++b) block(&out.l[b * 64], &out.r[b * 64], values, period);
        return out;
    }
};

static double rms(const Buf& b, size_t from, size_t to) {
    double sum = 0;
    for (size_t i = from; i < to; ++i) { double v = b[i] / 2147483648.0; sum += v * v; }
    return to > from ? sqrt(sum / (to - from)) : 0.0;
}
static double db(double x) { return x > 1e-12 ? 20.0 * log10(x) : -240.0; }

static void fail(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    printf("  FOUT: "); vprintf(fmt, ap); printf("\n");
    va_end(ap);
    ++failures;
}

static void write_wav(const std::string& path, const Stereo& s) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { printf("kan %s niet schrijven\n", path.c_str()); return; }
    uint32_t n = (uint32_t)s.l.size(), bytes = n * 4;
    uint8_t h[44] = { 'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,2,0,0,0,0,0,0,0,0,0,4,0,16,0,'d','a','t','a',0,0,0,0 };
    uint32_t v = 36 + bytes; memcpy(h + 4, &v, 4);
    v = 44100; memcpy(h + 24, &v, 4);
    v = 44100 * 4; memcpy(h + 28, &v, 4);
    memcpy(h + 40, &bytes, 4);
    fwrite(h, 1, 44, f);
    for (uint32_t i = 0; i < n; ++i) { int16_t p[2] = { (int16_t)(s.l[i] >> 16), (int16_t)(s.r[i] >> 16) }; fwrite(p, 2, 2, f); }
    fclose(f);
}

int main(int argc, char** argv) {
    setvbuf(stdout, 0, _IONBF, 0);
    std::string render;
    for (int i = 1; i + 1 < argc; ++i) if (!strcmp(argv[i], "--render")) render = argv[i + 1];

    Stereo quiet = silence(6.0), hard = harsh(4.0), tune = music(8.0);

    for (int e = 0; e < 4; ++e) {
        const Effect& fx = EFFECTS[e];
        for (int type = 1; type <= 5; ++type) {
            printf("kleur %s / %s\n", fx.name, fx.types[type - 1]);

            // 1. stilte blijft stilte (sing mag boven A = 0.8 vanzelf gaan: daar wordt A op 50 gehouden)
            for (int a = 0; a <= 100; a += 50) for (int b = 0; b <= 100; b += 50) {
                int v[4] = { type, (e == 0 && type == 4) ? (a > 50 ? 50 : a) : a, b, 100 };
                Run run(&fx);
                Stereo out = run.run(quiet, v);
                double tail = fmax(rms(out.l, out.l.size() - 44100, out.l.size()), rms(out.r, out.r.size() - 44100, out.r.size()));
                if (db(tail) > -90.0) fail("stilte erin, %.1f dB eruit bij A %d B %d", db(tail), v[1], v[2]);
            }

            // 2. mix 0: het geluid zoals het kwam, op de onderste vier bits na
            {
                int v[4] = { type, 70, 70, 0 };
                Run run(&fx);
                Stereo out = run.run(tune, v);
                long worst = 0;
                for (size_t i = 0; i < out.l.size(); ++i) {
                    long d = labs((long)out.l[i] - (long)tune.l[i]); if (d > worst) worst = d;
                    d = labs((long)out.r[i] - (long)tune.r[i]); if (d > worst) worst = d;
                }
                if (worst > 32) fail("mix 0 verandert het geluid: tot %ld stappen", worst);
            }

            // 3. hard signaal, de knoppen in alle hoeken en bewegend: niets slaat om, het niveau blijft binnen de perken
            double loudest = -240.0;
            for (int corner = 0; corner < 6; ++corner) {
                static const int A[6] = { 0, 100, 0, 100, 50, 77 }, B[6] = { 0, 0, 100, 100, 50, 91 };
                Run run(&fx);
                Stereo out = hard;
                size_t blocks = hard.l.size() / 64;
                for (size_t k = 0; k < blocks; ++k) {
                    int v[4] = { type, A[corner], B[corner], 100 };
                    if (corner == 5) { v[1] = (int)(50 + 50 * sin(k * 0.05)); v[2] = (int)(50 + 50 * sin(k * 0.031)); }   // een LFO op beide knoppen
                    unsigned period = corner == 4 ? PERIOD_120 * 2u : corner == 3 ? PERIOD_120 / 2u : PERIOD_120;          // 60, 240 en 120 tellen
                    run.block(&out.l[k * 64], &out.r[k * 64], v, period);
                }
                double level = fmax(rms(out.l, 0, blocks * 64), rms(out.r, 0, blocks * 64));
                if (db(level) > loudest) loudest = db(level);
                if (db(level) > db(rms(hard.l, 0, blocks * 64)) + 9.0) fail("hoek %d: het niveau is %.1f dB, erin %.1f dB", corner, db(level), db(rms(hard.l, 0, blocks * 64)));
            }
            printf("  hardste uitgang %.1f dB (erin %.1f dB)\n", loudest, db(rms(hard.l, 0, hard.l.size())));

            // 4. om te beluisteren
            if (!render.empty()) {
                int v[4] = { type, 60, 60, 100 };
                if (e == 3 && type == 1) v[2] = 15;                     // filter: laagdoorlaat
                Run run(&fx);
                Stereo out = tune;
                size_t blocks = tune.l.size() / 64;
                for (size_t k = 0; k < blocks; ++k) {
                    if (e == 3 && type == 1) v[1] = (int)(55 + 35 * sin(k * 0.004));          // het filter beweegt
                    run.block(&out.l[k * 64], &out.r[k * 64], v);
                }
                char name[128];
                snprintf(name, sizeof name, "%s/kleur-%d-%s-%d-%s.wav", render.c_str(), e + 1, fx.name, type, fx.types[type - 1]);
                write_wav(name, out);
            }
        }
    }

    // ---- the chain: all four modules at once, every type of each, with the knobs moving
    {
        const Effect chain = { "chain", kleur_process, KLEUR_BYTES_HOST, { "", "", "", "", "" }, { "", "" } };
        printf("kleur chain\n");
        Run run(&chain);
        Stereo out = hard;
        size_t blocks = hard.l.size() / 64;
        for (size_t k = 0; k < blocks; ++k) {
            unsigned step = (unsigned)(k / 40);                                   // another set of types every 40 blocks
            unsigned types = 0;
            for (int m = 0; m < 4; ++m) types |= ((1 + (step + m * 2) % 5) | ((step >> m) & 1 ? 0 : 8)) << (4 * m);
            kleur_types[3] = types;
            kleur_tones[3] = (unsigned)(50 + 50 * sin(k * 0.02)) * 0x204081u;
            int v[4] = { (int)(50 + 50 * sin(k * 0.05)), (int)(50 + 50 * sin(k * 0.031)), (int)(50 + 50 * sin(k * 0.017)), (int)(50 + 50 * sin(k * 0.011)) };
            Op1fEffectBlock b = { 44, 3, 64, &out.l[k * 64], &out.r[k * 64], v, 1, k == 0 ? 1u : 0u, PERIOD_120, 0, run.state.data() + Run::GUARD };
            kleur_process(&b);
        }
        double level = fmax(rms(out.l, 0, blocks * 64), rms(out.r, 0, blocks * 64));
        printf("  loudest output %.1f dB (in %.1f dB)\n", db(level), db(rms(hard.l, 0, blocks * 64)));
        if (db(level) > db(rms(hard.l, 0, blocks * 64)) + 9.0) fail("the chain is too loud: %.1f dB", db(level));

        // all four off: the sound as it came
        kleur_types[3] = 1 | (3 << 4) | (2 << 8) | (3 << 12);
        Run off(&chain);
        Stereo same = tune;
        for (size_t k = 0; k < tune.l.size() / 64; ++k) {
            int v[4] = { 50, 50, 50, 50 };
            Op1fEffectBlock b = { 44, 3, 64, &same.l[k * 64], &same.r[k * 64], v, 1, k == 0 ? 1u : 0u, PERIOD_120, 0, off.state.data() + Run::GUARD };
            kleur_process(&b);
        }
        if (same.l != tune.l || same.r != tune.r) fail("all modules off still changes the sound");

        if (!render.empty()) {                                                   // to listen to: drive, phaser, tape and warble together
            kleur_types[3] = (1 | 8) | ((3 | 8) << 4) | ((2 | 8) << 8) | ((3 | 8) << 12);
            kleur_tones[3] = 50u * 0x204081u;
            Run all(&chain);
            Stereo music_out = tune;
            for (size_t k = 0; k < tune.l.size() / 64; ++k) {
                int v[4] = { 45, 40, 50, 45 };
                Op1fEffectBlock b = { 44, 3, 64, &music_out.l[k * 64], &music_out.r[k * 64], v, 1, k == 0 ? 1u : 0u, PERIOD_120, 0, all.state.data() + Run::GUARD };
                kleur_process(&b);
            }
            write_wav(render + "/kleur-5-chain-drive-phaser-tape-warble.wav", music_out);
        }
    }

    // ---- the page, its keys and knobs, and what it keeps
    {
        printf("kleur page\n");
        static Op1fEffect table;
        memset(&table, 0, sizeof table);
        table.count = 4;
        static const char* NAMES[4] = { "colour", "motion", "space", "wear" };
        for (int i = 0; i < 4; ++i) strcpy(table.params[i].name, NAMES[i]);
        asks[0].kind = OP1F_ASK_EFFECT; asks[0].bytes = sizeof(Op1fEffect); asks[0].what = &table;
        int canvas = 0;
        Op1fFrame frame = { 40, 0, 0, 0, 0, 0, 0, &op1f_card_kleur, 0, &canvas };
        kept[kept_name(OP1F_KEEP_SYNTH, 2, "kleur_types")] = std::to_string((2 | 8) | (4 << 4) | ((5 | 8) << 8) | (1 << 12));
        kept[kept_name(OP1F_KEEP_SYNTH, 2, "kleur_tones")] = std::to_string(10 | (20 << 7) | (30 << 14) | (40 << 21));
        kept[kept_name(OP1F_KEEP_DRUM, 1, "kleur_types")] = "999999";             // not in order: the starting values
        not_now = 3;                                                              // the base says not now a few times: asked again
        kleur_shown(2, OP1F_SHOWN_UP);
        for (int i = 0; i < 4; ++i) kleur_frame(&frame);
        if (kleur_types[2] != ((2 | 8) | (4 << 4) | ((5 | 8) << 8) | (1 << 12))) fail("the kept types of synth 3 were not read: %u", (unsigned)kleur_types[2]);
        if (kleur_tones[2] != (10 | (20 << 7) | (30 << 14) | (40 << 21))) fail("the kept tones of synth 3 were not read");
        if (kleur_types[9] != 0x3A39u) fail("types that are not in order were taken: %u", (unsigned)kleur_types[9]);
        if (kleur_types[0] != 0x3A39u) fail("a sound without kept values does not start at the starting values");
        if (painted < 60) fail("the page painted %d things, expected many more", painted);

        auto event = [](unsigned what, unsigned key, int turn, unsigned shift) {
            Op1fInput e = { 40, what, key, turn, 0, 0, shift, 1, 0, OP1F_KEY_THREAD };
            return kleur_input(&e);
        };
        if (event(OP1F_TURN, 1, 1024, 0) != 0) fail("a plain turn was taken: it is the unit's");
        if (event(OP1F_DOWN, 55, 0, 0) == 0) fail("a knob's click was not taken");          // motion on
        event(OP1F_UP, 55, 0, 0);
        event(OP1F_DOWN_SHIFT, 54, 0, 1);                                                   // colour: glow to fuzz
        event(OP1F_TURN, 3, 5 * 1024, 1);                                                   // wear's tone up by 10
        event(OP1F_TURN, 0, -100 * 1024, 1);                                                // colour's tone to 0
        kleur_frame(&frame);
        unsigned want = (3 | 8) | ((4 | 8) << 4) | ((5 | 8) << 8) | (1 << 12);
        if (kleur_types[2] != want) fail("after the clicks the types are %u, expected %u", (unsigned)kleur_types[2], want);
        if (kleur_tones[2] != (0 | (20 << 7) | (30 << 14) | (50 << 21))) fail("after the turns the tones are %u", (unsigned)kleur_tones[2]);
        if (kept[kept_name(OP1F_KEEP_SYNTH, 2, "kleur_types")] != std::to_string(want)) fail("the changed types were not kept");
        // another sound is loaded onto the slot: its values, not ours
        kept[kept_name(OP1F_KEEP_SYNTH, 2, "kleur_types")] = std::to_string((1 | 8) | (1 << 4) | (1 << 8) | (1 << 12));
        kleur_changed(OP1F_KEEP_SYNTH, 2, OP1F_KEPT_LOADED);
        kleur_frame(&frame);
        if (kleur_types[2] != ((1 | 8) | (1 << 4) | (1 << 8) | (1 << 12))) fail("a loaded sound's types were not read");
        // with no page of ours up, nothing is taken
        kleur_shown(2, 0);
        if (event(OP1F_DOWN, 54, 0, 0) != 0) fail("a click was taken while the page is not up");
    }

    if (!render.empty()) write_wav(render + "/kleur-0-droog.wav", tune);
    printf(failures ? "\nkleur pc-test: %d FOUT(EN)\n" : "\nkleur pc-test: goed\n", failures);
    return failures ? 1 : 0;
}
