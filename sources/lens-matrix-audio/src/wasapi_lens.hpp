#pragma once
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <mutex>
#include <thread>

class LensWasapiAudio {
public:
    static constexpr size_t kFftSize = 1024;
    static constexpr size_t kBands = 64;

    LensWasapiAudio() = default;
    ~LensWasapiAudio() { stop(); }

    void start() {
        if (running_.exchange(true)) return;
        worker_ = std::thread([this] { captureLoop(); });
    }

    void stop() {
        if (!running_.exchange(false)) return;
        if (worker_.joinable()) worker_.join();
    }

    struct Snapshot {
        std::array<float, kBands> bands{};
        std::array<float, kBands> peaks{};
        float bass = 0.0f;
        float mid = 0.0f;
        float treble = 0.0f;
        float beatFlux = 0.0f;
        bool hasSignal = false;
    };

    void read(Snapshot &out, float dt, float gain, float smoothing, bool agc) {
        std::array<float, kBands> raw{};
        {
            std::lock_guard<std::mutex> lock(mtx_);
            raw = latest_;
        }
        out.hasSignal = active_.load(std::memory_order_relaxed);

        float frameMax = 0.05f;
        for (float v : raw) frameMax = std::max(frameMax, v);
        if (agc && out.hasSignal) {
            const float targetGain = std::clamp(0.88f / std::max(frameMax, 0.12f), 0.55f, 3.2f);
            agcScale_ += (targetGain - agcScale_) * std::min(1.0f, dt * (targetGain < agcScale_ ? 4.5f : 0.85f));
        } else {
            agcScale_ += (1.0f - agcScale_) * std::min(1.0f, dt * 2.0f);
        }

        const float effGain = gain * agcScale_;
        const float atkRate = std::clamp(1.0f - smoothing * 0.52f, 0.20f, 0.94f);
        const float relRate = std::clamp(1.0f - smoothing * 0.86f, 0.05f, 0.55f);

        float bassNow = 0.0f, midNow = 0.0f, trebNow = 0.0f;
        for (size_t i = 0; i < kBands; ++i) {
            const float target = std::clamp(raw[i] * effGain, 0.0f, 1.45f);
            const float k = (target > smooth_[i]) ? atkRate : relRate;
            smooth_[i] += (target - smooth_[i]) * k;

            if (smooth_[i] >= peakPos_[i]) {
                peakPos_[i] = smooth_[i];
                peakVel_[i] = 0.0f;
            } else {
                peakVel_[i] += 1.35f * dt;
                peakPos_[i] = std::max(smooth_[i], peakPos_[i] - peakVel_[i] * dt);
            }

            out.bands[i] = smooth_[i];
            out.peaks[i] = peakPos_[i];
            if (i < 10) bassNow += smooth_[i];
            else if (i < 34) midNow += smooth_[i];
            else trebNow += smooth_[i];
        }
        bassNow /= 10.0f;
        midNow /= 24.0f;
        trebNow /= 30.0f;

        const float flux = std::max(0.0f, bassNow - prevBass_ * 1.12f);
        prevBass_ = prevBass_ * 0.82f + bassNow * 0.18f;
        beatEnv_ = std::max(beatEnv_ * std::exp(-dt * 7.2f), std::min(1.6f, flux * 5.5f));

        out.bass = bassNow;
        out.mid = midNow;
        out.treble = trebNow;
        out.beatFlux = beatEnv_;
    }

private:
    static void fft1024(std::array<std::complex<float>, kFftSize> &a) {
        for (size_t i = 1, j = 0; i < kFftSize; ++i) {
            size_t bit = kFftSize >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap(a[i], a[j]);
        }
        constexpr float kPi = 3.14159265358979323846f;
        for (size_t len = 2; len <= kFftSize; len <<= 1) {
            const float ang = -2.0f * kPi / static_cast<float>(len);
            const std::complex<float> wlen(std::cos(ang), std::sin(ang));
            for (size_t i = 0; i < kFftSize; i += len) {
                std::complex<float> w(1.0f, 0.0f);
                for (size_t j = 0; j < len / 2; ++j) {
                    const auto u = a[i + j];
                    const auto v = a[i + j + len / 2] * w;
                    a[i + j] = u + v;
                    a[i + j + len / 2] = u - v;
                    w *= wlen;
                }
            }
        }
    }

    void captureLoop() {
        using Microsoft::WRL::ComPtr;
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool comInit = SUCCEEDED(comHr);

        std::array<float, kFftSize> ring{};
        std::array<float, kFftSize> hann{};
        constexpr float kTwoPi = 6.283185307179586f;
        for (size_t i = 0; i < kFftSize; ++i) {
            hann[i] = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(kFftSize - 1)));
        }
        size_t ringPos = 0;

        while (running_.load(std::memory_order_relaxed)) {
            ComPtr<IMMDeviceEnumerator> enumerator;
            ComPtr<IMMDevice> device;
            ComPtr<IAudioClient> client;
            ComPtr<IAudioCaptureClient> capture;
            WAVEFORMATEX *fmt = nullptr;

            HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
            if (SUCCEEDED(hr)) hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
            if (SUCCEEDED(hr)) hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(client.GetAddressOf()));
            if (SUCCEEDED(hr)) hr = client->GetMixFormat(&fmt);
            if (SUCCEEDED(hr)) {
                constexpr REFERENCE_TIME kBuf = 50 * 10000;
                hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, kBuf, 0, fmt, nullptr);
            }
            if (SUCCEEDED(hr)) hr = client->GetService(IID_PPV_ARGS(&capture));
            if (SUCCEEDED(hr)) hr = client->Start();

            if (FAILED(hr) || !fmt) {
                if (fmt) CoTaskMemFree(fmt);
                active_.store(false, std::memory_order_relaxed);
                Sleep(400);
                continue;
            }

            const bool isFloat = (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE && fmt->wBitsPerSample == 32);
            const WORD channels = std::max<WORD>(1, fmt->nChannels);

            while (running_.load(std::memory_order_relaxed)) {
                UINT32 packetFrames = 0;
                if (FAILED(capture->GetNextPacketSize(&packetFrames))) break;
                if (packetFrames == 0) { Sleep(6); continue; }
                bool updated = false;
                while (packetFrames > 0) {
                    BYTE *data = nullptr;
                    UINT32 numFrames = 0;
                    DWORD flags = 0;
                    if (FAILED(capture->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr))) {
                        packetFrames = 0;
                        break;
                    }
                    const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                    for (UINT32 f = 0; f < numFrames; ++f) {
                        float mono = 0.0f;
                        if (!silent && data) {
                            if (isFloat) {
                                const auto *p = reinterpret_cast<const float *>(data) + f * channels;
                                for (WORD c = 0; c < channels; ++c) mono += p[c];
                                mono /= static_cast<float>(channels);
                            } else if (fmt->wBitsPerSample == 16) {
                                const auto *p = reinterpret_cast<const int16_t *>(data) + f * channels;
                                for (WORD c = 0; c < channels; ++c) mono += static_cast<float>(p[c]) / 32768.0f;
                                mono /= static_cast<float>(channels);
                            }
                        }
                        ring[ringPos] = mono;
                        ringPos = (ringPos + 1) % kFftSize;
                    }
                    capture->ReleaseBuffer(numFrames);
                    updated = true;
                    if (FAILED(capture->GetNextPacketSize(&packetFrames))) break;
                }

                if (updated) {
                    std::array<std::complex<float>, kFftSize> buf{};
                    for (size_t i = 0; i < kFftSize; ++i) {
                        buf[i] = std::complex<float>(ring[(ringPos + i) % kFftSize] * hann[i], 0.0f);
                    }
                    fft1024(buf);

                    std::array<float, kBands> bands{};
                    float energy = 0.0f;
                    for (size_t b = 0; b < kBands; ++b) {
                        const float f0 = std::pow(static_cast<float>(b) / static_cast<float>(kBands), 1.85f);
                        const float f1 = std::pow(static_cast<float>(b + 1) / static_cast<float>(kBands), 1.85f);
                        const size_t i0 = std::clamp<size_t>(1 + static_cast<size_t>(f0 * 360.0f), 1, kFftSize / 2 - 2);
                        const size_t i1 = std::clamp<size_t>(std::max(i0 + 1, 1 + static_cast<size_t>(f1 * 360.0f)), i0 + 1, kFftSize / 2 - 1);
                        float rms = 0.0f, pk = 0.0f;
                        for (size_t k = i0; k < i1; ++k) {
                            const float m = std::abs(buf[k]) / static_cast<float>(kFftSize) * 5.4f;
                            rms += m * m;
                            pk = std::max(pk, m);
                        }
                        rms = std::sqrt(rms / static_cast<float>(i1 - i0));
                        const float combined = 0.65f * pk + 0.35f * rms;
                        const float tilt = 0.78f + 0.72f * (static_cast<float>(b) / static_cast<float>(kBands));
                        const float val = std::clamp(std::log1p(combined * 16.0f) * 0.36f * tilt, 0.0f, 1.5f);
                        bands[b] = val;
                        energy += val;
                    }
                    active_.store(energy > 0.04f, std::memory_order_relaxed);
                    std::lock_guard<std::mutex> lock(mtx_);
                    latest_ = bands;
                }
            }
            client->Stop();
            CoTaskMemFree(fmt);
        }
        if (comInit) CoUninitialize();
    }

    std::atomic<bool> running_{false};
    std::atomic<bool> active_{false};
    std::thread worker_;
    std::mutex mtx_;
    std::array<float, kBands> latest_{};
    std::array<float, kBands> smooth_{};
    std::array<float, kBands> peakPos_{};
    std::array<float, kBands> peakVel_{};
    float agcScale_ = 1.0f;
    float prevBass_ = 0.0f;
    float beatEnv_ = 0.0f;
};
