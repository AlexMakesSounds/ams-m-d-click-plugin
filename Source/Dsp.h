#pragma once
// AMS M-D-Click: mouth de-click engine. Plain C++ (no JUCE), so it can be tested on its own.
//
// How it works:
//   1. Listen.  The signal is split into half-octave bands from FREQUENCY upwards, plus one low
//      "voice body" band. Each band's level is stored every 0.25 ms.
//   2. Detect.  Every moment is compared with what happens on BOTH sides of it (12 ms back, 12 ms ahead):
//        - the voice's pitch pulses repeat, so the neighbours are about as loud: not a click;
//        - a consonant or a word start keeps going afterwards: not a click;
//        - a mouth click stands alone, above the loudest neighbour on either side: a click.
//      Outside the voice (pauses, breaths, closed-mouth gaps) a second test compares with the average
//      level around instead, so a cluster of clicks cannot hide each other, and longer lip smacks are found.
//      SENSITIVITY moves all thresholds together.
//   3. Repair.  The click's exact extent is measured and that stretch is rebuilt from the audio on both
//      sides (least-squares interpolation), with matching room noise, so no "hole" is left in a pause.
//      Inside the voice only the bands the click lives in are replaced; everything below is untouched.
// Everything outside a repair is the input, sample for sample (only delayed), so there is no phase shift.
// The delay is fixed and reported to the DAW. No memory is allocated while audio runs.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace mdc
{
constexpr int kOrder      = 20;     // prediction order
constexpr int kMaxCh      = 2;
constexpr int kRingSize   = 16384;  // per-channel history (power of two), enough for 192 kHz
constexpr int kRingMask   = kRingSize - 1;

// timing. The detector works on frames of 0.25 ms.
constexpr double kFrameMs     = 0.25;
constexpr int    kNumBands    = 8;     // half-octave detector bands, from FREQUENCY up (those above 21.5 kHz are left out)
constexpr int    kHist        = 256;   // frames of history (power of two)
constexpr int    kNear        = 8;     // 2 ms: closer than this belongs to the click itself
constexpr int    kFar         = 48;    // 12 ms: how far both sides are compared (one pitch period down to 83 Hz)
constexpr int    kAvgNear     = 16;    // 4 ms: inner edge for the average level around (leaves room for smacks)
constexpr int    kShort       = 20;    // 5 ms: shorter look-ahead for a click just before a word
constexpr int    kPick        = 4;     // 1 ms: of several hits this close, only the clearest counts
constexpr int    kAlign       = 4;     // frames reserved for lining up the band filters
constexpr int    kMaxBefore   = 10;    // longest stretch of a click before / after its peak, in frames
constexpr int    kMaxAfter    = 30;
constexpr int    kVoiceBefore = 6;     // the same inside the voice, where a repair must stay short
constexpr int    kVoiceAfter  = 9;
constexpr double kPadMinMs    = 0.10;  // always widen a little
constexpr double kPadMaxMs    = 0.75;  // WIDENING at 100 %
constexpr double kBlendMs     = 1.0;   // a repair blends into the audio over this much on each side
constexpr double kRepairWinMs = 9.0;   // repair model window, taken just before each click
constexpr float  kBandCap     = 15.0f; // one band alone can add this much (dB) to the score

inline int msToSamples (double fs, double ms) { return std::max (1, (int) std::lround (fs * ms / 1000.0)); }

// Latency in samples: the look-ahead, plus the longest stretch a click can reach back from its peak.
inline int latencySamples (double fs)
{
    return (kFar + kPick + kAlign + kMaxBefore + 2) * msToSamples (fs, kFrameMs) + msToSamples (fs, kPadMaxMs) + msToSamples (fs, kBlendMs) + 8;
}

struct Params
{
    float sensitivity = 0.5f;   // 0..1
    float frequency   = 2500.f; // Hz, detector high-pass
    float widening    = 0.3f;   // 0..1
    float reduction   = 1.0f;   // 0..1
    bool  listen      = false;  // output only what is removed
    bool  link        = true;   // stereo: one detector for both channels
    bool  bypass      = false;  // output the (delayed) input untouched; the delay stays, so the DAW stays in sync
};

// Sensitivity 0..1 -> factor on every threshold (2.2x .. 1x at 50 % .. 0.45x)
inline float thresholdFactor (float sens) { return std::pow (2.2f, 1.0f - 2.0f * std::clamp (sens, 0.0f, 1.0f)); }

//------------------------------------------------------------------------------
// Levinson-Durbin: autocorrelation r[0..p] -> predictor a[1..p] with x[n] ~ sum a[k] x[n-k].
// Returns false when the signal is too quiet to model.
inline bool levinson (const double* r, int p, double* a)
{
    for (int i = 0; i <= p; ++i) a[i] = 0.0;
    double err = r[0];
    if (! (err > 1e-14)) return false;
    double tmp[kOrder + 1];
    for (int i = 1; i <= p; ++i)
    {
        double acc = r[i];
        for (int j = 1; j < i; ++j) acc -= a[j] * r[i - j];
        const double k = acc / err;
        if (! std::isfinite (k) || std::abs (k) >= 1.0) return i > 1;
        for (int j = 1; j < i; ++j) tmp[j] = a[j] - k * a[i - j];
        for (int j = 1; j < i; ++j) a[j] = tmp[j];
        a[i] = k;
        err *= (1.0 - k * k);
        if (err <= 0.0) return true;
    }
    return true;
}

// Windowed autocorrelation of `n` samples ending just before absolute sample `end`, read from a ring.
// Adds a tiny noise floor and lag window so the model is always stable.
// `buf` is scratch space of at least n doubles.
inline bool fitModel (const float* ring, int64_t end, int n, const float* window, double* a, double* buf)
{
    for (int i = 0; i < n; ++i) buf[i] = (double) ring[(end - n + i) & kRingMask] * (double) window[i];
    double r[kOrder + 1];
    for (int k = 0; k <= kOrder; ++k)
    {
        double s = 0.0;
        for (int i = k; i < n; ++i) s += buf[i] * buf[i - k];
        r[k] = s;
    }
    if (r[0] < 1e-12) return false;
    r[0] *= 1.0001;                                       // white-noise correction
    for (int k = 1; k <= kOrder; ++k) r[k] *= std::exp (-0.5 * std::pow (0.0035 * k, 2.0)); // lag window
    if (! levinson (r, kOrder, a)) return false;
    double g = 1.0;
    for (int k = 1; k <= kOrder; ++k) { g *= 0.996; a[k] *= g; }  // bandwidth expansion
    return true;
}

//------------------------------------------------------------------------------
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void setHighPass (double fs, double f, double q = 0.707)
    {
        f = std::clamp (f, 20.0, fs * 0.45);
        const double w = 2.0 * 3.14159265358979 * f / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q), n = 1.0 + al;
        b0 = (float) ((1.0 + c) * 0.5 / n); b1 = (float) (-(1.0 + c) / n); b2 = b0;
        a1 = (float) (-2.0 * c / n); a2 = (float) ((1.0 - al) / n);
    }
    void setLowPass (double fs, double f, double q = 0.707)
    {
        f = std::clamp (f, 20.0, fs * 0.45);
        const double w = 2.0 * 3.14159265358979 * f / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q), n = 1.0 + al;
        b0 = (float) ((1.0 - c) * 0.5 / n); b1 = (float) ((1.0 - c) / n); b2 = b0;
        a1 = (float) (-2.0 * c / n); a2 = (float) ((1.0 - al) / n);
    }
    void setBandPass (double fs, double f, double q)      // 0 dB at the centre
    {
        const double w = 2.0 * 3.14159265358979 * f / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q), n = 1.0 + al;
        b0 = (float) (al / n); b1 = 0.0f; b2 = -b0;
        a1 = (float) (-2.0 * c / n); a2 = (float) ((1.0 - al) / n);
    }
    float process (float x)
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() { z1 = z2 = 0; }
};

//------------------------------------------------------------------------------
// One detector: band levels every 0.25 ms, and the decision "is this frame a click".
// With Stereo Link one of these listens to both channels (the louder one counts, per band).
struct Detector
{
    static constexpr int kBands = kNumBands + 1;            // the last one is the low "voice body" band
    struct Bank { std::array<Biquad, kBands> s1, s2; std::array<float, kBands> acc {}; };
    std::array<Bank, kMaxCh> bank {};
    std::array<std::array<float, kHist>, kBands> lev {};    // level in dB, 0.5 ms windows, by frame
    std::array<float, kBands> last {};
    std::array<int, kBands> align {};                       // frames to hold a band back, so all line up
    std::array<double, kNumBands> edge {};                  // lower edge of each band, Hz
    int used = kNumBands;                                   // bands below Nyquist
    float lowRef = -25.0f;                                  // loudest recent voice body
    float hfRef = -35.0f, hfFloor = -60.0f, hfAvg = -60.0f; // upper bands: loudest recent level, quietest recent average

    void setup (double fs, double freq, int frameS)
    {
        used = 0;
        std::array<double, kBands> delay {};
        for (int b = 0; b < kBands; ++b)
        {
            const bool low = b == kNumBands;
            const double f0 = low ? 150.0 : freq * std::pow (2.0, 0.5 * b), f1 = low ? 1200.0 : f0 * std::sqrt (2.0);
            if (! low)
            {
                edge[(size_t) b] = f0;
                if (f1 <= std::min (21500.0, fs * 0.47)) used = b + 1;
            }
            const double fc = std::min (std::sqrt (f0 * f1), fs * 0.45), q = fc / (f1 - f0);
            for (auto& k : bank) { k.s1[(size_t) b].setBandPass (fs, fc, q * 0.8); k.s2[(size_t) b] = k.s1[(size_t) b]; }
            // where the energy of an impulse comes out
            Biquad t1 = bank[0].s1[(size_t) b], t2 = t1;
            t1.reset(); t2.reset();
            double e = 1e-20, m = 0.0;
            for (int i = 0; i < 16 * frameS; ++i) { const double v = t2.process (t1.process (i == 0 ? 1.0f : 0.0f)); e += v * v; m += i * v * v; }
            delay[(size_t) b] = m / e;
        }
        for (int b = 0; b < kBands; ++b)
            align[(size_t) b] = std::clamp ((int) std::lround ((delay[0] - delay[(size_t) b]) / frameS), 0, kAlign);
        align[kNumBands] = 0;
        baseDelay = (int) std::lround (delay[0]);
    }

    void reset()
    {
        for (auto& k : bank) { for (auto& f : k.s1) f.reset(); for (auto& f : k.s2) f.reset(); k.acc.fill (0.0f); }
        for (auto& l : lev) l.fill (-110.0f);
        last.fill (0.0f); lowRef = -25.0f; hfRef = -35.0f; hfFloor = hfAvg = -60.0f;
        recent.fill ({});
    }

    void feed (int ch, float x)
    {
        auto& k = bank[(size_t) ch];
        for (size_t b = 0; b < (size_t) kBands; ++b)
        {
            const float v = k.s2[b].process (k.s1[b].process (x));
            k.acc[b] += v * v;
        }
    }

    // closes frame number `f`, made of channels [c0, c1)
    void endFrame (int64_t f, int c0, int c1, int frameS)
    {
        for (size_t b = 0; b < (size_t) kBands; ++b)
        {
            float e = 0.0f;
            for (int c = c0; c < c1; ++c) { e = std::max (e, bank[(size_t) c].acc[b]); bank[(size_t) c].acc[b] = 0.0f; }
            const float db = 10.0f * std::log10 ((e + last[b]) / (float) (2 * frameS) + 1e-11f);
            last[b] = e;
            lev[b][(size_t) ((f + align[b]) & (kHist - 1))] = db;
        }
        const float lo = at (kNumBands, f);
        lowRef = std::max (std::max (lo, -45.0f), lowRef - 0.000125f);    // falls 0.5 dB per second, so a long pause changes little
        const float hf = upper (f);
        hfRef = std::max (std::max (hf, -60.0f), hfRef - 0.000125f);
        hfAvg += 0.03f * (hf - hfAvg);
        hfFloor = std::min (hfAvg, hfFloor + 0.001f);
    }

    float upper (int64_t f) const { float m = -200.0f; for (int b = 1; b < used; ++b) m = std::max (m, at (b, f)); return m; }
    float at (int b, int64_t f) const { return lev[(size_t) b][(size_t) (f & (kHist - 1))]; }
    float maxOf (int b, int64_t f0, int64_t f1) const { float m = -200.0f; for (int64_t f = f0; f <= f1; ++f) m = std::max (m, at (b, f)); return m; }
    float avgOf (int b, int64_t f0, int64_t f1) const { float m = 0.0f; for (int64_t f = f0; f <= f1; ++f) m += at (b, f); return m / (float) (f1 - f0 + 1); }

    struct Hit
    {
        int kind = 0;                 // 0 none, 1 stands above both sides, 2 above the average around, 3 just before a word
        bool voiced = false;
        bool pause = false;           // well away from any speech
        float score = 0;              // dB summed over the bands
        float strength = 0;           // score / threshold; 1 or more is a click
        int64_t first = 0, last = 0;  // frames
        double lowEdge = 0;           // lowest frequency the click reaches
        std::array<float, kNumBands> excess {}, around {};
    };
    std::array<Hit, 16> recent {};

    // How click-like is frame c? Needs frames up to c + kFar.
    Hit rate (int64_t c, float factor) const
    {
        Hit h;
        float sBoth = 0, sAvg = 0, sShort = 0, rise = 0, riseShort = 0, riseMax = -200.0f, overL = 0, overR = 0, aloneL = 0, aloneR = 0, sTop = 0;
        std::array<float, kNumBands> exc {}, excA {};
        for (int b = 0; b < used; ++b)
        {
            const float e = at (b, c);
            const float aL = avgOf (b, c - kFar, c - kAvgNear), aR = avgOf (b, c + kAvgNear, c + kFar);
            const float mid = e - std::max (aL, aR);
            excA[(size_t) b] = mid;
            sAvg += std::clamp (mid - 6.0f, 0.0f, kBandCap);
            if (e > aL) { overL += e - aL; overR += e - avgOf (b, c + kFar - 16, c + kFar); }
            if (edge[(size_t) b] > 6500.0) sTop += std::clamp (mid - 6.0f, 0.0f, kBandCap);
            rise += aR - aL; riseMax = std::max (riseMax, aR - aL);
            h.around[(size_t) b] = std::max (aL, std::min (aR, aL + 6.0f));
            riseShort += std::max (0.0f, avgOf (b, c + kNear, c + kShort) - aL);
            const float mL = maxOf (b, c - kFar, c - kNear), mS = maxOf (b, c + kNear, c + kShort);
            const float mR = std::max (mS, maxOf (b, c + kShort, c + kFar));
            aloneL += std::clamp (e - mL, 0.0f, kBandCap);
            aloneR += std::clamp (e - mR, 0.0f, kBandCap);
            if (e <= mL) continue;
            sShort += std::clamp (e - std::max (mL, mS), 0.0f, kBandCap);
            const float p = e - std::max (mL, mR);
            exc[(size_t) b] = p;
            sBoth += std::clamp (p, 0.0f, kBandCap);
        }
        rise /= (float) used; riseShort /= (float) used;
        const int L = kNumBands;
        const float lowAround = std::max (maxOf (L, c - kFar, c - kNear), maxOf (L, c + kNear, c + kFar));
        const float lowP = maxOf (L, c - 2, c + 5) - lowAround;
        // in the voice: body on both sides; "pulse": the body itself peaks here, like a pitch pulse does
        h.voiced = lowAround > lowRef - 24.0f;
        h.pause = std::max (avgOf (L, c - kFar, c - kAvgNear), avgOf (L, c + kFar - 16, c + kFar)) < lowRef - 45.0f;
        float hfL = 0, hfR = 0;
        for (int b = 1; b < used; ++b) { hfL += avgOf (b, c - kFar, c - kAvgNear); hfR += avgOf (b, c + kAvgNear, c + kFar); }
        const bool closed = std::max (hfL, hfR) / (float) std::max (1, used - 1) < hfFloor + 5.0f;   // humming, closed lips: no voice up here
        const bool pulse = h.voiced && ! closed && lowP > -6.0f;
        // It gets louder afterwards: a word starts. Not when most of the rise has died away again: a smack with a tail.
        const bool tail = ! h.voiced && overR > (h.pause ? 0.5f : 0.6f) * overL;
        const bool onset = rise > 7.0f && ! tail;

        auto consider = [&] (int kind, float score, float need)
        {
            if (score / need > h.strength) { h.strength = score / need; h.kind = kind; h.score = score; }
        };
        if (! onset) consider (1, sBoth, factor * (pulse ? 34.0f : h.voiced && ! closed ? 17.0f : 14.0f));
        // (while the voice hums, pitch pulses can poke through the room noise: those have equals on both sides,
        // or hardly reach the top bands)
        const bool repeats = h.voiced && (std::max (aloneL, aloneR) < factor * 14.0f || sTop < factor * 10.0f);
        if ((! h.voiced || closed) && ! repeats && (riseMax < 7.0f || tail)) consider (2, sAvg, factor * (h.pause ? 14.0f : 17.0f));
        if (onset && riseShort < 2.5f && ! pulse) consider (3, sShort, factor * (h.voiced ? 30.0f : 22.0f));
        if (h.kind != 0) h.excess = h.kind == 1 ? exc : excA;
        return h;
    }

    // Takes the newest complete frame c; returns the click at c - kPick, if that is one.
    Hit examine (int64_t c, float factor)
    {
        recent[(size_t) (c & 15)] = rate (c, factor);
        c -= kPick;
        auto h = recent[(size_t) (c & 15)];
        if (h.kind == 0 || h.strength < 1.0f) { h.kind = 0; return h; }
        for (int k = 1; k <= kPick; ++k)
            if (recent[(size_t) ((c + k) & 15)].strength > h.strength || recent[(size_t) ((c - k) & 15)].strength >= h.strength) { h.kind = 0; return h; }
        const auto& ex = h.excess; const auto& bg = h.around;

        // peak frame, then walk outwards until the level is back near the surroundings
        auto level = [&] (int64_t f)
        {
            float s = 0, w = 0;
            for (int b = 0; b < used; ++b)
            {
                const float k = std::clamp (ex[(size_t) b], 0.0f, 20.0f);
                s += k * (at (b, f) - bg[(size_t) b]); w += k;
            }
            return w > 0 ? s / w : 0.0f;
        };
        int64_t pk = c; float top = level (c);
        for (int64_t f = c + 1; f <= c + 6; ++f) { const float v = level (f); if (v > top) { top = v; pk = f; } }
        const float stop = std::max (h.voiced ? 5.0f : 3.0f, top - 26.0f);
        const int nB = h.voiced ? kVoiceBefore : kMaxBefore, nA = h.voiced ? kVoiceAfter : kMaxAfter;
        auto walk = [&] (int dir, int n)
        {
            int64_t f = pk; float low = top;
            for (int k = 1; k <= n; ++k)
            {
                const float v = level (pk + dir * k);
                if (v < stop) break;
                if (h.voiced && v > low + 2.0f) break;        // rising again: the next pitch pulse
                low = std::min (low, v);
                f = pk + dir * k;
            }
            return f;
        };
        h.first = walk (-1, nB);
        h.last = walk (1, nA);
        // Still going after the longest smack: speech (a soft "t", a breath). Close to speech the limit is shorter,
        // and shorter again for loud ones: that is how a real "p" or "k" looks.
        const int64_t len = h.last - h.first;
        if (! h.voiced || h.kind == 2)
        {
            const bool loud = upper (pk) > hfRef - 20.0f;
            if (! h.voiced && h.last == pk + nA) { h.kind = 0; return h; }
            if (h.voiced)                                  // the flank of something louder right next to it: a consonant
                for (int k = 1; k <= 4; ++k) if (std::max (level (h.first - k), level (h.last + k)) > top) { h.kind = 0; return h; }
            if (! h.pause && (len > 18 || (loud && (h.voiced || len > 13)))) { h.kind = 0; return h; }
        }
        h.lowEdge = edge[0];
        if (h.voiced)
            for (int b = 0; b < used; ++b) if (ex[(size_t) b] > 3.0f) { h.lowEdge = edge[(size_t) b]; break; }
        return h;
    }

    int baseDelay = 0;      // samples the filters lag behind the audio
};

//------------------------------------------------------------------------------
// Click regions waiting until the audio after them has arrived.
struct RegionTracker
{
    struct Region { int64_t start, end; bool voiced; double lowEdge; };       // inclusive, absolute sample indices
    std::array<Region, 16> pending {};
    int numPending = 0;
    int64_t doneFrame = -1;                      // frames up to here belong to a click already found
    void reset() { numPending = 0; doneFrame = -1; }
};

//------------------------------------------------------------------------------
// Lock-free history for the display: one entry per ~2.7 ms (128 samples at 48 kHz).
struct DisplayFifo
{
    static constexpr int kSize = 2048;
    struct Entry { float peakIn, peakRemoved; uint8_t click; };
    std::array<Entry, kSize> data {};
    std::atomic<uint32_t> writePos { 0 };
    void push (const Entry& e)
    {
        const uint32_t w = writePos.load (std::memory_order_relaxed);
        data[w % kSize] = e;
        writePos.store (w + 1, std::memory_order_release);
    }
};

//------------------------------------------------------------------------------
class Declicker
{
public:
    void prepare (double sampleRate, int numChannels)
    {
        fs = sampleRate;
        nch = std::clamp (numChannels, 1, kMaxCh);
        latency = latencySamples (fs);
        frameS  = msToSamples (fs, kFrameMs);
        padMinS = msToSamples (fs, kPadMinMs);
        padMaxS = std::max (padMinS, msToSamples (fs, kPadMaxMs));
        repN    = std::min (4096, std::max (128, msToSamples (fs, kRepairWinMs)));
        blendS  = msToSamples (fs, kBlendMs);
        preS    = msToSamples (fs, 10.0);
        dispEvery = std::max (32, (int) std::lround (fs * 128.0 / 48000.0));
        makeHann (repWin, repN);
        fitBuf.assign ((size_t) repN, 0.0);
        fadeCoef = (float) (1.0 - std::exp (-1.0 / (fs * 0.003)));
        reset();
        lastFreq = -1.0f;
    }

    void reset()
    {
        for (auto& r : orig) std::fill (r.begin(), r.end(), 0.0f);
        for (auto& r : proc) std::fill (r.begin(), r.end(), 0.0f);
        for (auto& d : det) d.reset();
        for (auto& t : trk) t.reset();
        now = 0; frame = 0; inFrame = 0; armed = kArmFrames; lastDetectors = 0; rng = 0x2545f491u; dispCount = 0; dispPeakIn = dispPeakRem = 0; dispClick = 0;
    }

    int getLatency() const { return latency; }

    // In-place processing of `n` samples on up to two channels.
    void process (float* const* ch, int numCh, int n, const Params& p)
    {
        numCh = std::min (numCh, nch);
        if (std::abs (p.frequency - lastFreq) > 0.5f)
        {
            for (auto& d : det) d.setup (fs, p.frequency, frameS);
            lastFreq = p.frequency;
        }
        const float factor = thresholdFactor (p.sensitivity);
        const int pad = padMinS + (int) std::lround ((float) (padMaxS - padMinS) * std::clamp (p.widening, 0.0f, 1.0f));
        const bool link = p.link && numCh > 1;
        const int numDet = link ? 1 : numCh;
        if (numDet != lastDetectors)       // Stereo Link switched: the detectors start afresh
        {
            if (lastDetectors != 0) { for (auto& d : det) d.reset(); for (auto& t : trk) t.reset(); armed = frame + kArmFrames; }
            lastDetectors = numDet;
        }
        const float red = std::clamp (p.reduction, 0.0f, 1.0f);
        const float listenTarget = p.listen ? 1.0f : 0.0f, bypassTarget = p.bypass ? 1.0f : 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const int64_t w = now & kRingMask;
            for (int c = 0; c < numCh; ++c)
            {
                float x = ch[c][i];
                if (! std::isfinite (x)) x = 0.0f;
                orig[(size_t) c][(size_t) w] = x;
                proc[(size_t) c][(size_t) w] = x;
                det[(size_t) (link ? 0 : c)].feed (link ? c : 0, x);
            }
            if (++inFrame >= frameS)
            {
                inFrame = 0;
                for (int t = 0; t < numDet; ++t)
                {
                    det[(size_t) t].endFrame (frame, 0, link ? numCh : 1, frameS);
                    if (frame > armed) detect (t, factor, pad);
                }
                ++frame;
            }
            for (int t = 0; t < numDet; ++t)
                repairReady (t, link, numCh, red);

            // output the delayed sample
            const int64_t o = (now - latency) & kRingMask;
            float pin = 0, prem = 0;
            for (int c = 0; c < numCh; ++c)
            {
                const float xo = orig[(size_t) c][(size_t) o], yo = proc[(size_t) c][(size_t) o];
                const float wet = yo + listenGain * ((xo - yo) - yo);      // 10 ms fades: switching never clicks
                ch[c][i] = wet + bypassGain * (xo - wet);
                pin = std::max (pin, std::abs (xo));
                prem = std::max (prem, std::abs (xo - yo));
            }
            listenGain += fadeCoef * (listenTarget - listenGain);
            bypassGain += fadeCoef * (bypassTarget - bypassGain);
            dispPeakIn = std::max (dispPeakIn, pin);
            dispPeakRem = std::max (dispPeakRem, prem);
            if (prem > 1e-7f) dispClick = 1;
            if (++dispCount >= dispEvery)
            {
                display.push ({ dispPeakIn, dispPeakRem, dispClick });
                dispCount = 0; dispPeakIn = dispPeakRem = 0; dispClick = 0;
            }

            ++now;
        }
    }

    // statistics for the UI
    std::atomic<uint32_t> clicksRepaired { 0 };
    std::atomic<uint32_t> regionsSkipped { 0 };
#ifdef MDC_DEBUG_LOG
    struct LogEntry { int64_t s, e; int why; float score; bool voiced; };   // why: kind of click, or -1 late, -2 no repair
    std::vector<LogEntry> log;
    void note (int64_t s, int64_t e, int why, float score, bool v) { log.push_back ({ s, e, why, score, v }); }
#else
    void note (int64_t, int64_t, int, float, bool) {}
#endif
    DisplayFifo display;

private:
    static void makeHann (std::vector<float>& w, int n)
    {
        w.resize ((size_t) n);
        for (int i = 0; i < n; ++i) w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * 3.14159265358979 * (i + 0.5) / n));
    }

    void detect (int t, float factor, int pad)
    {
        auto& d = det[(size_t) t];
        auto& r = trk[(size_t) t];
        const auto h = d.examine (frame - kFar, factor);
        const int64_t c = frame - kFar - kPick;
        if (h.kind == 0 || c <= r.doneFrame) return;
        r.doneFrame = std::max (c, h.last);
        // frame f covers the 0.5 ms that end with sample (f + 1) * frameS - 1, seen through the filters' delay
        const int64_t base = now + 1 - (frame + 1) * (int64_t) frameS - d.baseDelay;
        RegionTracker::Region reg { base + h.first * frameS - frameS / 2 - pad, base + (h.last + 1) * frameS - frameS / 2 + pad, h.voiced, h.lowEdge };
        note (reg.start, reg.end, h.kind, h.score, h.voiced);
        if (r.numPending > 0)
        {
            auto& prev = r.pending[(size_t) (r.numPending - 1)];
            if (reg.start <= prev.end + kOrder)                        // touches the one before: one repair
            {
                prev.end = std::max (prev.end, reg.end);
                prev.start = std::min (prev.start, reg.start);
                prev.voiced = prev.voiced || reg.voiced;
                prev.lowEdge = std::min (prev.lowEdge, reg.lowEdge);
                return;
            }
        }
        if (r.numPending < (int) r.pending.size()) r.pending[(size_t) r.numPending++] = reg;
    }

    void repairReady (int t, bool link, int numCh, float red)
    {
        auto& r = trk[(size_t) t];
        while (r.numPending > 0 && now >= r.pending[0].end + std::max (blendS, kOrder) + 1 && now >= r.pending[0].start + latency - blendS - frameS)
        {
            auto reg = r.pending[0];
            for (int k = 1; k < r.numPending; ++k) r.pending[(size_t) (k - 1)] = r.pending[(size_t) k];
            --r.numPending;

            reg.start = std::max (reg.start, now - latency + blendS);  // never touch what has already been sent
            bool did = false;
            if (reg.end - reg.start >= 2)
            {
                if (link) for (int c = 0; c < numCh; ++c) did |= repair (c, reg, red);
                else      did = repair (t, reg, red);
            }
            if (did) clicksRepaired.fetch_add (1, std::memory_order_relaxed);
            else { regionsSkipped.fetch_add (1, std::memory_order_relaxed); note (reg.start, reg.end, -2, 0, reg.voiced); }
        }
    }

    double gauss()      // small, fast, repeatable noise for the repairs
    {
        double s = 0.0;
        for (int k = 0; k < 6; ++k) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; s += (double) rng / 4294967296.0 - 0.5; }
        return s * 1.41421356;
    }

    // Rebuild [reg.start, reg.end] of channel c from its surroundings.
    bool repair (int c, RegionTracker::Region reg, float red)
    {
        float* y = proc[(size_t) c].data();
        const int len = (int) (reg.end - reg.start + 1);
        if (len > kMaxGap) return false;
        if (! fitModel (y, reg.start, repN, repWin.data(), scratchA, fitBuf.data())) return false;
        const double* a = scratchA;

        // context level, to reject a repair that would come out louder than its surroundings
        float ctx = 0.0f;
        for (int k = 0; k < len; ++k) ctx = std::max (ctx, 0.5f * std::abs (y[(reg.start + k) & kRingMask]));
        for (int k = 1; k <= 2 * kOrder; ++k)
            ctx = std::max ({ ctx, std::abs (y[(reg.start - k) & kRingMask]), std::abs (y[(reg.end + std::min (k, kOrder)) & kRingMask]) });

        // Least-squares AR interpolation (Janssen et al.): choose the missing samples so that the model's
        // prediction error over the gap and the `order` samples after it is as small as possible.
        // The normal equations are a banded Toeplitz system, solved by banded Cholesky (len x order work).
        double rb[kOrder + 1];
        {
            double bc[kOrder + 1];
            bc[0] = 1.0;
            for (int k = 1; k <= kOrder; ++k) bc[k] = -a[k];
            for (int m = 0; m <= kOrder; ++m)
            {
                double acc = 0.0;
                for (int k = 0; k + m <= kOrder; ++k) acc += bc[k] * bc[k + m];
                rb[m] = acc;
            }
        }
        auto known = [&] (int64_t idx) -> double { return (double) y[idx & kRingMask]; };    // samples around the gap
        double* rhs = fwd.data();
        for (int i = 0; i < len; ++i)
        {
            double acc = 0.0;
            for (int m = i + 1; m <= kOrder; ++m) acc += rb[m] * known (reg.start + i - m);           // before
            for (int m = len - i; m <= kOrder; ++m) acc += rb[m] * known (reg.start + i + m);         // after
            rhs[i] = -acc;
        }
        // banded Cholesky: L(i, i-k) stored at chol[i * (order + 1) + k]
        double* L = chol.data();
        constexpr int W = kOrder + 1;
        for (int i = 0; i < len; ++i)
        {
            const int j0 = std::max (0, i - kOrder);
            for (int j = j0; j <= i; ++j)
            {
                double sum = rb[i - j];
                for (int m = std::max (j0, j - kOrder); m < j; ++m) sum -= L[i * W + (i - m)] * L[j * W + (j - m)];
                if (i == j)
                {
                    if (! (sum > 1e-12)) return false;
                    L[i * W] = std::sqrt (sum);
                }
                else L[i * W + (i - j)] = sum / L[j * W];
            }
        }
        double* z = bwd.data();
        for (int i = 0; i < len; ++i)                       // L z = rhs
        {
            double sum = rhs[i];
            for (int m = std::max (0, i - kOrder); m < i; ++m) sum -= L[i * W + (i - m)] * z[m];
            z[i] = sum / L[i * W];
        }
        // Add the randomness the model expects: the result is one natural-sounding example of what could have
        // been there (room noise, breath), instead of the smooth average, which would leave a tiny hole.
        // Its size is the typical prediction error just before the gap (median, so pitch pulses don't count).
        {
            const int n = std::min (repN / 2, (int) fitBuf.size());
            for (int i = 0; i < n; ++i)
            {
                const int64_t at = reg.start - 1 - i;
                double e = known (at);
                for (int k = 1; k <= kOrder; ++k) e -= a[k] * known (at - k);
                fitBuf[(size_t) i] = std::abs (e);
            }
            std::nth_element (fitBuf.begin(), fitBuf.begin() + n / 2, fitBuf.begin() + n);
            const double sigma = 1.48 * fitBuf[(size_t) (n / 2)];
            for (int i = 0; i < len; ++i) z[i] += sigma * gauss();
        }
        for (int i = len - 1; i >= 0; --i)                  // L^T u = z
        {
            double sum = z[i];
            for (int m = i + 1; m <= std::min (len - 1, i + kOrder); ++m) sum -= L[m * W + (m - i)] * z[m];
            z[i] = sum / L[i * W];
        }
        float* out = gap.data();
        const float lim = std::max (ctx * 2.0f, 1e-5f);
        for (int i = 0; i < len; ++i)
        {
            const double v = z[i];
            if (! std::isfinite (v) || std::abs (v) > lim) return false;
            out[i] = (float) v;
        }

        // Keep the voice's body: the interpolation cannot know the pitch pulse that fell inside the gap, so only
        // what lies above the click's own lower edge is taken out. Exception: a low band much louder than the
        // audio before (a "thump" in a pause) belongs to the click and goes too.
        // The removed signal is smooth and fades out on both sides, so the edges of a repair cannot click.
        {
            const int n = len + 2 * blendS;
            double* d = bwd.data();
            double* low = fwd.data();
            if (n > (int) bwd.size()) return false;
            for (int i = 0; i < n; ++i) d[i] = 0.0;
            for (int i = 0; i < len; ++i) d[blendS + i] = (double) y[(reg.start + i) & kRingMask] - (double) out[i];
            lowBand.setLowPass (fs, reg.lowEdge * (reg.voiced ? 0.6 : 0.4));
            lowBand.reset(); for (int i = 0; i < n; ++i) low[i] = lowBand.process ((float) d[i]);
            lowBand.reset(); for (int i = n - 1; i >= 0; --i) low[i] = lowBand.process ((float) low[i]);   // zero phase
            double eLow = 1e-14, ePre = 1e-14;
            for (int i = 0; i < len; ++i) eLow += low[blendS + i] * low[blendS + i];
            for (int k = 1; k <= preS; ++k) { const double v = y[(reg.start - k) & kRingMask]; ePre += v * v; }
            eLow /= len; ePre /= preS;
            const double g = std::min (1.0, std::sqrt (4.0 * ePre / eLow));
            for (int i = 0; i < n; ++i)
            {
                const int edge = std::min (i, n - 1 - i);
                const double fade = edge >= blendS ? 1.0 : 0.5 - 0.5 * std::cos (3.14159265358979 * (edge + 0.5) / blendS);
                const int64_t idx = (reg.start - blendS + i) & kRingMask;
                y[idx] -= red * (float) (d[i] - g * fade * low[i]);
            }
        }
        return true;
    }

    static constexpr int kMaxGap = 4096;   // samples; more than any region can be at 192 kHz

    double fs = 48000.0;
    int nch = 2, latency = 0, frameS = 12, padMinS = 5, padMaxS = 36, repN = 432, dispEvery = 128, preS = 480, blendS = 48;
    Biquad lowBand;
    std::vector<float> repWin;
    std::vector<double> fitBuf;
    std::array<double, kMaxGap + kOrder> fwd {}, bwd {};
    std::array<float, kMaxGap> gap {};
    std::vector<double> chol = std::vector<double> ((size_t) kMaxGap * (kOrder + 1));
    std::array<std::array<float, kRingSize>, kMaxCh> orig {}, proc {};
    std::array<Detector, kMaxCh> det {};
    std::array<RegionTracker, kMaxCh> trk {};
    double scratchA[kOrder + 1] {};
    static constexpr int kArmFrames = 2 * kFar + 24;     // history needed before the first decision
    int64_t now = 0, frame = 0, armed = kArmFrames;
    int lastDetectors = 0;
    int inFrame = 0;
    uint32_t rng = 0x2545f491u;
    int dispCount = 0; float dispPeakIn = 0, dispPeakRem = 0; uint8_t dispClick = 0;
    float lastFreq = -1.0f;
    float listenGain = 0.0f, bypassGain = 0.0f, fadeCoef = 0.01f;
};
} // namespace mdc
