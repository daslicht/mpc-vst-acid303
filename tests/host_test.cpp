// Offline host test for the native front end (src/Acid303Plugin.cpp) with the real engine and voice, under ASan/UBSan
// (and the thread part under TSan): tests/run.sh. A fake VST2 host drives it:
//   identity and every parameter against the released binary's own table (tests/data/released-1.0.2.tsv);
//   switch stepping, parameter 0's nudge, values reaching the engine, controller (CC / NRPN) control and its echo;
//   sound, sample-accurate notes, block sizes, accent / slide / back-to-back notes, sleep, sample rates;
//   the state round trip, the states the released binaries saved (tests/data/legacy-1.0.2-*.chunk), damaged states;
//   random input, and parameter / state calls from a second thread while audio runs.
// Prints OK at the end, or the failures and exits 1.
#include "mpc_vst2_abi.h"
#include "params.h"
#include "presets.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

extern "C" AEffect* VSTPluginMain(audioMasterCallback);
extern "C" float ac_dbg_value(AEffect*, int);
extern "C" int ac_dbg_asleep(AEffect*);
extern "C" int ac_dbg_rate(AEffect*);
extern "C" int ac_dbg_held(AEffect*);
extern "C" int ac_dbg_slide(AEffect*);
extern "C" void ac_dbg_tick(AEffect*);
extern "C" void ac_dbg_no_guards(AEffect*);
extern "C" int ac_dbg_presets(AEffect*);

#ifndef AC_EXPECT_NAME
#define AC_EXPECT_NAME "Acid-303"
#endif
#ifndef AC_EXPECT_UID
#define AC_EXPECT_UID 0x41333033
#endif

static std::atomic<int> g_automate[NTOTAL];
static int g_fail = 0, g_ok = 0;

static VstIntPtr host(AEffect*, VstInt32 op, VstInt32 idx, VstIntPtr, void*, float)
{
    if (op == audioMasterAutomate && idx >= 0 && idx < NTOTAL) g_automate[idx]++;
    if (op == audioMasterVersion) return 2400;
    return 0;
}

#define CHECK(c, ...) \
    do { if (c) ++g_ok; else { ++g_fail; std::printf("  FAIL line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static int idx(const char* key)
{
    for (int i = 0; i < NPARAMS; i++) if (!std::strcmp(PARAMS[i].key, key)) return i;
    std::printf("no param %s\n", key); std::exit(2);
}

static AEffect* open(float rate = 44100.f, int block = 128)
{
    AEffect* e = VSTPluginMain(host);
    e->dispatcher(e, effOpen, 0, 0, nullptr, 0);
    e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, rate);
    e->dispatcher(e, effSetBlockSize, 0, block, nullptr, 0);
    e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0);
    return e;
}
static void close(AEffect* e) { e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0); e->dispatcher(e, effClose, 0, 0, nullptr, 0); }

struct Ev { long at; uint8_t a, b, c; };   // at: frames from the start of the render

// Renders `frames` in blocks of `block`, delivering each event in its block at its offset. Both outputs must match.
static std::vector<float> render(AEffect* e, long frames, std::vector<Ev> ev = {}, int block = 128)
{
    std::stable_sort(ev.begin(), ev.end(), [](const Ev& x, const Ev& y) { return x.at < y.at; });
    std::vector<float> out((size_t)frames), L((size_t)block), R((size_t)block);
    size_t next = 0;
    bool stereo = true;
    for (long p = 0; p < frames; p += block)
    {
        const int n = (int)std::min<long>(block, frames - p);
        std::vector<VstMidiEvent> me;
        while (next < ev.size() && ev[next].at < p + n)
        {
            VstMidiEvent m;
            std::memset(&m, 0, sizeof m);
            m.type = kVstMidiType; m.byteSize = sizeof m;
            m.deltaFrames = (VstInt32)std::max<long>(0, ev[next].at - p);
            m.midiData[0] = (char)ev[next].a; m.midiData[1] = (char)ev[next].b; m.midiData[2] = (char)ev[next].c;
            me.push_back(m); ++next;
        }
        std::vector<char> raw(sizeof(VstEvents) + sizeof(VstEvent*) * (me.size() + 1));
        if (!me.empty())
        {
            VstEvents* evs = reinterpret_cast<VstEvents*>(raw.data());
            evs->numEvents = (VstInt32)me.size(); evs->reserved = 0;
            for (size_t k = 0; k < me.size(); k++) evs->events[k] = reinterpret_cast<VstEvent*>(&me[k]);
            e->dispatcher(e, effProcessEvents, 0, 0, evs, 0);
        }
        float* chans[2] = {L.data(), R.data()};
        e->processReplacing(e, nullptr, chans, n);
        for (int i = 0; i < n; i++) { out[(size_t)(p + i)] = L[(size_t)i]; stereo = stereo && std::memcmp(&L[(size_t)i], &R[(size_t)i], 4) == 0; }
    }
    CHECK(stereo, "left and right differ");
    return out;
}

static double rms(const std::vector<float>& x, long from, long to)
{
    from = std::max(0L, from); to = std::min((long)x.size(), to);
    double s = 0;
    for (long i = from; i < to; i++) s += (double)x[(size_t)i] * x[(size_t)i];
    return to > from ? std::sqrt(s / (double)(to - from)) : 0;
}
static bool sane(const std::vector<float>& x)
{
    for (float v : x) if (!std::isfinite(v) || std::fabs(v) > 1.0f) return false;
    return true;
}
static std::string disp(AEffect* e, int i) { char b[64] = {0}; e->dispatcher(e, effGetParamDisplay, i, 0, b, 0); return b; }
static std::string text(AEffect* e, int op, int i) { char b[64] = {0}; e->dispatcher(e, op, i, 0, b, 0); return b; }
static std::vector<uint8_t> chunk(AEffect* e)
{
    void* p = nullptr;
    const VstIntPtr n = e->dispatcher(e, effGetChunk, 0, 0, &p, 0);
    return n > 0 && p ? std::vector<uint8_t>((uint8_t*)p, (uint8_t*)p + n) : std::vector<uint8_t>();
}
static VstIntPtr setChunk(AEffect* e, std::vector<uint8_t> c)   // a copy of exactly c's size: an over-read is caught
{
    uint8_t* p = (uint8_t*)std::malloc(c.size() ? c.size() : 1);
    if (!c.empty()) std::memcpy(p, c.data(), c.size());
    const VstIntPtr r = e->dispatcher(e, effSetChunk, 0, (VstIntPtr)c.size(), p, 0);
    std::free(p);
    return r;
}
static std::vector<uint8_t> bytes(const std::string& s) { std::vector<uint8_t> v(s.begin(), s.end()); v.push_back(0); return v; }

static std::string readFile(const std::string& path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) { std::printf("cannot read %s\n", path.c_str()); std::exit(2); }
    std::stringstream s; s << f.rdbuf(); return s.str();
}
static std::vector<std::string> split(const std::string& s, char sep)
{
    std::vector<std::string> out;
    size_t at = 0;
    for (;;)
    {
        const size_t n = s.find(sep, at);
        out.push_back(s.substr(at, n == std::string::npos ? n : n - at));
        if (n == std::string::npos) return out;
        at = n + 1;
    }
}

static float plainRandom(std::mt19937& r, int i)
{
    const param_t& p = PARAMS[i];
    if (p.nopts) return (float)(r() % (unsigned)p.nopts) / (float)(p.nopts - 1);
    return (float)(r() % 10001) / 10000.f;
}
static float expectedPlain(int i, float norm)
{
    const param_t& p = PARAMS[i];
    return p.nopts ? std::round(norm * (p.nopts - 1)) : p.min + norm * (p.max - p.min);
}

// ---------------------------------------------------------------------------------------------------------------------
static bool mirrored(const std::string& key) { return key == "accent_sweep" || key == "muffler"; }

static void testIdentity(const std::string& data)
{
    std::printf("== identity and the parameter table against the released binary's\n");
    AEffect* e = open();
    std::vector<std::string> lines = split(readFile(data + "/released-1.0.2.tsv"), '\n');
    std::map<std::string, std::string> id;
    for (const std::string& kv : split(lines[0].substr(2), '\t')) { auto p = split(kv, '='); id[p[0]] = p[1]; }
    CHECK(e->uniqueID == AC_EXPECT_UID, "uid %08x", e->uniqueID);
    CHECK(text(e, effGetEffectName, 0) == AC_EXPECT_NAME, "name \"%s\"", text(e, effGetEffectName, 0).c_str());
    CHECK(text(e, effGetVendorString, 0) == id["vendor"], "vendor");
    const int released = std::stoi(id["params"]);
    CHECK(released == 24 && e->numParams == NTOTAL && NPARAMS == released + 5 && NTOTAL == NPARAMS + 47, "%d parameters", e->numParams);
    CHECK(e->numInputs == 0 && e->numOutputs == 2, "channels");
    CHECK(std::stoi(id["programs"]) == 0 && e->numPrograms == kFactory + kFavSlots, "%d programs", e->numPrograms);   // new in 2.0
    CHECK((e->flags & effFlagsIsSynth) && (e->flags & effFlagsProgramChunks) && (e->flags & effFlagsCanReplacing), "flags %x", e->flags);
    CHECK(e->dispatcher(e, effGetPlugCategory, 0, 0, nullptr, 0) == std::stol(id["category"]), "category");
    CHECK(e->dispatcher(e, effGetVendorVersion, 0, 0, nullptr, 0) == 2000, "version");
    // 2.0's own, appended: name, default text
    const char* added[][3] = {{"sub_volume", "Sub Level", "0.0"}, {"distortion", "Distortion", "OFF"}, {"dist_drive", "Dist", "5.0"},
                              {"dist_tone", "Dist Tone", "5.0"}, {"dist_level", "Dist Level", "5.0"}};
    for (int k = 0; k < 5; k++)
    {
        const int i = released + k;
        CHECK(std::string(added[k][0]) == PARAMS[i].key && text(e, effGetParamName, i) == added[k][1] && disp(e, i) == added[k][2],
              "appended %d: %s \"%s\" = %s", i, PARAMS[i].key, text(e, effGetParamName, i).c_str(), disp(e, i).c_str());
        CHECK(e->dispatcher(e, effCanBeAutomated, i, 0, nullptr, 0) == 1, "%s automatable", PARAMS[i].key);
    }
    for (int i = 0; i < released; i++)
    {
        const std::vector<std::string> f = split(lines[(size_t)i + 2], '\t');
        const std::string key = f[1];
        CHECK(key == PARAMS[i].key, "index %d is %s, released %s", i, PARAMS[i].key, key.c_str());
        const std::string name = key == "sub_osc" || key == "sub_level" || key == "vco" ? "(unused)" : f[2];   // retired in 2.0
        CHECK(text(e, effGetParamName, i) == name, "%s name \"%s\"", key.c_str(), text(e, effGetParamName, i).c_str());
        CHECK(text(e, effGetParamLabel, i) == f[3], "%s unit", key.c_str());
        CHECK(e->dispatcher(e, effCanBeAutomated, i, 0, nullptr, 0) == 1, "%s automatable", key.c_str());
        const float released = std::stof(f[4]), want = mirrored(key) ? 1 - released : released;
        CHECK(std::fabs(e->getParameter(e, i) - want) < 1e-5f, "%s default %f, want %f", key.c_str(), e->getParameter(e, i), want);
        std::vector<std::string> options = f.size() > 8 && !f[8].empty() ? split(f[8], '|') : std::vector<std::string>();
        if (mirrored(key)) std::reverse(options.begin(), options.end());
        if (!mirrored(key)) CHECK(disp(e, i) == f[5], "%s default text \"%s\", released \"%s\"", key.c_str(), disp(e, i).c_str(), f[5].c_str());
        CHECK((int)options.size() == PARAMS[i].nopts, "%s has %d options", key.c_str(), PARAMS[i].nopts);
        if (options.empty())
        {
            e->setParameter(e, i, 0.f); CHECK(disp(e, i) == f[6], "%s minimum \"%s\"", key.c_str(), disp(e, i).c_str());
            e->setParameter(e, i, 1.f); CHECK(disp(e, i) == f[7], "%s maximum \"%s\"", key.c_str(), disp(e, i).c_str());
        }
        else
            for (size_t k = 0; k < options.size(); k++)
            {
                const float n = (float)k / (float)(options.size() - 1);
                e->setParameter(e, i, n);
                CHECK(std::fabs(e->getParameter(e, i) - n) < 1e-6f, "%s position %zu reads back %f", key.c_str(), k, e->getParameter(e, i));
                CHECK(disp(e, i) == options[k], "%s position %zu shows \"%s\"", key.c_str(), k, disp(e, i).c_str());
            }
    }
    close(e);
}

static void testParameters()
{
    std::printf("== switch steps, parameter 0, values reaching the engine\n");
    AEffect* e = open();
    for (int i = 0; i < NPARAMS; i++)
    {
        const int n = PARAMS[i].nopts;
        if (!n) continue;
        e->setParameter(e, i, 0.f);
        // a Q-Link or data-wheel tick: the value the host read plus 1/128 of the range: one position per tick
        for (int k = 1; k < n; k++)
        {
            e->setParameter(e, i, e->getParameter(e, i) + 1 / 128.f);
            CHECK(std::fabs(e->getParameter(e, i) - (float)k / (n - 1)) < 1e-6f, "%s tick up %d -> %f", PARAMS[i].key, k, e->getParameter(e, i));
        }
        e->setParameter(e, i, std::min(1.f, e->getParameter(e, i) + 1 / 128.f));
        CHECK(e->getParameter(e, i) == 1.f, "%s stays at the top", PARAMS[i].key);
        for (int k = n - 2; k >= 0; k--)
        {
            e->setParameter(e, i, e->getParameter(e, i) - 1 / 128.f);
            CHECK(std::fabs(e->getParameter(e, i) - (float)k / (n - 1)) < 1e-6f, "%s tick down %d -> %f", PARAMS[i].key, k, e->getParameter(e, i));
        }
        // a drag from the bottom keeps moving one way and ends at the top
        e->setParameter(e, i, 0.f);
        for (float v = 0.02f; v < 1.0f; v += 0.02f) e->setParameter(e, i, v);
        CHECK(e->getParameter(e, i) == 1.f, "%s drag up ends at %f", PARAMS[i].key, e->getParameter(e, i));
    }
    close(e);

    e = open();
    std::mt19937 r(7);
    for (int round = 0; round < 5; round++)
    {
        float v[NPARAMS];
        for (int i = 0; i < NPARAMS; i++) { v[i] = plainRandom(r, i); e->setParameter(e, i, v[i]); }
        render(e, 128);
        for (int i = 0; i < NPARAMS; i++)
        {
            CHECK(std::fabs(e->getParameter(e, i) - v[i]) < 1e-6f, "%s reads back", PARAMS[i].key);
            CHECK(std::fabs(ac_dbg_value(e, i) - expectedPlain(i, v[i])) < 1e-3f, "%s engine %f, want %f", PARAMS[i].key,
                  ac_dbg_value(e, i), expectedPlain(i, v[i]));
        }
    }
    const int tune = idx("tune");
    e->setParameter(e, tune, 0.8f); render(e, 128);
    e->setParameter(e, tune, 1.0f); e->setParameter(e, tune, 0.8f);   // the host's nudge when it prepares
    render(e, 128);
    CHECK(std::fabs(ac_dbg_value(e, tune) - 420.f) < 1e-3f, "TUNE after the nudge: %f", ac_dbg_value(e, tune));
    e->setParameter(e, tune, std::nanf("")); render(e, 128);
    CHECK(std::isfinite(e->getParameter(e, tune)) && std::isfinite(ac_dbg_value(e, tune)), "a NaN is refused");
    CHECK(e->getParameter(e, -1) == 0 && e->getParameter(e, NTOTAL) == 0, "out of range reads");
    e->setParameter(e, -1, 1); e->setParameter(e, NTOTAL, 1);
    close(e);
}

static void testSound()
{
    std::printf("== sound, timing, block sizes, notes\n");
    {
        AEffect* e = open();
        render(e, 44100);
        CHECK(ac_dbg_asleep(e), "an idle voice sleeps");
        auto idle = render(e, 4410);
        CHECK(rms(idle, 0, 4410) == 0, "asleep is silent");
        auto a = render(e, 88200, {{1000, 0x90, 36, 90}, {22050, 0x80, 36, 0}});
        CHECK(sane(a), "finite");
        CHECK(rms(a, 0, 1000) == 0, "nothing before the note (rms %g)", rms(a, 0, 1000));
        CHECK(rms(a, 1000, 12000) > 1e-3, "audible (rms %g)", rms(a, 1000, 12000));
        CHECK(rms(a, 66000, 88200) == 0 && ac_dbg_asleep(e), "released and asleep again (rms %g)", rms(a, 66000, 88200));
        close(e);
    }
    {
        // the same notes and controllers in blocks of any size give the same samples
        const std::vector<Ev> ev = {{3, 0x90, 36, 80}, {5001, 0x90, 48, 110}, {5900, 0x80, 36, 0}, {7777, 0xB0, 20, 100},
                                    {9000, 0x80, 48, 0}, {9000, 0x90, 39, 80}, {12000, 0xB0, 27, 127}, {12345, 0x90, 41, 120},
                                    {15000, 0x80, 41, 0}, {15003, 0x80, 39, 0}, {16000, 0x90, 36, 127}, {19000, 0x80, 36, 0}};
        AEffect* e = open(44100.f, 512);
        const auto ref = render(e, 22050, ev, 128);
        close(e);
        for (int block : {512, 33, 1, 441})
        {
            e = open(44100.f, 512);
            const auto got = render(e, 22050, ev, block);
            close(e);
            long first = -1;
            for (long i = 0; i < 22050 && first < 0; i++) if (got[(size_t)i] != ref[(size_t)i]) first = i;
            CHECK(first < 0, "block %d differs from 128 at frame %ld", block, first);
        }
    }
    // Back-to-back notes: the second one starts at the instant the first ends, and must get its attack, as must one a
    // few frames later. A note that overlaps the held one slides instead.
    const long at = 66150, probe = 441, len = 1323;
    auto run = [&](std::vector<Ev> ev) { AEffect* e = open(); auto x = render(e, at + 8820, ev); close(e); return x; };
    const auto held = run({{0, 0x90, 36, 80}});
    const double level = rms(held, at + probe, at + probe + len);
    for (long gap : {0L, 1L, 3L, 40L})
    {
        const auto x = run({{0, 0x90, 36, 80}, {at, 0x80, 36, 0}, {at + gap, 0x90, 36, 80}});
        CHECK(rms(x, at + probe, at + probe + len) > 2 * level, "gap %ld: no new attack (%g against %g held)", gap,
              rms(x, at + probe, at + probe + len), level);
    }
    const auto slid = run({{0, 0x90, 36, 80}, {at, 0x90, 36 + 7, 80}, {at + 100, 0x80, 36, 0}});
    CHECK(rms(slid, at + probe, at + probe + len) < 1.6 * level, "an overlapping note slides without an attack (%g against %g)",
          rms(slid, at + probe, at + probe + len), level);
    {
        AEffect* e = open();
        render(e, 4410, {{0, 0x90, 36, 80}, {100, 0x90, 43, 80}});
        CHECK(ac_dbg_slide(e) && ac_dbg_held(e) == 2, "legato slides");
        render(e, 441, {{0, 0x80, 43, 0}});
        CHECK(ac_dbg_slide(e) && ac_dbg_held(e) == 1, "releasing the newest slides back");
        render(e, 441, {{0, 0xB0, 123, 0}});
        CHECK(ac_dbg_held(e) == 0, "CC 123 releases all");
        for (int i = 0; i < 40; i++) render(e, 64, {{0, 0x90, (uint8_t)(30 + i), 80}});
        CHECK(ac_dbg_held(e) == 16, "held notes are bounded");
        e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0);
        e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0);
        CHECK(ac_dbg_held(e) == 0, "resume releases");
        close(e);
    }
    {
        // accent: velocity 100 and up, or ACCENT HOLD, is louder
        auto note = [&](int vel, float hold) {
            AEffect* e = open(); e->setParameter(e, idx("accent"), 1.f); e->setParameter(e, idx("accent_hold"), hold);
            auto x = render(e, 8820, {{0, 0x90, 36, (uint8_t)vel}}); close(e); return rms(x, 441, 4410); };
        const double plain = note(99, 0), accented = note(100, 0), forced = note(60, 1);
        CHECK(accented > 1.3 * plain, "velocity 100 accents (%g against %g)", accented, plain);
        CHECK(forced > 1.3 * plain, "ACCENT HOLD accents (%g)", forced);
    }
    std::printf("== sample rates and QUALITY\n");
    for (float rate : {44100.f, 48000.f, 96000.f})
    {
        AEffect* e = open(rate);
        CHECK(ac_dbg_rate(e) == (int)rate, "engine at %g", rate);
        const auto x = render(e, (long)rate, {{0, 0x90, 48, 80}});
        CHECK(sane(x) && rms(x, 1000, 8000) > 1e-3, "audible at %g", rate);
        // the note's period, by autocorrelation: the pitch must not follow the sample rate
        const long from = (long)(rate * 0.02), win = (long)(rate * 0.08);
        double best = -1e30; long lag = 0;
        for (long l = (long)(rate / 400); l < (long)(rate / 40); l++)
        {
            double c = 0;
            for (long i = from; i < from + win; i++) c += (double)x[(size_t)i] * x[(size_t)(i + l)];
            if (c > best) { best = c; lag = l; }
        }
        const double hz = rate / (double)lag;
        static double first = 0;
        if (first == 0) first = hz;
        CHECK(std::fabs(hz / first - 1) < 0.02, "%g Hz rate: pitch %.1f Hz, %.1f at 44.1 kHz", rate, hz, first);
        close(e);
    }
    {
        AEffect* e = open();
        std::vector<float> all;
        for (int k = 0; k < 30; k++)
        {
            e->setParameter(e, idx("quality"), (float)(k % 3) / 2.f);
            const auto x = render(e, 512, k == 0 ? std::vector<Ev>{{0, 0x90, 36, 80}} : std::vector<Ev>{});
            all.insert(all.end(), x.begin(), x.end());
        }
        CHECK(sane(all) && rms(all, 441, (long)all.size()) > 1e-3, "QUALITY switches while playing");
        close(e);
    }
}

// The controls 2.0 added or retired.
static void testNewControls()
{
    std::printf("== distortion, sub oscillator level, retired controls\n");
    const std::vector<Ev> notes = {{0, 0x90, 36, 80}, {11025, 0x90, 48, 110}, {12000, 0x80, 36, 0}, {22050, 0x80, 48, 0}};
    auto run = [&](std::vector<std::pair<const char*, float>> set, long frames = 33075) {
        AEffect* e = open();
        for (auto& s : set) e->setParameter(e, idx(s.first), s.second);
        auto x = render(e, frames, notes);
        close(e);
        return x;
    };
    auto differ = [](const std::vector<float>& a, const std::vector<float>& b) {
        std::vector<float> d(a.size());
        for (size_t i = 0; i < a.size(); i++) d[i] = a[i] - b[i];
        return rms(d, 0, (long)d.size()) / rms(a, 0, (long)a.size());
    };
    const auto clean = run({});
    CHECK(run({{"dist_drive", 1.f}, {"dist_tone", 0.f}, {"dist_level", 1.f}}) == clean, "distortion off: its knobs change nothing");
    CHECK(run({{"vco", 1.f}, {"sub_osc", 1.f}, {"sub_level", 0.f}}) == clean, "the retired controls change nothing");
    const std::vector<std::pair<const char*, float>> df = {{"devil_fish", 1.f}, {"sub_volume", .5f}};
    auto with = [&](std::vector<std::pair<const char*, float>> more) { auto s = df; s.insert(s.end(), more.begin(), more.end()); return run(s); };
    CHECK(with({{"vco", 1.f}}) == with({}), "VCO stays on with the Devil Fish on");
    const auto subOff = run({{"devil_fish", 1.f}});
    CHECK(run({{"devil_fish", 1.f}, {"sub_osc", 1.f}, {"sub_level", 0.f}}) == subOff, "the old sub switches change nothing");
    CHECK(run({{"sub_volume", 1.f}}) == clean, "no sub oscillator without the Devil Fish");
    const double quarter = differ(subOff, with({{"sub_volume", .25f}})), full = differ(subOff, with({{"sub_volume", 1.f}}));
    CHECK(quarter > 0.01 && full > 1.5 * quarter, "sub level rises with its knob (%g, %g)", quarter, full);

    const auto on = run({{"distortion", 1.f}});
    CHECK(sane(on) && differ(clean, on) > 0.3, "distortion sounds (%g)", differ(clean, on));
    const double loud = rms(on, 441, 22050) / rms(clean, 441, 22050);
    CHECK(loud > 0.5 && loud < 2.0, "LEVEL at the middle is about the clean loudness (%g x)", loud);
    CHECK(rms(run({{"distortion", 1.f}, {"dist_level", 0.f}}), 4410, 22050) < 1e-6, "LEVEL 0 is silent");
    CHECK(rms(run({{"distortion", 1.f}, {"dist_level", 1.f}}), 441, 22050) > 1.5 * rms(on, 441, 22050), "LEVEL up is louder");
    {
        // VOLUME is the master: with the distortion on it scales the sound and leaves its shape alone
        const auto low = run({{"distortion", 1.f}, {"volume", .35f}}), high = run({{"distortion", 1.f}, {"volume", 1.f}});
        for (const auto* x : {&low, &high})
        {
            double ab = 0, bb = 0;
            for (size_t i = 441; i < on.size(); i++) { ab += (double)(*x)[i] * on[i]; bb += (double)on[i] * on[i]; }
            const float g = (float)(ab / bb);
            std::vector<float> scaled(on.size());
            for (size_t i = 0; i < on.size(); i++) scaled[i] = g * on[i];
            CHECK((x == &low ? g < 0.7f : g > 1.2f), "VOLUME sets the loudness with the distortion on (%g x)", g);
            CHECK(differ(*x, scaled) < 0.08, "and the distortion stays the same (difference %g)", differ(*x, scaled));
        }
        CHECK(rms(run({{"distortion", 1.f}, {"volume", 0.f}}), 4410, 22050) < 2e-5, "VOLUME at 0 is silent");
    }
    CHECK(differ(on, run({{"distortion", 1.f}, {"dist_drive", 1.f}})) > 0.05, "DIST changes the sound");
    for (float d : {0.f, .125f, .25f, .75f, 1.f})   // ... and far less the loudness
    {
        const double g = rms(run({{"distortion", 1.f}, {"dist_drive", d}}), 441, 22050) / rms(on, 441, 22050);
        CHECK(g > 0.65 && g < 1.4, "loudness at DIST %g: %g x that at 5", 10 * d, g);
    }
    {
        // at 0 it is nearly clean: what is left after the best straight scaling of the clean sound is small, unlike at 10
        auto dirt = [&](float d) {
            const auto x = run({{"distortion", 1.f}, {"dist_drive", d}, {"dist_tone", .5f}});
            return differ(run({{"distortion", 1.f}, {"dist_drive", 0.f}}), x);
        };
        CHECK(dirt(1.f) > 0.3, "DIST 10 is far from DIST 0 (%g)", dirt(1.f));
    }
    CHECK(differ(on, run({{"distortion", 1.f}, {"dist_tone", 1.f}})) > 0.2, "TONE changes the sound");
    for (float q : {0.f, 1.f})   // HQ (4x) and ECO (2x), everything up
    {
        const auto x = run({{"quality", q}, {"distortion", 1.f}, {"dist_drive", 1.f}, {"dist_level", 1.f}, {"dist_tone", 1.f}});
        CHECK(sane(x) && rms(x, 441, 22050) > 0.01, "all up, quality %g", q);
        AEffect* e = open();
        e->setParameter(e, idx("quality"), q);
        for (const char* k : {"distortion", "dist_drive", "dist_level"}) e->setParameter(e, idx(k), 1.f);
        const auto y = render(e, 132300, {{0, 0x90, 36, 127}, {11025, 0x80, 36, 0}});
        CHECK(ac_dbg_asleep(e), "with the distortion on it still falls asleep");
        CHECK(rms(y, 110250, 132300) == 0, "and is silent (%g)", rms(y, 110250, 132300));
        double last = 0;   // what it cuts off on falling asleep must be inaudible
        for (long i = 12000; i < 132300; i++) if (y[(size_t)i] != 0) last = std::fabs((double)y[(size_t)i]);
        CHECK(last < 2e-3, "no click into sleep (%g)", last);
        close(e);
    }
    {
        // switched and turned while a note holds: finite, and no jump larger than the distorted wave's own
        AEffect* e = open();
        std::vector<float> all = render(e, 4410, {{0, 0x90, 36, 80}});
        std::mt19937 r(3);
        for (int k = 0; k < 200; k++)
        {
            if (k % 20 == 0) e->setParameter(e, idx("distortion"), (float)((k / 20) % 2 == 0));
            for (const char* n : {"dist_drive", "dist_tone", "dist_level"}) e->setParameter(e, idx(n), (float)(r() % 1000) / 999.f);
            const auto x = render(e, 128);
            all.insert(all.end(), x.begin(), x.end());
        }
        CHECK(sane(all), "switching and turning while playing");
        close(e);
    }
}

static void testControllers()
{
    std::printf("== CC 20-35 and NRPN\n");
    AEffect* e = open();
    const char* first[] = {"cutoff", "resonance", "env_mod", "decay", "accent", "tune", "volume", "waveform", "accent_hold", "quality"};
    for (int k = 0; k < 10; k++)
    {
        const int i = idx(first[k]);
        for (int v : {127, 0, 80})
        {
            for (auto& a : g_automate) a = 0;
            render(e, 2048, {{5, 0xB0, (uint8_t)(20 + k), (uint8_t)v}});
            const int n = PARAMS[i].nopts;
            const float want = n ? std::round(v / 127.f * (n - 1)) / (n - 1) : v / 127.f;
            CHECK(std::fabs(e->getParameter(e, i) - want) < 1e-6f, "CC %d = %d -> %s %f, want %f", 20 + k, v, first[k], e->getParameter(e, i), want);
            CHECK(std::fabs(ac_dbg_value(e, i) - expectedPlain(i, want)) < 1e-3f, "CC %d reaches the engine", 20 + k);
            CHECK(g_automate[i] >= 1, "CC %d: the host hears of it", 20 + k);
        }
    }
    float before[NPARAMS];
    for (int i = 0; i < NPARAMS; i++) before[i] = e->getParameter(e, i);
    render(e, 256, {{0, 0xB0, 30, 127}, {1, 0xB0, 35, 127}, {2, 0xB0, 7, 3}});
    for (int i = 0; i < NPARAMS; i++) CHECK(e->getParameter(e, i) == before[i], "unmapped controllers change nothing (%s)", PARAMS[i].key);
    const int od = idx("overdrive");
    render(e, 256, {{0, 0xB0, 99, 0}, {1, 0xB0, 98, (uint8_t)od}, {2, 0xB0, 6, 64}});
    CHECK(std::fabs(e->getParameter(e, od) - 64 / 127.f) < 1e-6f, "NRPN coarse %f", e->getParameter(e, od));
    render(e, 256, {{0, 0xB0, 38, 100}});
    CHECK(std::fabs(e->getParameter(e, od) - (64 * 128 + 100) / 16383.f) < 1e-6f, "NRPN fine %f", e->getParameter(e, od));
    render(e, 256, {{0, 0xB0, 101, 0}, {1, 0xB0, 100, 0}, {2, 0xB0, 6, 2}});
    CHECK(std::fabs(e->getParameter(e, od) - (64 * 128 + 100) / 16383.f) < 1e-6f, "an RPN ends the NRPN");
    render(e, 256, {{0, 0xB0, 99, 1}, {1, 0xB0, 98, 0}, {2, 0xB0, 6, 2}});   // parameter 128: none
    for (int i = 0; i < NPARAMS; i++) if (i != od) CHECK(e->getParameter(e, i) == before[i], "NRPN past the table changes nothing");
    close(e);
}

static std::map<std::string, std::string> legacyFields(const std::string& c)
{
    std::map<std::string, std::string> m;
    for (const std::string& f : split(c.c_str(), ';'))
    {
        const size_t eq = f.find('=');
        if (eq != std::string::npos) m[f.substr(0, eq)] = f.substr(eq + 1);
    }
    return m;
}

static void testState(const std::string& data)
{
    std::printf("== state round trip\n");
    std::mt19937 r(11);
    AEffect* a = open();
    AEffect* b = open();
    for (int round = 0; round < 6; round++)
    {
        for (int i = 0; i < NPARAMS; i++) a->setParameter(a, i, plainRandom(r, i));
        const auto c = chunk(a);
        CHECK(c.size() > 12 && std::memcmp(c.data(), "MPCP", 4) == 0, "chunk");
        for (int i = 0; i < NPARAMS; i++) b->setParameter(b, i, plainRandom(r, i));
        CHECK(setChunk(b, c) == 1, "loads");
        render(b, 128);
        for (int i = 0; i < NPARAMS; i++)
        {
            CHECK(b->getParameter(b, i) == a->getParameter(a, i), "%s %f -> %f", PARAMS[i].key, a->getParameter(a, i), b->getParameter(b, i));
            CHECK(disp(a, i) == disp(b, i), "%s text", PARAMS[i].key);
            CHECK(std::fabs(ac_dbg_value(b, i) - expectedPlain(i, a->getParameter(a, i))) < 1e-3f, "%s engine", PARAMS[i].key);
        }
        CHECK(chunk(b) == c, "saved again, the same bytes");
    }

    std::printf("== states saved by the released 1.0.2\n");
    for (const char* cs : {"default", "edited", "all", "factory"})
    {
        const std::string raw = readFile(data + "/legacy-1.0.2-" + cs + ".chunk");
        const std::vector<uint8_t> legacy(raw.begin(), raw.end());
        const auto fields = legacyFields(raw);
        const auto expect = split(readFile(data + "/legacy-1.0.2-" + cs + ".expect.tsv"), '\n');
        for (int i = 0; i < NPARAMS; i++) b->setParameter(b, i, plainRandom(r, i));
        float before[NPARAMS];
        for (int i = 0; i < NPARAMS; i++) before[i] = b->getParameter(b, i);
        CHECK(setChunk(b, legacy) == 1, "%s loads", cs);
        render(b, 128);
        if (std::string(cs) == "factory")
        {
            for (int i = 0; i < NPARAMS; i++) CHECK(b->getParameter(b, i) == before[i], "factory: %s unchanged", PARAMS[i].key);
            continue;
        }
        CHECK((int)fields.size() >= 24, "%s: %zu fields", cs, fields.size());
        // what 1.0.2 did not have: its default, whatever the instance held; the sub knob from the old two switches
        const std::string on = fields.at("sub_osc"), level = fields.at("sub_level");
        const float knob = on != "ON" ? 0.f : level == "HIGH" ? 10.f : level == "MID" ? 5.f : 2.5f;
        CHECK(std::fabs(ac_dbg_value(b, idx("sub_volume")) - knob) < 1e-3f, "%s: sub %s %s -> %f", cs, on.c_str(), level.c_str(),
              ac_dbg_value(b, idx("sub_volume")));
        CHECK(disp(b, idx("distortion")) == "OFF", "%s: distortion off", cs);
        for (const char* k : {"dist_drive", "dist_tone", "dist_level"})
            CHECK(disp(b, idx(k)) == "5.0", "%s: %s at its default", cs, k);
        for (int i = 0; i < 24; i++)
        {
            const std::string key = PARAMS[i].key, saved = fields.at(key);
            if (PARAMS[i].nopts)
            {
                CHECK(disp(b, i) == saved, "%s: %s is \"%s\", saved \"%s\"", cs, key.c_str(), disp(b, i).c_str(), saved.c_str());
                int o = 0;
                while (o < PARAMS[i].nopts && saved != PARAMS[i].opts[o]) o++;
                CHECK(ac_dbg_value(b, i) == (float)o, "%s: %s engine position", cs, key.c_str());
            }
            else
                CHECK(std::fabs(ac_dbg_value(b, i) - std::stof(saved)) < 1e-3f, "%s: %s engine %f, saved %s", cs, key.c_str(),
                      ac_dbg_value(b, i), saved.c_str());
            if (mirrored(key)) continue;   // 1.0.2 swapped these on load
            const auto f = split(expect[(size_t)i + 1], '\t');
            CHECK(std::fabs(b->getParameter(b, i) - std::stof(f[1])) < 1e-4f, "%s: %s value %f, 1.0.2 reports %s", cs, key.c_str(),
                  b->getParameter(b, i), f[1].c_str());
            CHECK(disp(b, i) == f[2], "%s: %s text \"%s\", 1.0.2 shows \"%s\"", cs, key.c_str(), disp(b, i).c_str(), f[2].c_str());
        }
        // saved by 2.x and loaded again: unchanged
        const auto again = chunk(b);
        for (int i = 0; i < NPARAMS; i++) a->setParameter(a, i, plainRandom(r, i));
        CHECK(setChunk(a, again) == 1, "%s re-saved loads", cs);
        for (int i = 0; i < NPARAMS; i++) CHECK(a->getParameter(a, i) == b->getParameter(b, i), "%s: %s through 2.x", cs, PARAMS[i].key);
    }

    std::printf("== damaged states\n");
    for (int i = 0; i < NPARAMS; i++) b->setParameter(b, i, plainRandom(r, i));
    const auto good = chunk(b);
    for (size_t n = 1; n <= good.size(); n++) setChunk(b, std::vector<uint8_t>(good.begin(), good.begin() + (long)n));
    const std::string old = readFile(data + "/legacy-1.0.2-edited.chunk");
    for (size_t n = 1; n <= old.size(); n++) setChunk(b, std::vector<uint8_t>(old.begin(), old.begin() + (long)n));   // no NUL
    for (const char* s : {"=", ";", "=;", ";=", "cutoff", "cutoff=", "cutoff=;", "cutoff=nan;", "cutoff=inf;", "tune=1e39;",
                          "tune=-1e9;", "waveform=7;", "waveform=sine;", "nonsense=1;", "MPC"})
        setChunk(b, bytes(s));
    CHECK(setChunk(b, bytes("garbage")) == 0, "garbage is refused");
    const char* sub[][2] = {{"sub_osc=ON;sub_level=HIGH;", "10.0"}, {"sub_osc=ON;sub_level=MID;", "5.0"},
                            {"sub_osc=ON;sub_level=LOW;", "2.5"}, {"sub_osc=OFF;sub_level=HIGH;", "0.0"},
                            {"sub_osc=ON;", "5.0"}, {"cutoff=3;", "0.0"}, {"sub_osc=ON;sub_level=HIGH;sub_volume=3;", "3.0"}};
    for (auto& s : sub)
    {
        b->setParameter(b, idx("distortion"), 1.f);
        b->setParameter(b, idx("sub_volume"), .7f);
        CHECK(setChunk(b, bytes(s[0])) == 1 && disp(b, idx("distortion")) == "OFF", "%s", s[0]);
        CHECK(disp(b, idx("sub_volume")) == s[1], "%s -> %s", s[0], disp(b, idx("sub_volume")).c_str());
    }
    CHECK(setChunk(b, bytes("cutoff=99;tune=-1e9;waveform=square;muffler=1;")) == 1, "labels in any case");
    CHECK(b->getParameter(b, idx("cutoff")) == 1.f && b->getParameter(b, idx("tune")) == 0.f, "out of range is clamped");
    CHECK(disp(b, idx("waveform")) == "SQUARE" && disp(b, idx("muffler")) == "1", "choices");
    setChunk(b, bytes("cutoff=" + std::string(500, '1') + ";" + std::string(500, 'k') + "=1;decay=3;"));
    CHECK(disp(b, idx("decay")) == "3.0", "over-long fields are skipped");
    CHECK(b->dispatcher(b, effSetChunk, 0, 0, nullptr, 0) == 0, "no data");
    for (int k = 0; k < 3000; k++)
    {
        std::vector<uint8_t> junk(1 + r() % 600);
        for (auto& c : junk) c = (uint8_t)r();
        if (k % 3 == 0) { junk = good; for (int j = 0; j < 1 + (int)(r() % 8); j++) junk[r() % junk.size()] = (uint8_t)r(); }
        if (k % 3 == 1) { junk.assign(old.begin(), old.end()); junk[r() % junk.size()] = (uint8_t)r(); }
        setChunk(b, junk);
    }
    render(b, 4410, {{0, 0x90, 36, 100}});
    for (int i = 0; i < NPARAMS; i++)
    {
        const float v = b->getParameter(b, i);
        CHECK(v >= 0 && v <= 1, "%s in range after junk (%f)", PARAMS[i].key, v);
        CHECK(std::isfinite(ac_dbg_value(b, i)), "%s engine finite", PARAMS[i].key);
    }
    close(a);
    close(b);
}

// ---- presets and the naming keyboard -------------------------------------------------------------------------------
static std::string g_folder;   // the plugin folder the preset file goes to (MPC_PLUGIN_FOLDER)

static std::string progName(AEffect* e, int i)
{
    char b[64] = {0};
    e->dispatcher(e, effGetProgramNameIndexed, i, 0, b, 0);
    return b;
}
static int program(AEffect* e) { return (int)e->dispatcher(e, effGetProgram, 0, 0, nullptr, 0); }
static void pick(AEffect* e, int p) { ac_dbg_no_guards(e); e->dispatcher(e, effSetProgram, 0, p, nullptr, 0); ac_dbg_tick(e); }
static int local(const std::string& key)
{
    for (int i = NPARAMS; i < NTOTAL; i++) if (key == kLocalKeys[i - NPARAMS]) return i;
    std::printf("no local param %s\n", key.c_str()); std::exit(2);
}
static void press(AEffect* e, const std::string& key)   // one tap: down, and the worker releases it
{
    ac_dbg_no_guards(e);
    e->setParameter(e, local(key), 1.f);
    ac_dbg_tick(e);
}
static void type(AEffect* e, const std::string& text)
{
    for (char c : text)
        press(e, c == ' ' ? std::string("kb_space") : c == '-' ? std::string("kb_dash") : std::string("kb_") + (char)std::tolower(c));
}
static std::string typed(AEffect* e) { return disp(e, kFavName); }
static void clearName(AEffect* e) { for (int i = 0; i < 24; i++) press(e, "kb_bksp"); }
static bool kbOpen(AEffect* e) { return e->getParameter(e, kKbOpen) >= 0.5f; }
static std::vector<float> sound(AEffect* e) { std::vector<float> v; for (int i = 0; i < NPARAMS; i++) v.push_back(e->getParameter(e, i)); return v; }

static void testPresets()
{
    std::printf("== factory presets\n");
    const std::string file = g_folder + "/acid303-presets.dat";
    std::remove(file.c_str());
    {
        AEffect* e = open();
        const int skin = local("skin");
        CHECK(disp(e, skin) == "GOLD", "the skin starts GOLD (%s)", disp(e, skin).c_str());
        e->setParameter(e, skin, 1.f);
        ac_dbg_tick(e);
        CHECK(e->getParameter(e, skin) == 1.f && disp(e, skin) == "SILVER", "the skin choice is a setting (%s)", disp(e, skin).c_str());
        pick(e, 1);
        CHECK(e->getParameter(e, skin) == 1.f, "a preset leaves it");
        const auto saved = chunk(e);
        AEffect* f = open();
        setChunk(f, saved);
        CHECK(f->getParameter(f, skin) == 1.f, "a saved state restores it");
        close(e); close(f);
    }
    {
        AEffect* e = open();
        for (int p = 0; p < kFactory; p++) CHECK(progName(e, p) == kFactoryPresets[p].name, "program %d is %s", p, progName(e, p).c_str());
        CHECK(progName(e, kFactory) == "U01 --" && progName(e, kFactory + kFavSlots - 1) == "U64 --", "user slots (%s)", progName(e, kFactory).c_str());
        close(e);
    }
    double lowest = 1e9, highest = -1e9;
    for (int p = 0; p < kFactory; p++)
    {
        AEffect* e = open();
        std::mt19937 r((unsigned)p);
        pick(e, p == 0 ? 1 : 0);
        for (int i = 0; i < NPARAMS; i++) e->setParameter(e, i, plainRandom(r, i));
        const float vol = e->getParameter(e, idx("volume")), q = e->getParameter(e, idx("quality"));
        for (auto& a : g_automate) a = 0;
        pick(e, p);
        CHECK(program(e) == p, "picked %d", p);
        CHECK(e->getParameter(e, idx("volume")) == vol && e->getParameter(e, idx("quality")) == q, "%s leaves VOLUME and QUALITY", kFactoryPresets[p].name);
        std::map<std::string, std::string> want;
        for (const std::string& f : split(kFactoryPresets[p].state, ';'))
            if (!f.empty()) want[f.substr(0, f.find('='))] = f.substr(f.find('=') + 1);
        for (int i = 0; i < NPARAMS; i++)
        {
            if (!(kPresetParams >> i & 1)) continue;
            const param_t& s = PARAMS[i];
            float plain = s.nopts ? std::round(s.def * (s.nopts - 1)) : s.min + s.def * (s.max - s.min);
            if (want.count(s.key))
            {
                if (s.nopts) { for (int o = 0; o < s.nopts; o++) if (want[s.key] == s.opts[o]) plain = (float)o; }
                else plain = std::stof(want[s.key]);
            }
            CHECK(std::fabs(expectedPlain(i, e->getParameter(e, i)) - plain) < 1e-3f, "%s: %s is %f, want %f", kFactoryPresets[p].name, s.key,
                  expectedPlain(i, e->getParameter(e, i)), plain);
            CHECK(g_automate[i] >= 1, "%s: the host hears of %s", kFactoryPresets[p].name, s.key);
        }
        e->setParameter(e, idx("volume"), .7f);
        e->setParameter(e, idx("quality"), .5f);
        const std::vector<Ev> line = {{0, 0x90, 36, 80}, {5000, 0x80, 36, 0}, {5500, 0x90, 48, 120}, {11000, 0x90, 39, 80},
                                      {11500, 0x80, 48, 0}, {16000, 0x80, 39, 0}, {16500, 0x90, 36, 120}, {21000, 0x80, 36, 0}};
        const auto x = render(e, 22050, line);
        double peak = 0;
        for (float v : x) peak = std::max(peak, (double)std::fabs(v));
        const double db = 20 * std::log10(rms(x, 0, 22050) + 1e-12);
        if (std::getenv("AC_LEVELS")) std::printf("  %-20s %6.1f dBFS rms, peak %.2f\n", kFactoryPresets[p].name, db, peak);
        CHECK(sane(x) && peak < 0.99 && db > -50, "%s plays (%.1f dB, peak %.2f)", kFactoryPresets[p].name, db, peak);
        lowest = std::min(lowest, db);
        highest = std::max(highest, db);
        close(e);
    }
    CHECK(highest - lowest < 24, "factory presets within 24 dB of each other (%.1f .. %.1f)", lowest, highest);

    std::printf("== picking, state loads and the host's re-pick\n");
    {
        AEffect* e = open();
        pick(e, 3);
        e->setParameter(e, idx("cutoff"), .9f);
        pick(e, 3);
        CHECK(e->getParameter(e, idx("cutoff")) == .9f, "picking the picked preset keeps the edits");
        const auto saved = chunk(e);
        AEffect* f = open();
        CHECK(setChunk(f, saved) == 1, "loads");
        f->dispatcher(f, effSetProgram, 0, 3, nullptr, 0);   // the host's re-pick, right away
        CHECK(f->getParameter(f, idx("cutoff")) == .9f && program(f) == 3, "the re-pick after a load leaves the project's sound");
        const std::string old = readFile(std::string("tests/data/legacy-1.0.2-edited.chunk"));
        AEffect* g = open();
        setChunk(g, std::vector<uint8_t>(old.begin(), old.end()));
        const auto loaded = sound(g);
        g->dispatcher(g, effSetProgram, 0, 5, nullptr, 0);
        CHECK(sound(g) == loaded, "also after a 1.0.2 state");
        pick(g, 6);
        CHECK(sound(g) != loaded, "later picks load");
        close(e); close(f); close(g);
    }

    std::printf("== saving and deleting with the keyboard\n");
    {
        AEffect* e = open();
        pick(e, 4);
        CHECK(!kbOpen(e), "closed");
        type(e, "zz");
        CHECK(ac_dbg_presets(e) == 0, "keys do nothing while it is closed");
        e->setParameter(e, idx("cutoff"), .23f);
        press(e, "fav_add");
        CHECK(kbOpen(e) && typed(e) == std::string(kFactoryPresets[4].name) + "_", "SAVE opens it on the preset's name (%s)", typed(e).c_str());
        CHECK(e->getParameter(e, local("fav_add")) == 0, "the button falls back");
        e->setParameter(e, idx("cutoff"), .88f);   // the sound was taken when SAVE was pressed
        clearName(e);
        type(e, "my acid 2");
        CHECK(typed(e) == "My Acid 2_", "capitals at the start and after spaces (%s)", typed(e).c_str());
        press(e, "kb_shift"); type(e, "x");
        CHECK(typed(e) == "My Acid 2X_", "SHIFT flips the next letter (%s)", typed(e).c_str());
        press(e, "kb_bksp");
        ac_dbg_no_guards(e);
        const int q = local("kb_q");
        e->setParameter(e, q, 1.f); e->setParameter(e, q, 0.f); e->setParameter(e, q, 1.f); ac_dbg_tick(e);
        CHECK(typed(e) == "My Acid 2q_", "one tap reported twice types once (%s)", typed(e).c_str());
        press(e, "kb_bksp");
        press(e, "kb_save");
        CHECK(!kbOpen(e) && ac_dbg_presets(e) == 1, "SAVE stores and closes (%d)", ac_dbg_presets(e));
        CHECK(program(e) == kFactory && progName(e, kFactory) == "U01 My Acid 2", "and is picked: %d %s", program(e), progName(e, kFactory).c_str());
        const float vol = .4f;
        pick(e, 1);
        e->setParameter(e, idx("volume"), vol);
        pick(e, kFactory);
        CHECK(std::fabs(e->getParameter(e, idx("cutoff")) - .23f) < 1e-5f, "the saved sound comes back (%f)", e->getParameter(e, idx("cutoff")));
        CHECK(e->getParameter(e, idx("volume")) == vol, "VOLUME stays");
        press(e, "fav_add");
        CHECK(typed(e) == "My Acid 2_", "a user preset's own name (%s)", typed(e).c_str());
        e->setParameter(e, idx("cutoff"), .6f);
        press(e, "kb_cancel");
        CHECK(!kbOpen(e) && ac_dbg_presets(e) == 1, "CANCEL saves nothing");
        press(e, "fav_add"); press(e, "kb_save");
        CHECK(ac_dbg_presets(e) == 1 && program(e) == kFactory, "the same name overwrites");
        pick(e, 0); pick(e, kFactory);
        CHECK(std::fabs(e->getParameter(e, idx("cutoff")) - .6f) < 1e-5f, "with the new sound");
        press(e, "fav_add"); clearName(e); type(e, "abcdefghijklmnopqrstuvwxyz");
        CHECK((int)typed(e).size() == kFavNameMax + 1, "at most %d characters (%s)", kFavNameMax, typed(e).c_str());
        press(e, "kb_cancel");

        AEffect* f = open();
        CHECK(ac_dbg_presets(f) == 1 && progName(f, kFactory) == "U01 My Acid 2", "a new instance reads the file");
        press(f, "fav_add"); clearName(f); type(f, "second"); press(f, "kb_save");
        press(e, "fav_add"); clearName(e); type(e, "third"); press(e, "kb_save");   // e has not seen f's yet
        CHECK(ac_dbg_presets(e) == 3 && progName(e, kFactory + 1) == "U02 Second" && progName(e, kFactory + 2) == "U03 Third",
              "two instances keep each other's saves (%d: %s, %s)", ac_dbg_presets(e), progName(e, kFactory + 1).c_str(), progName(e, kFactory + 2).c_str());
        ac_dbg_tick(f);
        CHECK(progName(f, kFactory + 2) == "U03 Third", "the other instance picks the change up");
        pick(e, 2); press(e, "fav_del");
        CHECK(ac_dbg_presets(e) == 3, "DELETE on a factory preset does nothing");
        pick(e, kFactory + 1); press(e, "fav_del");
        CHECK(ac_dbg_presets(e) == 2 && progName(e, kFactory + 1) == "U02 --", "DELETE removes the picked one (%s)", progName(e, kFactory + 1).c_str());
        press(e, "fav_del");
        CHECK(ac_dbg_presets(e) == 2, "a free slot: nothing to delete");

        // a state saved with the keyboard open and a button down presses nothing and opens nothing
        pick(e, kFactory);
        ac_dbg_no_guards(e);
        e->setParameter(e, local("fav_add"), 1.f); ac_dbg_tick(e);
        e->setParameter(e, local("fav_del"), 1.f);   // not yet released
        const auto held = chunk(e);
        ac_dbg_tick(e);
        const int before = ac_dbg_presets(e);
        AEffect* g = open();
        setChunk(g, held); ac_dbg_tick(g); ac_dbg_tick(g);
        CHECK(!kbOpen(g) && ac_dbg_presets(g) == before, "loading it presses nothing (%d, %d)", kbOpen(g), ac_dbg_presets(g));
        close(e); close(f); close(g);
    }
    {
        std::ofstream(file, std::ios::binary) << "A303PRESETS 1\n0\tGood\tcutoff=2;\n999\tx\ty=1;\n-1\t\t\njunk\n1\t"
                                              << std::string(5000, 'n') << "\tcutoff=1;\n2\tNo state\t\n3\tOdd\x01 name\tzz=1;cutoff=9;\n";
        AEffect* e = open();
        CHECK(ac_dbg_presets(e) == 2 && progName(e, kFactory + 3) == "U04 Odd name", "a damaged file: what parses (%d)", ac_dbg_presets(e));
        pick(e, kFactory + 3);
        CHECK(std::fabs(e->getParameter(e, idx("cutoff")) - .9f) < 1e-5f, "unknown keys skipped");
        close(e);
        std::ofstream(file, std::ios::binary) << std::string(100000, '\xff');
        e = open();
        CHECK(ac_dbg_presets(e) == 0, "noise: no presets");
        close(e);
        std::remove(file.c_str());
    }
}

static void testRandom()
{
    std::printf("== random input\n");
    std::mt19937 r(5);
    AEffect* e = open(44100.f, 512);
    bool ok = true;
    for (int k = 0; k < 1500; k++)
    {
        for (int j = 0; j < (int)(r() % 4); j++) e->setParameter(e, (int)(r() % NPARAMS), (float)(r() % 1000) / 999.f);
        const int n = 1 + (int)(r() % 512);
        std::vector<Ev> ev;
        for (int j = 0; j < (int)(r() % 5); j++)
        {
            const uint8_t st = (uint8_t)(std::vector<int>{0x90, 0x80, 0xB0, 0xE0, 0xC0, 0x95}[r() % 6]);
            ev.push_back({(long)(r() % (unsigned)(n + 40)), st, (uint8_t)(r() % 128), (uint8_t)(r() % 128)});
            if (ev.back().at >= n) ev.back().at = n - 1;
        }
        ok = ok && sane(render(e, n, ev, 512));
        if (k % 200 == 199) setChunk(e, chunk(e));
        if (!ok) break;
    }
    CHECK(ok, "output stays finite and within full scale");
    close(e);
}

static void testThreads(const std::string& data)
{
    std::printf("== a second thread on the parameters and state while audio runs\n");
    AEffect* e = open();
    const std::string old = readFile(data + "/legacy-1.0.2-edited.chunk");
    std::atomic<bool> stop{false};
    std::thread worker([&] {   // the plugin's worker passes
        while (!stop.load()) { ac_dbg_tick(e); std::this_thread::yield(); }
    });
    std::thread ui([&] {
        std::mt19937 r(9);
        const auto saved = chunk(e);
        while (!stop.load())
        {
            const int i = (int)(r() % NPARAMS);
            e->setParameter(e, i, (float)(r() % 1000) / 999.f);
            e->getParameter(e, i);
            disp(e, i);
            if (r() % 200 == 0) setChunk(e, saved);
            if (r() % 200 == 0) setChunk(e, std::vector<uint8_t>(old.begin(), old.end()));
            if (r() % 50 == 0) { ac_dbg_no_guards(e); e->dispatcher(e, effSetProgram, 0, (VstIntPtr)(r() % (kFactory + 4)), nullptr, 0); }
            if (r() % 10 == 0) { const int k = NPARAMS + (int)(r() % (NTOTAL - NPARAMS)); ac_dbg_no_guards(e); e->setParameter(e, k, 1.f); e->setParameter(e, k, 0.f); disp(e, kFavName); }
            if (r() % 50 == 0) { char n[64]; e->dispatcher(e, effGetProgramNameIndexed, (VstInt32)(r() % (kFactory + kFavSlots)), 0, n, 0); }
            std::this_thread::yield();
        }
    });
    bool ok = true;
    for (int k = 0; k < 200 && ok; k++)
        ok = sane(render(e, 256, {{0, 0x90, (uint8_t)(36 + k % 12), 100}, {10, 0xB0, 20, (uint8_t)(k % 128)}, {200, 0x80, (uint8_t)(36 + k % 12), 0}}));
    stop = true;
    ui.join();
    worker.join();
    CHECK(ok, "finite");
    close(e);
}

int main(int argc, char** argv)
{
    const std::string data = argc > 1 ? argv[1] : "tests/data";
    const bool threadsOnly = argc > 2 && std::string(argv[2]) == "threads";
    g_folder = argc > 3 ? argv[3] : "build/test";
    setenv("MPC_PLUGIN_FOLDER", g_folder.c_str(), 1);
    if (!threadsOnly)
    {
        testIdentity(data);
        testParameters();
        testControllers();
        testNewControls();
        testPresets();
        testState(data);
        testSound();
        testRandom();
    }
    testThreads(data);
    if (g_fail) { std::printf("%d FAILED, %d ok\n", g_fail, g_ok); return 1; }
    std::printf("OK (%d checks)\n", g_ok);
    return 0;
}
