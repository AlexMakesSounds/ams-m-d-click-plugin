#pragma once
// Synthetic voice-over material for the tests: voiced vowels, consonants, pauses, room noise,
// plus mouth clicks and lip smacks at known positions.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace mdctest
{
constexpr double kPi = 3.14159265358979;

struct Reson   // two-pole resonator (formant)
{
    double b0 = 0, a1 = 0, a2 = 0, y1 = 0, y2 = 0;
    void set (double fs, double f, double bw)
    {
        const double r = std::exp (-kPi * bw / fs);
        a1 = -2.0 * r * std::cos (2.0 * kPi * f / fs); a2 = r * r; b0 = 1.0 - r;
    }
    double process (double x) { const double y = b0 * x - a1 * y1 - a2 * y2; y2 = y1; y1 = y; return y; }
};

struct Click { int pos, len; };

inline void writeWav (const std::string& path, const std::vector<float>& x, int fs)
{
    FILE* f = std::fopen (path.c_str(), "wb");
    if (! f) return;
    const uint32_t n = (uint32_t) x.size(), dataBytes = n * 2, riff = 36 + dataBytes, fmtLen = 16, rate = (uint32_t) fs, br = rate * 2;
    const uint16_t pcm = 1, ch = 1, ba = 2, bits = 16;
    std::fwrite ("RIFF", 1, 4, f); std::fwrite (&riff, 4, 1, f); std::fwrite ("WAVEfmt ", 1, 8, f);
    std::fwrite (&fmtLen, 4, 1, f); std::fwrite (&pcm, 2, 1, f); std::fwrite (&ch, 2, 1, f);
    std::fwrite (&rate, 4, 1, f); std::fwrite (&br, 4, 1, f); std::fwrite (&ba, 2, 1, f); std::fwrite (&bits, 2, 1, f);
    std::fwrite ("data", 1, 4, f); std::fwrite (&dataBytes, 4, 1, f);
    for (float v : x) { const int16_t s = (int16_t) std::lround (std::clamp (v, -1.0f, 1.0f) * 32767.0f); std::fwrite (&s, 2, 1, f); }
    std::fclose (f);
}

// Synthetic voice-over: phrases of vowels (pulse train through formants) and consonants, with pauses.
inline std::vector<float> makeVoice (int fs, double seconds, unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> U (0.0, 1.0);
    std::normal_distribution<double> N (0.0, 1.0);
    const int n = (int) (fs * seconds);
    std::vector<float> y ((size_t) n, 0.0f);
    const double formants[5][3] = { { 700, 1220, 2600 }, { 300, 2300, 3000 }, { 500, 1000, 2500 }, { 400, 1900, 2550 }, { 600, 1700, 2450 } };
    Reson r1, r2, r3, r4;
    double phase = 0.0, glide = 0.0;
    int i = (int) (0.3 * fs);
    while (i < n - fs / 2)
    {
        // a word: 2-4 syllables
        const int syll = 2 + (int) (U (rng) * 3);
        for (int s = 0; s < syll && i < n - fs / 4; ++s)
        {
            // consonant: "s" (long hiss), "t" (short burst) or none
            const double c = U (rng);
            Reson hiss; hiss.set (fs, 6500, 3000);
            if (c < 0.3)
            {
                const int len = (int) ((0.06 + 0.06 * U (rng)) * fs);
                for (int k = 0; k < len && i + k < n; ++k)
                {
                    const double env = std::sin (kPi * k / len);
                    y[(size_t) (i + k)] += (float) (0.12 * env * hiss.process (N (rng)) * 4.0);
                }
                i += len;
            }
            else if (c < 0.55)
            {
                const int len = (int) (0.012 * fs);
                for (int k = 0; k < len && i + k < n; ++k)
                    y[(size_t) (i + k)] += (float) (0.08 * std::exp (-k / (0.003 * fs)) * hiss.process (N (rng)) * 4.0);
                i += len;
            }
            // vowel
            const auto& F = formants[(int) (U (rng) * 5) % 5];
            r1.set (fs, F[0], 80); r2.set (fs, F[1], 100); r3.set (fs, F[2], 140); r4.set (fs, 3500, 250);
            const int len = (int) ((0.12 + 0.15 * U (rng)) * fs);
            const double f0 = 95 + 70 * U (rng), amp = 0.25 + 0.25 * U (rng);
            for (int k = 0; k < len && i + k < n; ++k)
            {
                const double f = f0 * (1.0 + 0.06 * std::sin (2.0 * kPi * 4.0 * k / fs)) * (1.0 - 0.15 * k / len);
                phase += f / fs;
                double ex = 0.0;
                if (phase >= 1.0) { phase -= 1.0; ex = 1.0; }          // glottal pulse
                ex += 0.01 * N (rng);                                  // breathiness
                glide = 0.7 * glide + 0.3 * ex; ex = glide;            // glottal roll-off
                const double env = std::min (1.0, std::min (k / (0.02 * fs), (len - k) / (0.03 * fs)));
                const double v = r1.process (ex) * 1.0 + r2.process (ex) * 0.5 + r3.process (ex) * 0.25 + r4.process (ex) * 0.1;
                y[(size_t) (i + k)] += (float) (amp * env * v * 6.0);
            }
            i += len;
        }
        i += (int) ((0.15 + 0.5 * U (rng)) * fs);    // pause
    }
    // room noise (-66 dBFS) and a gentle DC-free hum-free floor
    for (auto& v : y) v += (float) (0.0005 * N (rng));
    return y;
}

// Mouth clicks (0.2-1.5 ms, bright) and smacks (2-3 ms, darker), placed at known spots.
inline std::vector<Click> addClicks (std::vector<float>& y, int fs, unsigned seed, int count)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<double> U (0.0, 1.0);
    std::normal_distribution<double> N (0.0, 1.0);
    std::vector<Click> clicks;
    const int n = (int) y.size();
    for (int c = 0; c < count; ++c)
    {
        const int pos = (int) (fs * 0.4 + U (rng) * (n - fs * 0.8));
        const bool smack = U (rng) < 0.3;
        const double ms = smack ? 1.8 + 0.8 * U (rng) : 0.2 + 1.2 * U (rng);
        const int len = std::max (8, (int) (ms * fs / 1000.0));
        const double amp = (smack ? 0.04 : 0.03) + 0.12 * U (rng);
        Reson col; col.set (fs, smack ? 1500 + 1500 * U (rng) : 3000 + 5000 * U (rng), smack ? 1200 : 2500);
        double prev = 0.0;
        for (int k = 0; k < len && pos + k < n; ++k)
        {
            const double env = std::exp (-3.0 * k / len) * std::min (1.0, k / 3.0 + 0.3);
            double v = col.process (N (rng)) * 6.0;
            if (! smack) { const double d = v - prev; prev = v; v = d * 1.5; }   // brighter
            y[(size_t) (pos + k)] += (float) (amp * env * v);
        }
        clicks.push_back ({ pos, len });
    }
    return clicks;
}

} // namespace mdctest
