// Acid-303 2.x: the native front end around the same voice as 1.x (vst/engine.cpp driving src/lemus).
//
// Signal flow: MIDI, at its sample position -> the engine's note rules (accent, slide) -> the circuit model (mono) ->
// both outputs. Parameters -> the engine's controls, between blocks and at the position of a controller change.
//
// Threads: the engine and its voices belong to the audio thread. parameterChanged() (any thread) only settles the value
// and sets a pending bit; process() hands pending values to the engine. prepare() and reset() run while the host is not
// processing (reset() also on the audio thread, after a state load). The audio thread takes no lock. A worker thread
// does what the presets need: the preset file, releasing the momentary buttons, telling the host what changed.
//
// Presets: the PRESET menu (VST programs) lists the factory presets (vst/presets.json), then kFavSlots user presets
// ("U01 <name>", src/user_presets.h). SAVE opens the drawn keyboard (kb_open = 1) with the picked preset's name, and its
// SAVE key stores the sound as it was when the keyboard opened: over the user preset of that name, else in the first free
// slot. DELETE removes the user preset that is picked. A preset holds the sound: not VOLUME, not QUALITY. The buttons
// and keys are parameters after the engine's (tools/local_params.py); a repeat within 250 ms is ignored (one tap on a
// drawn key can arrive twice).
//
// Compatibility with 1.0.2 (docs/PLAN-2.0.md): same name, uid and parameter order (vst/params.lock); its projects load
// (a "key=value;..." text chunk, read here before the framework sees it); CC 20-35 and NRPN as its wrapper took them;
// a Q-Link or data-wheel tick moves a switch one position.
#include "mpc_plugin.h"

#include "../vst/engine.cpp" // the engine, in this unit: Inst and midi() (build.sh compiles src/*.cpp)

#include "presets.h"
#include "user_presets.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <strings.h>
#include <thread>

#ifndef AC_NAME
#define AC_NAME "Acid-303"
#endif
#ifndef AC_UID
#define AC_UID 'A', '3', '0', '3' // released identity: never change. The beta build passes its own (build.sh).
#endif
#define AC_FOURCC(...) MPC_FOURCC(__VA_ARGS__)

static_assert(NPARAMS <= 64, "one pending bit per engine parameter");

namespace {

constexpr int kVersion = 2000; // 2.0.0
constexpr int kChunkFrames = 128;
constexpr int kReportFrames = 1024; // controller changes reach the screen at most this often
constexpr int kReleasedParams = 24; // 1.0.x's parameters; what follows them is new in 2.0
constexpr int kLocals = NTOTAL - NPARAMS;
constexpr long long kRepeatMs = 250;  // a button's second report of one tap
constexpr long long kRepickMs = 2000; // the host picking the saved program again after a state load
constexpr int kStateKeys = 1024;      // a preset's text at most

long long nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

mpc::PluginInfo makeInfo()
{
    mpc::PluginInfo i;
    i.name = AC_NAME;
    i.vendor = "sd88me";
    i.uniqueId = AC_FOURCC(AC_UID);
    i.version = kVersion;
    i.isInstrument = true;
    i.numInputs = 0;
    i.numOutputs = 2;
    return i;
}

} // namespace

class Acid303Plugin : public mpc::Plugin
{
public:
    Acid303Plugin() : mpc::Plugin(makeInfo())
    {
        for (int i = 0; i < NPARAMS; ++i)
        {
            const param_t& p = PARAMS[i];
            if (p.nopts)
            {
                const int def = (int)std::lround(p.def * (p.nopts - 1));
                addParam(mpc::choiceParam(p.key, p.name, std::vector<std::string>(p.opts, p.opts + p.nopts), def));
                position_[i].store(def);
            }
            else
            {
                // value text as 1.0.2: no decimals on a wide range (TUNE, in cents), one on the 0-10 knobs
                const int decimals = p.max - p.min > 20 ? 0 : 1;
                addParam(mpc::floatParam(p.key, p.name, p.min, p.max, p.min + p.def * (p.max - p.min), p.unit, decimals));
            }
            lastPos_[i].store(-1.0f);
        }
        for (int i = NPARAMS; i < NTOTAL; ++i)
        {
            const char *key = kLocalKeys[i - NPARAMS], *name = kLocalNames[i - NPARAMS];
            mpc::Param p = i == kKbOpen ? mpc::choiceParam(key, name, {"OFF", "ON"}, 0)
                          : i == kSkin ? mpc::choiceParam(key, name, {"GOLD", "SILVER"}, 0)
                                       : mpc::intParam(key, name, 0, i == kFavName ? 1023 : 1, 0);
            p.automatable = false;
            addParam(p);
        }
        for (int i = 0; i < kFactory; ++i) addProgram(kFactoryPresets[i].name, {});
        for (int i = 0; i < kFavSlots; ++i) addProgram("", {});
        // (Not mpc::contentPath(): a function-local static std::string segfaults at dlclose.)
        const std::string folder = mpc::detail::computePluginFolder();
        if (!folder.empty()) user_.open(folder + "/acid303-presets.dat");
        reloadPresets();
        engine_ = new Inst(); // prepares both voices (0.6 s of warm-up each)
        pending_.store(allBits());
    }

    ~Acid303Plugin() override
    {
        quit_.store(true);
        if (worker_.joinable()) worker_.join();
        delete engine_;
    }

    // Once the host's callback is wired (VSTPluginMain). Not in the offline test, which runs the passes itself.
    void startWorker()
    {
        worker_ = std::thread([this] {
            while (!quit_.load())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                tick(false);
            }
        });
    }

    void prepare(double sampleRate, int) override { engine_->setHostRate((int)std::lround(sampleRate)); }

    // On resume and after a state load: no note is left hanging. The circuit keeps its state (restarting it takes the
    // whole warm-up).
    void reset() override
    {
        engine_->allNotesOff();
        engine_->portamento = false;
        engine_->sendLines();
    }

    // ---- audio ---------------------------------------------------------------------------------------------------------
    void process(mpc::ProcessContext& ctx) override
    {
        float* left = ctx.outputs[0];
        float* right = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        applyPending();
        int frame = 0, next = 0;
        while (frame < ctx.numFrames)
        {
            while (next < ctx.numMidiEvents && ctx.midi[next].sampleOffset <= frame) handleMidi(ctx.midi[next++]);
            applyPending(); // controller changes take effect where they sit in the block
            int end = ctx.numFrames;
            if (next < ctx.numMidiEvents) end = std::min(std::max(ctx.midi[next].sampleOffset, frame + 1), ctx.numFrames);
            while (frame < end)
            {
                const int n = std::min(end - frame, kChunkFrames);
                engine_->renderMono(left + frame, n);
                frame += n;
            }
        }
        if (right) std::memcpy(right, left, sizeof(float) * (size_t)ctx.numFrames);
        reportControllers(ctx.numFrames);
    }

    // ---- parameters ----------------------------------------------------------------------------------------------------
    void parameterChanged(int index, float plain) override
    {
        if (index >= NPARAMS && index < NTOTAL)
        {
            if (!loading_.load()) pressed(index, plain); // a saved state restores values, it presses nothing
            return;
        }
        if (index < 0 || index >= NPARAMS) return;
        const param_t& p = PARAMS[index];
        float norm = getNormalised(index);
        if (!(norm >= 0.0f && norm <= 1.0f)) // not a number (a damaged chunk): the default
        {
            norm = p.def;
            values_[(size_t)index]->store(norm, std::memory_order_relaxed);
        }
        if (p.nopts) // a switch: settle on a position, which is also what the host reads back
        {
            const int top = p.nopts - 1;
            const float pos = norm * (float)top;
            const float landed = settle(pos, (float)position_[index].load(), lastPos_[index].load());
            const int at = std::min(std::max((int)std::lround(landed), 0), top);
            lastPos_[index].store(pos);
            position_[index].store(at);
            values_[(size_t)index]->store((float)at / (float)top, std::memory_order_relaxed);
        }
        pending_.fetch_or(1ull << index, std::memory_order_release);
    }

    bool formatValue(int index, float, std::string& out) override
    {
        if (index == kFavName)
        {
            std::lock_guard<std::mutex> g(mutex_);
            out = kbName_ + "_";
            return true;
        }
        if (index >= NPARAMS && index != kKbOpen && index != kSkin)
        {
            out.clear();
            return true;
        }
        return false;
    }

    // ---- presets -------------------------------------------------------------------------------------------------------
    std::mutex& namesMutex() { return mutex_; } // the wrapped dispatcher reads program names under it

    // The host picked a program (the wrapped effSetProgram; the framework has already stored it). Picking the one already
    // picked does nothing (a host may do that at any time: it must not undo edits), nor does the host's re-pick of the
    // saved program right after a state load (the state is the sound).
    void programPicked(int program, int before)
    {
        if (program < 0 || program >= kFactory + kFavSlots || program == before || nowMs() < ignoreUntil_.load()) return;
        std::string state;
        if (program < kFactory)
            state = kFactoryPresets[program].state;
        else
        {
            std::lock_guard<std::mutex> g(mutex_);
            state = names_[(size_t)(program - kFactory)].state;
            if (state.empty()) return; // a free slot
        }
        applyPreset(state);
    }

    // Around a state load (the wrapped effSetChunk).
    void stateLoading(bool on)
    {
        if (on)
            ignoreUntil_.store(nowMs() + kRepickMs);
        loading_.store(on);
        if (!on)
        {
            kbOpen_.store(false); // a project saved with the keyboard open restores kb_open = 1: close it
            kbDirty_.store(true);
        }
    }

    // One pass of the worker. force: the offline test (look at the file now, update the display now).
    void tick(bool force)
    {
        std::lock_guard<std::mutex> pass(tickMutex_);
        const long long now = nowMs();
        for (int i = 0; i < kLocals; ++i)
            if (release_[i].exchange(false))
            {
                held_[i].store(false);
                push(NPARAMS + i, 0.0f);
            }
        std::vector<Change> changes;
        {
            std::lock_guard<std::mutex> g(mutex_);
            changes.swap(changes_);
        }
        for (const Change& c : changes) change(c);
        if ((force || ++ticks_ % 100 == 0) && changes.empty()) // another instance may have saved
        {
            std::lock_guard<std::mutex> file(UserPresets::lock());
            if (user_.stamp() != stamp_)
            {
                reloadLocked();
                display_ = true;
            }
        }
        const uint64_t bits = notify_.exchange(0); // a preset was picked
        for (int i = 0; i < NPARAMS; ++i)
            if (bits >> i & 1) notifyHostParameterChanged(i);
        if (bits) display_ = true;
        if (kbDirty_.exchange(false)) // the keyboard opened or closed, or the typed name changed
        {
            push(kKbOpen, kbOpen_.load() ? 1.0f : 0.0f);
            counter_ = (counter_ + 1) % 1024; // the host re-reads a text only when its value moves
            push(kFavName, (float)counter_);
            display_ = true;
        }
        // Never periodically: a display update re-lists the programs and closes the PRESET menu.
        if (display_ && (force || now - lastDisplay_ >= 100))
        {
            display_ = false;
            lastDisplay_ = now;
            requestDisplayUpdate();
        }
    }

    // ---- state ---------------------------------------------------------------------------------------------------------
    // A project or preset saved by 1.0.x: "key=value;..." and a NUL, knobs in their own units, switches by their label.
    // Labels are read as labels, also "2" / "1" / "0" (1.0.2 itself took those for positions and swapped them). The
    // factory preset's chunk is empty and changes nothing. What 1.0.x did not have takes its default (the distortion
    // off), except the sub oscillator's knob, which takes what the old ON and HIGH / MID / LOW switches said.
    bool loadLegacy(const char* data, size_t size)
    {
        if (!data || !size) return false;
        const char* s = data;
        const char* const end = data + strnlen(data, size);
        if (s == end) return true;
        uint64_t found = 0;
        forFields(s, end, [&](int i, float plain) {
            set(i, plain);
            found |= 1ull << i;
        });
        if (!found) return false;
        for (int i = kReleasedParams; i < NPARAMS; ++i)
            if (!(found >> i & 1)) setNormalised(i, PARAMS[i].def);
        const int on = keyIndex("sub_osc"), level = keyIndex("sub_level"), knob = keyIndex("sub_volume");
        if ((found >> on & 1) && !(found >> knob & 1))
        {
            static const float kLevel[3] = {10.0f, 5.0f, 2.5f}; // HIGH, MID, LOW: the same three amplitudes
            const int at = (found >> level & 1) ? std::min(std::max((int)std::lround(get(level)), 0), 2) : 1;
            set(knob, std::lround(get(on)) == 1 ? kLevel[at] : 0.0f);
        }
        return true;
    }

#ifdef AC_TEST // offline test hooks (tests/host_test.cpp); absent from the plugin builds
    const Inst& dbgEngine() const { return *engine_; }
    void dbgNoGuards()
    {
        std::lock_guard<std::mutex> g(mutex_);
        std::fill(lastFire_, lastFire_ + kLocals, -kRepeatMs);
        ignoreUntil_.store(0);
    }
    int dbgUserPresets()
    {
        std::lock_guard<std::mutex> g(mutex_);
        int n = 0;
        for (const UserPreset& p : names_) n += p.used() ? 1 : 0;
        return n;
    }
#endif

private:
    struct Change { bool save; int slot; std::string name, state; }; // save: name + state; else delete slot (named name)

    // Set a value the plugin owns and tell the host, without parameterChanged.
    void push(int index, float plain)
    {
        values_[(size_t)index]->store(param(index).toNormalised(plain), std::memory_order_relaxed);
        notifyHostParameterChanged(index);
    }

    // A preset button or a key (parameter thread). Momentary: the worker puts it back to 0.
    void pressed(int index, float plain)
    {
        if (index == kFavName || index == kKbOpen || index == kSkin) return; // the plugin's own, or a setting (not a key)
        const int local = index - NPARAMS;
        if (plain < 0.5f)
        {
            held_[local].store(false);
            return;
        }
        if (held_[local].exchange(true)) return;
        release_[local].store(true);
        std::lock_guard<std::mutex> g(mutex_);
        const long long now = nowMs();
        if (now - lastFire_[local] < kRepeatMs) return;
        lastFire_[local] = now;
        if (index == kFavAdd)
        {
            kbState_ = presetState();
            kbName_ = UserPresets::clean(currentName());
            shift_ = false;
            kbOpen_.store(true);
            kbDirty_.store(true);
        }
        else if (index == kFavDel)
        {
            const int slot = currentProgram() - kFactory;
            if (slot >= 0 && slot < kFavSlots && names_[(size_t)slot].used())
                changes_.push_back({false, slot, names_[(size_t)slot].name, ""});
        }
        else if (index >= kKbFirst && index < kKbFirst + kKbCount && kbOpen_.load())
            key(index - kKbFirst);
    }

    void key(int k) // mutex_ held
    {
        const int chars = (int)sizeof kKbChars - 1;
        if (k <= chars) // a character or space
        {
            if ((int)kbName_.size() >= kFavNameMax) return;
            char c = k < chars ? kKbChars[k] : ' ';
            if (c >= 'A' && c <= 'Z')
            {
                const bool capital = kbName_.empty() || kbName_.back() == ' '; // SHIFT flips the next letter
                if (capital == shift_) c = (char)(c - 'A' + 'a');
                shift_ = false;
            }
            kbName_ += c;
        }
        else if (k == chars + 1) { if (!kbName_.empty()) kbName_.pop_back(); }
        else if (k == chars + 2) shift_ = !shift_;
        else if (k == chars + 3) kbOpen_.store(false); // CANCEL
        else if (k == chars + 4)                       // SAVE
        {
            std::string name = kbName_;
            while (!name.empty() && name.back() == ' ') name.pop_back();
            if (name.empty()) name = "User";
            changes_.push_back({true, -1, name, kbState_});
            kbOpen_.store(false);
        }
        kbDirty_.store(true);
    }

    void change(const Change& c) // worker
    {
        std::lock_guard<std::mutex> file(UserPresets::lock());
        user_.load();
        int slot = -1;
        if (c.save)
        {
            for (int i = 0; i < kFavSlots && slot < 0; ++i)
                if (user_.slots[(size_t)i].used() && !strcasecmp(user_.slots[(size_t)i].name.c_str(), c.name.c_str())) slot = i;
            for (int i = 0; i < kFavSlots && slot < 0; ++i)
                if (!user_.slots[(size_t)i].used()) slot = i;
            if (slot >= 0) user_.slots[(size_t)slot] = {c.name, c.state};
        }
        else if (user_.slots[(size_t)c.slot].name == c.name) // still the preset that was picked
            user_.slots[(size_t)c.slot] = UserPreset();
        user_.save();
        stamp_ = user_.stamp();
        std::lock_guard<std::mutex> g(mutex_);
        names_ = user_.slots; // (what we meant to write, also when the drive refused)
        nameProgramsLocked();
        if (c.save && slot >= 0) currentProgram_ = kFactory + slot; // the new preset is the picked one
        display_ = true;
    }

    void reloadPresets()
    {
        std::lock_guard<std::mutex> file(UserPresets::lock());
        reloadLocked();
    }

    void reloadLocked() // UserPresets::lock() held
    {
        user_.load();
        stamp_ = user_.stamp();
        std::lock_guard<std::mutex> g(mutex_);
        names_ = user_.slots;
        nameProgramsLocked();
    }

    void nameProgramsLocked()
    {
        for (int i = 0; i < kFavSlots; ++i)
        {
            char number[16];
            std::snprintf(number, sizeof number, "U%02d ", i + 1);
            programs_[(size_t)(kFactory + i)].name = number + (names_[(size_t)i].used() ? names_[(size_t)i].name : std::string("--"));
        }
    }

    std::string currentName() // mutex_ held
    {
        const int p = currentProgram();
        if (p >= 0 && p < kFactory) return kFactoryPresets[p].name;
        if (p >= kFactory && p < kFactory + kFavSlots) return names_[(size_t)(p - kFactory)].name;
        return "";
    }

    // The sound as it is, as a preset holds it: "key=value;..." in units and labels.
    std::string presetState() const
    {
        char buf[kStateKeys];
        int n = 0;
        for (int i = 0; i < NPARAMS && n < kStateKeys - 64; ++i)
        {
            if (!(kPresetParams >> i & 1)) continue;
            const param_t& p = PARAMS[i];
            if (p.nopts)
                n += std::snprintf(buf + n, sizeof buf - (size_t)n, "%s=%s;", p.key,
                                   p.opts[std::min(std::max((int)std::lround(get(i)), 0), p.nopts - 1)]);
            else
                n += std::snprintf(buf + n, sizeof buf - (size_t)n, "%s=%g;", p.key, (double)get(i));
        }
        return std::string(buf, (size_t)n);
    }

    // Every preset parameter takes the preset's value, or its default where the preset has none.
    void applyPreset(const std::string& state)
    {
        float value[NPARAMS];
        for (int i = 0; i < NPARAMS; ++i) value[i] = param(i).def;
        forFields(state.c_str(), state.c_str() + state.size(), [&](int i, float plain) { value[i] = plain; });
        uint64_t bits = 0;
        for (int i = 0; i < NPARAMS; ++i)
            if (kPresetParams >> i & 1)
            {
                set(i, value[i]);
                bits |= 1ull << i;
            }
        notify_.fetch_or(bits);
    }

    // "key=value;..." between s and end: f(parameter, plain value) for each field that parses.
    template <class F> static void forFields(const char* s, const char* end, F f)
    {
        while (s < end)
        {
            const char* semi = static_cast<const char*>(std::memchr(s, ';', (size_t)(end - s)));
            if (!semi) break;
            const char* eq = static_cast<const char*>(std::memchr(s, '=', (size_t)(semi - s)));
            if (!eq) break;
            char key[64], value[64];
            float plain = 0;
            if (copyField(key, s, eq) && copyField(value, eq + 1, semi))
            {
                const int i = parseField(key, value, plain);
                if (i >= 0) f(i, plain);
            }
            s = semi + 1;
        }
    }

    static uint64_t allBits() { return NPARAMS == 64 ? ~0ull : (1ull << NPARAMS) - 1; }

    // Where a switch lands, in positions (the 1.x wrapper's rule): a value on a position is a button, a preset or
    // automation; between positions it is a Q-Link, wheel or drag move, rounded the way it is moving.
    static float settle(float pos, float cur, float last)
    {
        if (std::fabs(pos - std::round(pos)) <= 0.001f) return std::round(pos);
        const float dir = (last >= 0 && std::fabs(pos - last) < 0.5f) ? pos - last : pos - cur;
        if (dir == 0) return std::round(cur);
        return dir > 0 ? std::ceil(pos - 0.001f) : std::floor(pos + 0.001f);
    }

    void applyPending()
    {
        const uint64_t bits = pending_.exchange(0, std::memory_order_acquire);
        if (!bits) return;
        for (int i = 0; i < NPARAMS; ++i)
            if (bits >> i & 1) engine_->vals[i] = get(i); // a knob in its units, a switch as its position
        engine_->apply();
    }

    // CC 20-35 (the 1.0.2 first tab's Q-Links) and NRPN n = parameter n, as the 1.x wrapper; everything else is the
    // engine's (notes, CC 65 slide, CC 120 / 123).
    void handleMidi(const mpc::MidiEvent& e)
    {
        if (e.size >= 3 && e.status() == 0xB0 && handleController(e.data[1] & 127, e.data[2] & 127)) return;
        midi(engine_, e.data, e.size);
    }

    bool handleController(int cc, int value)
    {
        const int mapped = (int)(sizeof kCc20 / sizeof kCc20[0]);
        if (cc >= 20 && cc < 20 + mapped) { setFromController(kCc20[cc - 20], value / 127.0f); return true; }
        if (cc == 99) { nrpn_ = (value << 7) | (nrpn_ >= 0 ? nrpn_ & 127 : 0); return true; }
        if (cc == 98) { nrpn_ = (nrpn_ >= 0 ? nrpn_ & ~127 : 0) | value; return true; }
        if (cc == 101 || cc == 100) { nrpn_ = -1; return false; } // an RPN: not ours
        if (nrpn_ >= 0 && nrpn_ < NPARAMS && cc == 6)
        {
            nrpnCoarse_ = value;
            setFromController(nrpn_, value / 127.0f);
            return true;
        }
        if (nrpn_ >= 0 && nrpn_ < NPARAMS && cc == 38)
        {
            setFromController(nrpn_, (nrpnCoarse_ * 128 + value) / 16383.0f);
            return true;
        }
        return false;
    }

    void setFromController(int index, float norm)
    {
        const int top = PARAMS[index].nopts - 1;
        if (top > 0) norm = std::round(norm * (float)top) / (float)top; // a switch takes the nearest position
        setNormalised(index, norm);
        report_ |= 1ull << index;
    }

    // As the 1.x wrapper: the host hears of controller changes from the audio thread, at most every kReportFrames.
    void reportControllers(int frames)
    {
        if ((reportWait_ -= frames) > 0) return;
        reportWait_ = 0;
        if (!report_) return;
        const uint64_t bits = report_;
        report_ = 0;
        reportWait_ = kReportFrames;
        for (int i = 0; i < NPARAMS; ++i)
            if (bits >> i & 1) notifyHostParameterChanged(i);
    }

    static bool copyField(char (&dst)[64], const char* from, const char* to)
    {
        const size_t n = (size_t)(to - from);
        if (n >= sizeof dst) return false;
        std::memcpy(dst, from, n);
        dst[n] = '\0';
        return true;
    }

    // The parameter a field names and its plain value, or -1.
    static int parseField(const char* key, const char* value, float& plain)
    {
        const int i = keyIndex(key);
        if (i < 0) return -1;
        const param_t& p = PARAMS[i];
        if (p.nopts)
        {
            for (int o = 0; o < p.nopts; ++o)
                if (!strcasecmp(value, p.opts[o])) { plain = (float)o; return i; }
            return -1;
        }
        char* rest = nullptr;
        const float v = std::strtof(value, &rest);
        if (rest == value || !std::isfinite(v)) return -1;
        plain = std::min(std::max(v, p.min), p.max);
        return i;
    }

    Inst* engine_ = nullptr;
    std::atomic<uint64_t> pending_{0}; // parameters the engine has not taken yet
    std::atomic<int> position_[NPARAMS] = {};  // a switch's position, and
    std::atomic<float> lastPos_[NPARAMS] = {}; // where the host last put it (settle())
    // audio thread only
    int nrpn_ = -1, nrpnCoarse_ = 0;
    uint64_t report_ = 0;
    int reportWait_ = 0;
    // presets
    UserPresets user_;                // UserPresets::lock()
    unsigned long long stamp_ = 0;    // UserPresets::lock(): the file as last read
    std::mutex mutex_;                // the names, the program names, the keyboard's text, the queued changes
    std::mutex tickMutex_;            // one worker pass at a time
    std::vector<UserPreset> names_;   // mutex_
    std::vector<Change> changes_;     // mutex_
    std::string kbName_, kbState_;    // mutex_: the name being typed, the sound SAVE took
    bool shift_ = false;              // mutex_
    long long lastFire_[kLocals] = {};  // mutex_
    std::atomic<bool> held_[kLocals] = {}, release_[kLocals] = {};
    std::atomic<bool> kbOpen_{false}, kbDirty_{false}, loading_{false}, quit_{false};
    std::atomic<long long> ignoreUntil_{0};
    std::atomic<uint64_t> notify_{0}; // parameters a preset set, to tell the host
    std::thread worker_;
    bool display_ = false;            // worker
    long long lastDisplay_ = 0;       // worker
    int counter_ = 0, ticks_ = 0;     // worker
};

// The entry is MPC_PLUGIN_ENTRY's, with some calls taken first: effSetChunk (a chunk that is not the framework's
// "MPCP" is a 1.0.x state), effSetProgram (loads the preset), and the program names (the worker renames them).
namespace {
VstIntPtr acidDispatcher(AEffect* e, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
{
    Acid303Plugin* p = static_cast<Acid303Plugin*>(e->object);
    if (p && opcode == effSetChunk && ptr && value > 0)
    {
        p->stateLoading(true);
        const VstIntPtr r = value >= 4 && std::memcmp(ptr, "MPCP", 4) == 0
                                ? mpc::detail::dispatcher(e, opcode, index, value, ptr, opt)
                                : (p->loadLegacy(static_cast<const char*>(ptr), (size_t)value) ? 1 : 0);
        p->stateLoading(false);
        return r;
    }
    if (p && opcode == effSetProgram)
    {
        int before;
        {
            std::lock_guard<std::mutex> g(p->namesMutex());
            before = p->currentProgram();
            mpc::detail::dispatcher(e, opcode, index, value, ptr, opt);
        }
        p->programPicked((int)value, before);
        return 0;
    }
    if (p && (opcode == effGetProgram || opcode == effGetProgramName || opcode == effGetProgramNameIndexed))
    {
        std::lock_guard<std::mutex> g(p->namesMutex());
        return mpc::detail::dispatcher(e, opcode, index, value, ptr, opt);
    }
    return mpc::detail::dispatcher(e, opcode, index, value, ptr, opt);
}
} // namespace

#ifdef AC_TEST
#define AC_PLUGIN(e) static_cast<Acid303Plugin*>((e)->object)->dbgEngine()
extern "C" MPC_EXPORT float ac_dbg_value(AEffect* e, int i) { return AC_PLUGIN(e).vals[i]; }
extern "C" MPC_EXPORT int ac_dbg_asleep(AEffect* e) { return AC_PLUGIN(e).asleep; }
extern "C" MPC_EXPORT int ac_dbg_rate(AEffect* e) { return AC_PLUGIN(e).hostRate; }
extern "C" MPC_EXPORT int ac_dbg_held(AEffect* e) { return AC_PLUGIN(e).nHeld; }
extern "C" MPC_EXPORT int ac_dbg_slide(AEffect* e) { return AC_PLUGIN(e).lines.slide; }
extern "C" MPC_EXPORT void ac_dbg_tick(AEffect* e) { static_cast<Acid303Plugin*>(e->object)->tick(true); }
extern "C" MPC_EXPORT void ac_dbg_no_guards(AEffect* e) { static_cast<Acid303Plugin*>(e->object)->dbgNoGuards(); }
extern "C" MPC_EXPORT int ac_dbg_presets(AEffect* e) { return static_cast<Acid303Plugin*>(e->object)->dbgUserPresets(); }
#endif

extern "C" MPC_EXPORT AEffect* VSTPluginMain(audioMasterCallback host)
{
    if (host != nullptr && host(nullptr, audioMasterVersion, 0, 0, nullptr, 0.0f) == 0) return nullptr; // host is VST1 only
    Acid303Plugin* plugin = new Acid303Plugin();
    AEffect* e = mpc::detail::createEffect(plugin, host);
    if (e)
    {
        e->dispatcher = acidDispatcher;
#ifndef AC_TEST
        plugin->startWorker();
#endif
    }
    return e;
}
