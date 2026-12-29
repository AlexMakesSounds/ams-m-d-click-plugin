#pragma once
// AMS M-D-Click: mouth de-click engine. Plain C++ (no JUCE), so it can be tested on its own.
//
// How it works, per sample:
//   1. Detect.  A short linear-prediction model (LPC) of the voice predicts every new sample from the
//      ones before it. Voice is very predictable, a mouth click is not, so the prediction error
//      ("residual") jumps at a click. The residual is high-passed at the FREQUENCY setting and its
//      short-term energy (0.25 ms) is compared with its background energy (20 ms). Above the ratio
//      set by SENSITIVITY, the sample is marked as part of a click.
//   2. Group.   Marked samples close together become one click region, widened by WIDENING.
//      Regions longer than a few milliseconds are speech (an "s", a "t"), not a click: they are left alone.
//      Two more guards keep the voice safe: a click must also stand out from the spikes of the last
//      15 ms (the voice's own pitch pulses repeat, a click does not), and a "click" after which the
//      audio stays much louder is the start of a word, so it is left alone too.
//   3. Repair.  The region is rebuilt from the audio around it: a model fitted just before the click
//      predicts forwards into the gap, the same model predicts backwards from after the gap, and the
//      two are cross-faded. REDUCTION sets how much of the repair is used.
// The audio is delayed by a fixed few milliseconds (reported to the DAW) so the repair can see "after".
// No memory is allocated while audio runs; the cost is a few hundred operations per sample.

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

// timing, in milliseconds
constexpr double kCoreMaxMs   = 3.5;   // longest click core that is still a "click"
constexpr double kPadMinMs    = 0.12;  // always widen a little (detection lags by a few samples)
constexpr double kPadMaxMs    = 0.75;  // WIDENING at 100 %
constexpr double kHoldMs      = 0.35;  // marks closer than this join into one click
constexpr double kFastMs      = 0.25;  // short-term energy window
constexpr double kSlowMs      = 20.0;  // background energy
constexpr double kAnalysisMs  = 21.0;  // detector model window (refreshed every ~5 ms)
constexpr float  kTail        = 0.03f; // a click ends once it is 15 dB below its own peak
constexpr double kRepairWinMs = 9.0;   // repair model window, taken just before each click
constexpr double kPostMs      = 1.0;   // audio looked at after a click (backward model + word-start check)
constexpr double kBlockMs     = 0.5;   // spike-history resolution
constexpr int    kPeakBlocks  = 30;    // spike history: 15 ms
constexpr int    kPeakSkip    = 2;     // ...not counting the newest 1 ms

inline int msToSamples (double fs, double ms) { return std::max (1, (int) std::lround (fs * ms / 1000.0)); }
inline int postSamples (double fs) { return std::max (kOrder + 2, msToSamples (fs, kPostMs)); }

// Latency in samples for a sample rate: the longest region plus the audio needed after it.
inline int latencySamples (double fs)
{
    return (int) std::ceil (fs * (kCoreMaxMs + 2.0 * kPadMaxMs + kHoldMs + kFastMs) / 1000.0) + postSamples (fs) + 8;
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

// Sensitivity 0..1 -> energy ratio over the background the click must exceed (30x .. 2.5x, logarithmic)
inline float thresholdFor (float sens)
{
    sens = std::clamp (sens, 0.0f, 1.0f);
    return std::exp (std::log (30.0f) + (std::log (2.5f) - std::log (30.0f)) * sens);
}
// ...and the ratio over the recent spikes (7.5x .. 2x)
inline float peakThresholdFor (float sens) { return 2.0f + (thresholdFor (sens) - 2.5f) * 0.2f; }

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
// One channel's detector: running model, residual, energy follower.
struct Detector
{
    double a[kOrder + 1] {};
    bool modelOk = false;
    Biquad hp;
    float fast = 0, slow = 1e-9f, aFast = 0, aSlow = 0;
    float e2 = 0;
    // spike history: the loudest short-term energy in each 0.5 ms block
    std::array<float, kPeakBlocks> blocks {};
    int blockPos = 0, blockCount = 0, blockLen = 24;
    float blockMax = 0, peakBg = 1e-9f, regionPeak = 0;

    void reset()
    {
        for (auto& v : a) v = 0;
        modelOk = false; hp.reset(); fast = 0; slow = 1e-9f; e2 = 0;
        blocks.fill (0.0f); blockPos = blockCount = 0; blockMax = 0; peakBg = 1e-9f; regionPeak = 0;
    }

    // short-term residual energy for the newest sample at `now`
    void measure (const float* ring, int64_t now)
    {
        double pred = 0.0;
        if (modelOk)
            for (int k = 1; k <= kOrder; ++k) pred += a[k] * (double) ring[(now - k) & kRingMask];
        const float e = hp.process (ring[now & kRingMask] - (float) pred);
        e2 = e * e + 1e-20f;
        fast += aFast * (e2 - fast);
    }

    // Updates the two backgrounds. While a click is being marked they are frozen, so the click
    // cannot hide itself (unless it lasts too long to be a click).
    void learn (bool frozen)
    {
        if (! frozen)
        {
            slow += aSlow * (std::min (e2, slow * 4.0f + 1e-12f) - slow);   // spikes are clipped at 4x
            blockMax = std::max (blockMax, fast);
        }
        if (++blockCount >= blockLen)
        {
            blocks[(size_t) blockPos] = blockMax;
            blockPos = (blockPos + 1) % kPeakBlocks;
            blockMax = 0; blockCount = 0;
            float m = 0;
            for (int i = kPeakSkip; i < kPeakBlocks; ++i)
                m = std::max (m, blocks[(size_t) ((blockPos - 1 - i + 2 * kPeakBlocks) % kPeakBlocks)]);
            peakBg = m + 1e-14f;
        }
    }
};

//------------------------------------------------------------------------------
// Groups marked samples into click regions and decides when a region is ready to be repaired.
struct RegionTracker
{
    bool open = false, tooLong = false;
    int64_t coreStart = 0, lastMark = 0;
    float peak = 0;                              // loudest short-term energy of the open region

    struct Region { int64_t start, end; };       // inclusive, absolute sample indices
    std::array<Region, 16> pending {};
    int numPending = 0;

    void reset() { open = tooLong = false; numPending = 0; peak = 0; }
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
        holdS   = std::max (1, (int) std::lround (fs * kHoldMs / 1000.0));
        coreMaxS = std::max (4, (int) std::lround (fs * kCoreMaxMs / 1000.0));
        padMinS = std::max (2, (int) std::lround (fs * kPadMinMs / 1000.0));
        padMaxS = std::max (padMinS, (int) std::lround (fs * kPadMaxMs / 1000.0));
        anaN    = std::min (4096, std::max (256, (int) std::lround (fs * kAnalysisMs / 1000.0)));
        repN    = std::min (4096, std::max (128, (int) std::lround (fs * kRepairWinMs / 1000.0)));
        hopS    = std::max (64, anaN / 4);
        dispEvery = std::max (32, (int) std::lround (fs * 128.0 / 48000.0));
        makeHann (anaWin, anaN);
        makeHann (repWin, repN);
        const float aF = (float) (1.0 - std::exp (-1.0 / (fs * kFastMs / 1000.0)));
        const float aS = (float) (1.0 - std::exp (-1.0 / (fs * kSlowMs / 1000.0)));
        postS   = postSamples (fs);
        preS    = msToSamples (fs, 10.0);
        lagS    = std::max (1, msToSamples (fs, kFastMs * 0.5));
        maxRegion = latency - postS - 4;
        const int bl = msToSamples (fs, kBlockMs);
        for (auto& d : det) { d.reset(); d.aFast = aF; d.aSlow = aS; d.blockLen = bl; }
        fitBuf.assign ((size_t) std::max (anaN, repN), 0.0);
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
        now = 0; sinceFit = 0; dispCount = 0; dispPeakIn = dispPeakRem = 0; dispClick = 0;
        warm = 0;
    }

    int getLatency() const { return latency; }

    // In-place processing of `n` samples on up to two channels.
    void process (float* const* ch, int numCh, int n, const Params& p)
    {
        numCh = std::min (numCh, nch);
        if (std::abs (p.frequency - lastFreq) > 0.5f)
        {
            for (auto& d : det) d.hp.setHighPass (fs, p.frequency);
            lowBand.setLowPass (fs, p.frequency * 0.4);
            lastFreq = p.frequency;
        }
        const float thr = thresholdFor (p.sensitivity), pthr = peakThresholdFor (p.sensitivity);
        const int pad = padMinS + (int) std::lround ((float) (padMaxS - padMinS) * std::clamp (p.widening, 0.0f, 1.0f));
        const bool link = p.link && numCh > 1;
        const float red = std::clamp (p.reduction, 0.0f, 1.0f);
        const float listenTarget = p.listen ? 1.0f : 0.0f, bypassTarget = p.bypass ? 1.0f : 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const int64_t w = now & kRingMask;
            bool mark[kMaxCh] = { false, false };
            for (int c = 0; c < numCh; ++c)
            {
                float x = ch[c][i];
                if (! std::isfinite (x)) x = 0.0f;
                orig[(size_t) c][(size_t) w] = x;
                proc[(size_t) c][(size_t) w] = x;
                auto& d = det[(size_t) c];
                d.measure (orig[(size_t) c].data(), now);
                // A click starts above the background, above the recent spikes, and above a floor so silence /
                // dither never triggers. It lasts while it stays above the background and within 15 dB of its
                // own peak: a click dies away, the start of a word keeps going (and becomes "too long").
                auto& r = trk[(size_t) (link ? 0 : c)];
                const bool above = warm > anaN && d.fast > thr * d.slow && d.fast > 1e-11f;
                if (r.open && ! r.tooLong)
                    mark[c] = above && d.fast > r.peak * kTail;
                else
                    mark[c] = above && d.fast > pthr * d.peakBg;
                if (mark[c]) d.regionPeak = std::max (d.regionPeak, d.fast);
            }
            if (link) { const bool m = mark[0] || mark[1]; mark[0] = mark[1] = m; }
            for (int t = 0; t < (link ? 1 : numCh); ++t)
            {
                auto& r = trk[(size_t) t];
                const float pk = link ? std::max (det[0].regionPeak, det[1].regionPeak) : det[(size_t) t].regionPeak;
                r.peak = std::max (r.peak, pk);
            }
            for (int c = 0; c < numCh; ++c)
            {
                const auto& r = trk[(size_t) (link ? 0 : c)];
                det[(size_t) c].learn ((mark[c] || r.open) && ! r.tooLong);
            }

            for (int t = 0; t < (link ? 1 : numCh); ++t)
                track (t, mark[t], pad, link);
            for (int t = 0; t < (link ? 1 : numCh); ++t)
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

            // refresh the detector models every hop
            if (++sinceFit >= hopS)
            {
                sinceFit = 0;
                for (int c = 0; c < numCh; ++c)
                    det[(size_t) c].modelOk = fitModel (orig[(size_t) c].data(), now + 1, anaN, anaWin.data(), det[(size_t) c].a, fitBuf.data());
            }
            ++now; ++warm;
        }
    }

    // statistics for the UI
    std::atomic<uint32_t> clicksRepaired { 0 };
    std::atomic<uint32_t> regionsSkipped { 0 };
    struct { int tooLong = 0, late = 0, big = 0, word = 0, lim = 0; } dbg;   // why regions were skipped (tests)
#ifdef MDC_DEBUG_LOG
    struct LogEntry { int64_t s, e; int why; };     // why: 0 repaired, 1 too long, 2 late, 3 big, 4 word, 5 limit/fit
    std::vector<LogEntry> log;
    void note (int64_t s, int64_t e, int why) { log.push_back ({ s, e, why }); }
#else
    void note (int64_t, int64_t, int) {}
#endif
    DisplayFifo display;

private:
    static void makeHann (std::vector<float>& w, int n)
    {
        w.resize ((size_t) n);
        for (int i = 0; i < n; ++i) w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * 3.14159265358979 * (i + 0.5) / n));
    }

    void track (int t, bool marked, int pad, bool link)
    {
        auto& r = trk[(size_t) t];
        if (marked)
        {
            if (! r.open) { r.open = true; r.tooLong = false; r.coreStart = now; }
            r.lastMark = now;
            if (now - r.coreStart + 1 > coreMaxS) r.tooLong = true;
        }
        if (r.open && now - r.lastMark >= holdS)
        {
            r.open = false;
            r.peak = 0;
            for (int c = 0; c < nch; ++c) if (link || c == t) det[(size_t) c].regionPeak = 0;
            if (r.tooLong) { regionsSkipped.fetch_add (1, std::memory_order_relaxed); ++dbg.tooLong; note (r.coreStart, r.lastMark, 1); return; }
            // detection lags a little behind the click: shift the start back by half the short window
            RegionTracker::Region reg { r.coreStart - pad - lagS, r.lastMark + pad };
            if (r.numPending > 0 && reg.start <= r.pending[(size_t) (r.numPending - 1)].end + kOrder)
                r.pending[(size_t) (r.numPending - 1)].end = reg.end;       // overlap: merge
            else if (r.numPending < (int) r.pending.size())
                r.pending[(size_t) r.numPending++] = reg;
        }
    }

    void repairReady (int t, bool link, int numCh, float red)
    {
        auto& r = trk[(size_t) t];
        while (r.numPending > 0 && now >= r.pending[0].end + postS)
        {
            auto reg = r.pending[0];
            for (int k = 1; k < r.numPending; ++k) r.pending[(size_t) (k - 1)] = r.pending[(size_t) k];
            --r.numPending;

            const int64_t firstUnsent = now - latency;            // earliest sample not yet output
            const int64_t len = reg.end - reg.start + 1;
            if (reg.start < firstUnsent) { ++dbg.late; note (reg.start, reg.end, 2); } else if (len > maxRegion) { ++dbg.big; note (reg.start, reg.end, 3); }
            else if (isWordStart (link ? -1 : t, numCh, reg)) { ++dbg.word; note (reg.start, reg.end, 4); }
            if (reg.start < firstUnsent || len > maxRegion || len < 2 || isWordStart (link ? -1 : t, numCh, reg))
            {
                regionsSkipped.fetch_add (1, std::memory_order_relaxed);
                continue;
            }
            bool did = false;
            if (link) for (int c = 0; c < numCh; ++c) did |= repair (c, reg, red);
            else      did = repair (t, reg, red);
            if (did) clicksRepaired.fetch_add (1, std::memory_order_relaxed);
            note (reg.start, reg.end, did ? 0 : 5);
        }
    }

    // A "click" after which the audio stays much louder than before it is the start of a word.
    bool isWordStart (int c, int numCh, RegionTracker::Region reg) const
    {
        // energy per sample before, inside and after the region
        double pre = 1e-14, in = 1e-14, post = 1e-14;
        const int len = (int) (reg.end - reg.start + 1);
        for (int ch = (c < 0 ? 0 : c); ch < (c < 0 ? numCh : c + 1); ++ch)
        {
            const float* y = proc[(size_t) ch].data();
            const float* x = orig[(size_t) ch].data();
            for (int k = 1; k <= preS; ++k) { const double a = y[(reg.start - k) & kRingMask]; pre += a * a; }
            for (int k = 1; k <= postS; ++k) { const double b = x[(reg.end + k) & kRingMask]; post += b * b; }
            for (int k = 0; k < len; ++k) { const double v = x[(reg.start + k) & kRingMask]; in += v * v; }
        }
        pre /= preS; post /= postS; in /= len;
        // the 10 ms before were much quieter than what follows, and a click would have died away again
        return post > 8.0 * pre && post > 0.3 * in;
    }

    // Rebuild [reg.start, reg.end] of channel c from its surroundings.
    bool repair (int c, RegionTracker::Region reg, float red)
    {
        float* x = orig[(size_t) c].data();
        float* y = proc[(size_t) c].data();
        const int len = (int) (reg.end - reg.start + 1);
        if (len > kMaxGap) return false;
        if (! fitModel (y, reg.start, repN, repWin.data(), scratchA, fitBuf.data())) return false;
        const double* a = scratchA;

        // context level, to reject a repair that would come out louder than its surroundings
        float ctx = 0.0f;
        for (int k = 1; k <= 2 * kOrder; ++k)
            ctx = std::max ({ ctx, std::abs (y[(reg.start - k) & kRingMask]), std::abs (x[(reg.end + std::min (k, kOrder)) & kRingMask]) });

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
        auto known = [&] (int64_t idx) -> double            // samples around the gap
        {
            return idx < reg.start ? (double) y[idx & kRingMask] : (double) x[idx & kRingMask];
        };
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
                    if (! (sum > 1e-12)) { ++dbg.lim; return false; }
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
        for (int i = len - 1; i >= 0; --i)                  // L^T u = z
        {
            double sum = z[i];
            for (int m = i + 1; m <= std::min (len - 1, i + kOrder); ++m) sum -= L[m * W + (m - i)] * z[m];
            z[i] = sum / L[i * W];
        }
        float* out = gap.data();
        const float lim = std::max (ctx * 1.5f, 1e-6f);
        for (int i = 0; i < len; ++i)
        {
            const double v = z[i];
            if (! std::isfinite (v) || std::abs (v) > lim) { ++dbg.lim; return false; }
            out[i] = (float) v;
        }

        // Keep the voice's body: the interpolation cannot know the pitch pulse that fell inside the gap,
        // so the low band of the original (below ~0.4 x FREQUENCY) is put back, unless that low band is
        // itself much louder than the audio before the click (a low "thump" in a pause).
        {
            double* d = rhs;                                   // reuse: removed signal, zero-padded both sides
            const int padN = std::min (64, (kMaxGap + kOrder - len) / 2);
            const int n = len + 2 * padN;
            for (int i = 0; i < n; ++i) d[i] = 0.0;
            for (int i = 0; i < len; ++i) d[padN + i] = (double) x[(reg.start + i) & kRingMask] - (double) out[i];
            lowBand.reset(); for (int i = 0; i < n; ++i) d[i] = lowBand.process ((float) d[i]);
            lowBand.reset(); for (int i = n - 1; i >= 0; --i) d[i] = lowBand.process ((float) d[i]);   // zero phase
            double eLow = 1e-14, ePre = 1e-14;
            for (int i = 0; i < len; ++i) eLow += d[padN + i] * d[padN + i];
            for (int k = 1; k <= preS; ++k) { const double v = y[(reg.start - k) & kRingMask]; ePre += v * v; }
            eLow /= len; ePre /= preS;
            const double g = std::min (1.0, std::sqrt (4.0 * ePre / eLow));
            for (int i = 0; i < len; ++i) out[i] += (float) (g * d[padN + i]);
        }
        for (int i = 0; i < len; ++i)
        {
            const int64_t idx = (reg.start + i) & kRingMask;
            y[idx] = x[idx] + red * (out[i] - x[idx]);
        }
        return true;
    }

    static constexpr int kMaxGap = 2048;   // samples; 10 ms at 192 kHz, more than any region can be

    double fs = 48000.0;
    int nch = 2, latency = 0, holdS = 16, coreMaxS = 120, padMinS = 6, padMaxS = 48;
    int anaN = 1024, repN = 432, hopS = 256, dispEvery = 128, postS = 48, lagS = 6, maxRegion = 200;
    int preS = 480;
    Biquad lowBand;
    std::vector<float> anaWin, repWin;
    std::vector<double> fitBuf;
    std::array<double, kMaxGap + kOrder> fwd {}, bwd {};
    std::array<float, kMaxGap> gap {};
    std::vector<double> chol = std::vector<double> ((size_t) kMaxGap * (kOrder + 1));
    std::array<std::array<float, kRingSize>, kMaxCh> orig {}, proc {};
    std::array<Detector, kMaxCh> det {};
    std::array<RegionTracker, kMaxCh> trk {};
    double scratchA[kOrder + 1] {};
    int64_t now = 0;
    int sinceFit = 0, warm = 0;
    int dispCount = 0; float dispPeakIn = 0, dispPeakRem = 0; uint8_t dispClick = 0;
    float lastFreq = -1.0f;
    float listenGain = 0.0f, bypassGain = 0.0f, fadeCoef = 0.01f;
};
} // namespace mdc
