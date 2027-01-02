// Lightweight 16-band FFT analyser for the PIXEL PICKUP LED matrix.
// Header-only so the plugin and the standalone tools/audio_probe can share exactly the same maths.
#pragma once
#include "audio_tap.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

class AudioSpectrum {
public:
    static constexpr int N = 1024;
    static constexpr int BANDS = 16;
    static constexpr int WAVE = 32;

    float bands[BANDS]{};
    float peaks[BANDS]{};
    float peakAges[BANDS]{};
    float wave[WAVE]{};
    float level = 0.0f;
    float rawDb[BANDS]{};
    float rms = 0.0f;
    float lastRate = 48000.0f;

    void reset()
    {
        std::fill(std::begin(bands), std::end(bands), 0.0f);
        std::fill(std::begin(peaks), std::end(peaks), 0.0f);
        std::fill(std::begin(peakAges), std::end(peakAges), 0.0f);
        std::fill(std::begin(wave), std::end(wave), 0.0f);
        std::fill(std::begin(rawDb), std::end(rawDb), -120.0f);
        level = 0.0f; rms = 0.0f; initialized_ = false;
    }

    void update(AudioTap &tap, bool enabled, float gain, float tail, float peakHold, double now)
    {
        const float dt = initialized_ ? float(std::clamp(now - lastSeconds_, 0.001, 0.10)) : (1.0f / 60.0f);
        lastSeconds_ = now; initialized_ = true;
        float x[N];
        float rate = 48000.0f;
        bool fresh = tap.snapshot(x, N, rate);
        lastRate = rate;
        if (!enabled || !fresh) std::fill(x, x + N, 0.0f);

        // RMS of the latest 21 ms (used for automatic oscilloscope gain and the activity flag).
        double sq = 0.0;
        for (int i = 0; i < N; ++i) sq += double(x[i]) * double(x[i]);
        rms = float(std::sqrt(sq / N));

        float re[N], im[N];
        for (int i = 0; i < N; ++i) {
            const float win = 0.5f - 0.5f * std::cos(2.0f * 3.14159265358979323846f * i / float(N - 1));
            re[i] = x[i] * win;
            im[i] = 0.0f;
        }
        fft(re, im, N);
        const float fmin = 42.0f;
        const float fmax = std::min(11000.0f, rate * 0.46f);
        for (int b = 0; b < BANDS; ++b) {
            const float f0 = fmin * std::pow(fmax / fmin, float(b) / BANDS);
            const float f1 = fmin * std::pow(fmax / fmin, float(b + 1) / BANDS);
            int k0 = int(std::floor(f0 * N / rate));
            int k1 = int(std::ceil(f1 * N / rate));
            k0 = std::max(1, k0);
            k1 = std::max(k0 + 1, std::min(N / 2, k1));
            double sum = 0.0;
            for (int k = k0; k < k1; ++k) {
                const float mag = std::sqrt(re[k] * re[k] + im[k] * im[k]) * (4.0f / float(N));
                sum += double(mag) * double(mag);
            }
            const float meanMag = float(std::sqrt(sum / std::max(1, k1 - k0)));
            const float db = 20.0f * std::log10(meanMag + 1.0e-8f);
            rawDb[b] = db;
            // Musical signals tend to sit between -55 and -12 dB in these bands. Shape the loudness
            // with a power curve so quiet listening volumes still produce visible, lively columns.
            // Gentle high-frequency tilt (like a visualizer's pink-noise EQ) so cymbals/hats and
            // upper harmonics still light the right-hand columns of the LED matrix.
            const float tilted = db + 0.85f * float(b);
            float target = std::clamp((tilted + 64.0f) / 47.0f, 0.0f, 1.0f);
            target = std::pow(target, 1.20f) * std::clamp(gain, 0.1f, 3.0f);
            target = std::min(target, 1.30f);
            const float attack = 1.0f - std::exp(-dt * 38.0f);
            const float release = 1.0f - std::exp(-dt * (4.6f / std::max(0.25f, tail)));
            bands[b] += (target - bands[b]) * (target > bands[b] ? attack : release);
            if (!enabled) bands[b] = 0.0f;
            // 1.2.2 peak-hold lamps: jump up instantly, hang for peakHold seconds, then fall slowly.
            if (bands[b] >= peaks[b]) { peaks[b] = bands[b]; peakAges[b] = 0.0f; }
            else {
                peakAges[b] += dt;
                if (peakAges[b] > std::clamp(peakHold, 0.05f, 1.5f)) {
                    peaks[b] = std::max(bands[b], peaks[b] - dt * 0.62f);
                }
            }
            if (!enabled) peaks[b] = 0.0f;
        }

        // 32-point oscilloscope: one sample every 32 input samples, auto-gained so the trace
        // fills a few LED rows even at modest speaker volume. Silence simply fades to zero.
        const float autoGain = std::clamp(0.26f / (rms + 0.012f), 0.0f, 4.0f);
        const float wg = std::clamp(gain, 0.1f, 3.0f) * autoGain;
        for (int j = 0; j < WAVE; ++j) {
            float v = (enabled ? x[j * 32 + 16] : 0.0f) * wg;
            wave[j] = std::clamp(v, -1.0f, 1.35f);
        }
        float sum = 0.0f;
        for (int b = 0; b < BANDS; ++b) sum += bands[b];
        level = std::clamp(sum / BANDS, 0.0f, 1.0f);
    }

private:
    double lastSeconds_ = 0.0;
    bool initialized_ = false;

    static void fft(float *re, float *im, int n)
    {
        // Bit-reversal permutation.
        for (int i = 1, j = 0; i < n; ++i) {
            int bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) {
                std::swap(re[i], re[j]);
                std::swap(im[i], im[j]);
            }
        }
        for (int len = 2; len <= n; len <<= 1) {
            const float ang = -2.0f * 3.14159265358979323846f / float(len);
            const float wlenRe = std::cos(ang), wlenIm = std::sin(ang);
            for (int i = 0; i < n; i += len) {
                float wRe = 1.0f, wIm = 0.0f;
                for (int j = 0; j < len / 2; ++j) {
                    const int u = i + j, v = i + j + len / 2;
                    const float tRe = wRe * re[v] - wIm * im[v];
                    const float tIm = wRe * im[v] + wIm * re[v];
                    re[v] = re[u] - tRe; im[v] = im[u] - tIm;
                    re[u] += tRe; im[u] += tIm;
                    const float nr = wRe * wlenRe - wIm * wlenIm;
                    wIm = wRe * wlenIm + wIm * wlenRe; wRe = nr;
                }
            }
        }
    }
};
