// Offline test of the de-click engine (no JUCE, no DAW needed).
//   Build:  cmake --build build --target mdc_dsp_test      Run: ./build/mdc_dsp_test [out_dir]
// It makes a synthetic voice-over take (voiced vowels with pitch pulses, "s"/"t" consonants, room noise),
// adds mouth clicks and smacks at known places, runs the declicker and reports:
//   - how many clicks were caught, how much of the click energy was removed
//   - how much the clean voice was changed (false repairs)
//   - CPU use (how much faster than real time) and the latency
// With an output folder it also writes clean / clicky / processed / removed WAV files to listen to.
#define MDC_DEBUG_LOG 1
#include "../Source/Dsp.h"
#include "TestSignals.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <cstdlib>

namespace
{
using namespace mdctest;

struct Result { int caught = 0, total = 0; double clickRemovedDb = 0, voiceChangeDb = -200, snrIn = 0, snrOut = 0, speed = 0; uint32_t repairs = 0, skipped = 0; };

Result run (int fs, float sens, float widen, int block, const std::string& outDir, bool verbose)
{
    auto clean = makeVoice (fs, 20.0, 7);
    auto dirty = clean;
    auto clicks = addClicks (dirty, fs, 11, 60);

    mdc::Declicker dc;
    dc.prepare (fs, 1);
    mdc::Params p; p.sensitivity = sens; p.widening = widen; p.frequency = 2500.0f;
    std::vector<float> out = dirty;
    const auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < (int) out.size(); i += block)
    {
        float* ch[1] = { out.data() + i };
        dc.process (ch, 1, std::min (block, (int) out.size() - i), p);
    }
    const auto t1 = std::chrono::high_resolution_clock::now();
    const int L = dc.getLatency();
    // undo the plugin latency for comparison
    std::vector<float> aligned (out.size(), 0.0f);
    for (size_t i = 0; i + (size_t) L < out.size(); ++i) aligned[i] = out[i + (size_t) L];

    Result r;
    r.total = (int) clicks.size();
    std::vector<char> inClick (out.size(), 0);
    double clickE = 0, clickLeft = 0;
    for (const auto& c : clicks)
    {
        const int a = c.pos - 16, b = c.pos + c.len + 16;
        for (int i = std::max (0, c.pos - fs / 200); i < std::min ((int) out.size(), c.pos + c.len + fs / 200); ++i) inClick[(size_t) i] = 2;
        
        double e0 = 0, e1 = 0;
        for (int i = std::max (0, a); i < std::min ((int) out.size(), b); ++i)
        {
            const double d0 = dirty[(size_t) i] - clean[(size_t) i], d1 = aligned[(size_t) i] - clean[(size_t) i];
            e0 += d0 * d0; e1 += d1 * d1;
        }
        clickE += e0; clickLeft += e1;
        if (e1 < 0.25 * e0) ++r.caught;
        if (std::getenv ("MDC_E") && verbose) std::printf ("  click @%7d  e0 %.2e  e1 %.2e\n", c.pos, e0, e1);                 // at least 6 dB of that click removed
    }
    r.clickRemovedDb = 10.0 * std::log10 (clickLeft / clickE);
    // voice change outside the clicks (false repairs)
    double vE = 0, vD = 0, nE = 0, nIn = 0, nOut = 0;
    for (size_t i = 0; i + (size_t) L < out.size(); ++i)
    {
        const double d0 = dirty[i] - clean[i], d1 = aligned[i] - clean[i];
        nE += (double) clean[i] * clean[i]; nIn += d0 * d0; nOut += d1 * d1;
        if (! inClick[i]) { vE += (double) clean[i] * clean[i]; vD += d1 * d1; }
    }
    r.voiceChangeDb = 10.0 * std::log10 ((vD + 1e-20) / vE);
    r.snrIn = 10.0 * std::log10 (nE / nIn);
    r.snrOut = 10.0 * std::log10 (nE / nOut);
    const double secs = std::chrono::duration<double> (t1 - t0).count();
    r.speed = ((double) out.size() / fs) / secs;
    r.repairs = dc.clicksRepaired.load(); r.skipped = dc.regionsSkipped.load();

    if (verbose)
        std::printf ("fs %6d  sens %.2f  widen %.2f  block %4d | latency %3d smp (%.2f ms) | caught %2d/%2d  click energy %6.1f dB  "
                     "voice change %6.1f dB  SNR %5.1f -> %5.1f dB | repairs %3u skipped %3u | %5.0fx real time (mono)\n",
                     fs, sens, widen, block, L, 1000.0 * L / fs, r.caught, r.total, r.clickRemovedDb, r.voiceChangeDb,
                     r.snrIn, r.snrOut, r.repairs, r.skipped, r.speed);
    if (std::getenv ("MDC_LIST") && verbose)
        for (const auto& c : clicks)
        {
            std::printf ("  click @%7d len %3d :", c.pos, c.len);
            for (const auto& e : dc.log) if (e.e >= c.pos - 200 && e.s <= c.pos + c.len + 200) std::printf (" [%+d..%+d kind %d score %.0f]", (int) (e.s - c.pos), (int) (e.e - c.pos), e.why, (double) e.score);
            std::printf ("\n");
        }

    if (! outDir.empty())
    {
        std::vector<float> removed (out.size());
        for (size_t i = 0; i < out.size(); ++i) removed[i] = dirty[i] - aligned[i];
        writeWav (outDir + "/1_clean.wav", clean, fs);
        writeWav (outDir + "/2_with_clicks.wav", dirty, fs);
        writeWav (outDir + "/3_declicked.wav", aligned, fs);
        writeWav (outDir + "/4_removed.wav", removed, fs);
    }
    return r;
}

// Voice with no clicks at all: how much does the plugin touch it?
double cleanOnly (int fs, float sens)
{
    auto clean = makeVoice (fs, 20.0, 3);
    mdc::Declicker dc; dc.prepare (fs, 1);
    mdc::Params p; p.sensitivity = sens;
    auto out = clean;
    float* ch[1] = { out.data() };
    dc.process (ch, 1, (int) out.size(), p);
    const int L = dc.getLatency();
    double e = 0, d = 0;
    for (size_t i = 0; i + (size_t) L < out.size(); ++i) { e += (double) clean[i] * clean[i]; const double q = out[i + (size_t) L] - clean[i]; d += q * q; }
    std::printf ("clean voice, sens %.2f: %3u repairs in 20 s, change %6.1f dB\n", sens, dc.clicksRepaired.load(), 10.0 * std::log10 ((d + 1e-20) / e));
    return 10.0 * std::log10 ((d + 1e-20) / e);
}
}

int main (int argc, char** argv)
{
    const std::string outDir = argc > 1 ? argv[1] : "";
    int fails = 0;
    std::printf ("AMS M-D-Click DSP test\n");
    for (float s : { 0.25f, 0.5f, 0.75f, 1.0f })
        run (48000, s, 0.3f, 256, "", true);
    for (int fs : { 44100, 96000 })
        run (fs, 0.5f, 0.3f, 512, "", true);
    run (48000, 0.5f, 0.3f, 32, "", true);            // tiny DAW buffer
    cleanOnly (48000, 1.0f);
    if (const double v = cleanOnly (48000, 0.5f); v > -38.0) { std::printf ("FAIL: clean voice changed too much (%.1f dB)\n", v); ++fails; }

    const auto r = run (48000, 0.5f, 0.3f, 256, outDir, false);
    if (r.caught < r.total * 7 / 10) { std::printf ("FAIL: caught only %d of %d clicks\n", r.caught, r.total); ++fails; }
    if (r.speed < 50.0) { std::printf ("FAIL: too slow (%.0fx real time)\n", r.speed); ++fails; }

    // latency must be identical for any block size, and output must be bit-exact delayed input when nothing is caught
    {
        mdc::Declicker dc; dc.prepare (48000, 2);
        std::vector<float> a (48000), b (48000);
        std::mt19937 rng (5); std::normal_distribution<float> N (0, 0.001f);
        for (auto& v : a) v = N (rng);
        b = a;
        auto ia = a;
        float* ch[2] = { a.data(), b.data() };
        mdc::Params p; p.sensitivity = 0.0f;
        dc.process (ch, 2, 48000, p);
        const int L = dc.getLatency();
        int bad = 0;
        for (int i = L; i < 48000; ++i) if (a[(size_t) i] != ia[(size_t) (i - L)] && dc.clicksRepaired.load() == 0) ++bad;
        if (bad) { std::printf ("FAIL: pass-through is not a clean delay (%d samples differ)\n", bad); ++fails; }
    }
    // the output must not depend on the block size
    {
        auto v = makeVoice (48000, 10.0, 9); addClicks (v, 48000, 4, 30);
        auto render = [&v] (int block)
        {
            mdc::Declicker dc; dc.prepare (48000, 1); mdc::Params p; auto o = v;
            for (size_t i = 0; i < o.size(); i += (size_t) block) { float* ch[1] = { o.data() + i }; dc.process (ch, 1, (int) std::min ((size_t) block, o.size() - i), p); }
            return o;
        };
        const auto a = render (1), b = render (480), c = render (4096);
        if (a != b || a != c) { std::printf ("FAIL: output depends on the block size\n"); ++fails; }
    }
    // phase: every sample that is not part of a repair is the input, bit for bit
    {
        auto v = makeVoice (48000, 20.0, 9); addClicks (v, 48000, 4, 30);
        mdc::Declicker dc; dc.prepare (48000, 1); mdc::Params p; auto o = v;
        float* ch[1] = { o.data() }; dc.process (ch, 1, (int) o.size(), p);
        const int L = dc.getLatency(), blend = mdc::msToSamples (48000, mdc::kBlendMs);
        std::vector<char> rep (v.size(), 0);
        for (const auto& e : dc.log) for (int64_t i = std::max<int64_t> (0, e.s - blend); i <= std::min<int64_t> ((int64_t) v.size() - 1, e.e + blend); ++i) rep[(size_t) i] = 1;
        int bad = 0;
        for (size_t i = 0; i + (size_t) L < v.size(); ++i) if (! rep[i] && o[i + (size_t) L] != v[i]) ++bad;
        std::printf ("outside the repairs: %d samples differ from the input\n", bad);
        if (bad) { std::printf ("FAIL: audio outside the repairs was changed\n"); ++fails; }
    }
    // steady noise (a breath, a noisy room) has no clicks in it
    for (float level : { 1e-4f, 1e-2f })
    {
        mdc::Declicker dc; dc.prepare (48000, 1); mdc::Params p; p.sensitivity = 0.75f;
        std::mt19937 rng (1); std::normal_distribution<float> N (0, level);
        std::vector<float> v (48000 * 20); for (auto& x : v) x = N (rng);
        float* ch[1] = { v.data() }; dc.process (ch, 1, (int) v.size(), p);
        if (dc.clicksRepaired.load() > 1) { std::printf ("FAIL: %u clicks found in plain noise\n", dc.clicksRepaired.load()); ++fails; }
    }
    // changing every setting while running, in stereo, stays finite and bounded
    {
        auto l = makeVoice (48000, 10.0, 2), r = l; addClicks (l, 48000, 3, 30);
        mdc::Declicker dc; dc.prepare (48000, 2); mdc::Params p; std::mt19937 rng (3);
        float peak = 0;
        for (int i = 0; i + 128 <= (int) l.size(); i += 128)
        {
            if (i % 2048 == 0) { p.link = rng() & 1; p.frequency = 800.0f + (float) (rng() % 7200); p.sensitivity = (float) (rng() % 101) / 100.0f; p.widening = (float) (rng() % 101) / 100.0f; }
            float* ch[2] = { l.data() + i, r.data() + i }; dc.process (ch, 2, 128, p);
        }
        for (float x : l) peak = std::isfinite (x) ? std::max (peak, std::abs (x)) : 1e9f;
        if (peak > 4.0f) { std::printf ("FAIL: output out of bounds (%.2f)\n", (double) peak); ++fails; }
    }
    std::printf (fails ? "\n%d test(s) FAILED\n" : "\nall tests passed\n", fails);
    return fails ? 1 : 0;
}
