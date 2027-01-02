// System-audio loopback tap for PIXEL PICKUP (WASAPI shared loopback on the default render endpoint).
// Captures what is currently playing on this PC into a small lock-protected mono ring buffer.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <ksmedia.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

class AudioTap {
public:
    AudioTap() = default;
    AudioTap(const AudioTap &) = delete;
    AudioTap &operator=(const AudioTap &) = delete;
    ~AudioTap() { stop(); }

    void start()
    {
        bool expected = false;
        if (!running_.compare_exchange_strong(expected, true)) return;
        thread_ = std::thread([this] { run(); });
    }

    void stop()
    {
        running_.store(false);
        if (thread_.joinable()) thread_.join();
    }

    bool connected() const { return connected_.load(); }

    // Copies the latest n mono samples (oldest -> newest). Returns false if no fresh audio
    // has arrived in the last ~100 ms; out is then filled with silence so visual tails decay.
    bool snapshot(float *out, size_t n, float &rate)
    {
        for (size_t i = 0; i < n; ++i) out[i] = 0.0f;
        std::lock_guard<std::mutex> lock(mutex_);
        rate = sampleRate_.load();
        if (generation_ == 0) return false;
        const auto now = std::chrono::steady_clock::now();
        const double age = std::chrono::duration<double>(now - lastWrite_).count();
        if (age > 0.12) return false;
        for (size_t i = 0; i < n; ++i) {
            const size_t src = (write_ + RING - n + i) % RING;
            out[i] = ring_[src];
        }
        return true;
    }

    uint64_t generation() const { return generation_.load(); }

private:
    static constexpr size_t RING = 8192;

    void append(const float *samples, size_t n)
    {
        if (!n) return;
        std::lock_guard<std::mutex> lock(mutex_);
        for (size_t i = 0; i < n; ++i) {
            ring_[write_] = samples[i];
            write_ = (write_ + 1) % RING;
        }
        lastWrite_ = std::chrono::steady_clock::now();
        ++generation_;
    }

    bool isFloatFormat(const WAVEFORMATEX *wfx) const
    {
        if (wfx->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return true;
        if (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wfx->cbSize >= 22) {
            const auto *ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(wfx);
            // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT = {00000003-0000-0010-8000-00aa00389b71}.
            // Compare the numeric Data1 to avoid depending on a GUID symbol missing from mingw.
            return ext->SubFormat.Data1 == 0x00000003u;
        }
        return false;
    }

    bool runSession()
    {
        IMMDeviceEnumerator *enumerator = nullptr;
        IMMDevice *device = nullptr;
        IAudioClient *client = nullptr;
        IAudioCaptureClient *capture = nullptr;
        WAVEFORMATEX *wfx = nullptr;
        auto release = [&] {
            if (capture) capture->Release();
            if (client) client->Release();
            if (device) device->Release();
            if (enumerator) enumerator->Release();
            if (wfx) CoTaskMemFree(wfx);
            capture = nullptr; client = nullptr; device = nullptr; enumerator = nullptr; wfx = nullptr;
        };
        HRESULT hr = CoCreateInstance(CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
                                      IID_IMMDeviceEnumerator, reinterpret_cast<void **>(&enumerator));
        if (FAILED(hr) || !enumerator) { release(); return false; }
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        if (FAILED(hr) || !device) { release(); return false; }
        hr = device->Activate(IID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void **>(&client));
        if (FAILED(hr) || !client) { release(); return false; }
        hr = client->GetMixFormat(&wfx);
        if (FAILED(hr) || !wfx) { release(); return false; }
        const bool isFloat = isFloatFormat(wfx);
        const bool isPcm16 = (wfx->wFormatTag == WAVE_FORMAT_PCM) && wfx->wBitsPerSample == 16;
        const bool isPcm24 = (wfx->wFormatTag == WAVE_FORMAT_PCM) && wfx->wBitsPerSample == 24;
        const bool isPcm32 = (wfx->wFormatTag == WAVE_FORMAT_PCM) && wfx->wBitsPerSample == 32;
        if (!isFloat && !isPcm16 && !isPcm24 && !isPcm32) { release(); return false; }
        // In shared mode a 1 second loopback buffer is plenty and the polling thread drains it often.
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                10000000, 0, wfx, nullptr);
        if (FAILED(hr)) { release(); return false; }
        hr = client->GetService(IID_IAudioCaptureClient, reinterpret_cast<void **>(&capture));
        if (FAILED(hr) || !capture) { release(); return false; }
        sampleRate_.store(static_cast<float>(wfx->nSamplesPerSec));
        hr = client->Start();
        if (FAILED(hr)) { release(); return false; }
        connected_.store(true);

        std::vector<float> mono;
        const UINT32 channels = std::max<UINT32>(1, wfx->nChannels);
        const UINT32 block = std::max<UINT32>(1, wfx->nBlockAlign);
        while (running_.load()) {
            UINT32 packet = 0;
            HRESULT hrPacket = capture->GetNextPacketSize(&packet);
            if (FAILED(hrPacket)) break;
            bool got = false;
            while (packet > 0 && running_.load()) {
                BYTE *data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                HRESULT hrGet = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(hrGet)) break;
                if (frames > 0) {
                    mono.resize(frames);
                    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) || !data) {
                        std::fill(mono.begin(), mono.end(), 0.0f);
                    } else if (isFloat) {
                        for (UINT32 i = 0; i < frames; ++i) {
                            float sum = 0.0f;
                            for (UINT32 c = 0; c < channels; ++c)
                                sum += reinterpret_cast<const float *>(data)[i * channels + c];
                            mono[i] = sum / static_cast<float>(channels);
                        }
                    } else if (isPcm16) {
                        for (UINT32 i = 0; i < frames; ++i) {
                            float sum = 0.0f;
                            for (UINT32 c = 0; c < channels; ++c)
                                sum += reinterpret_cast<const int16_t *>(data)[i * channels + c] / 32768.0f;
                            mono[i] = sum / static_cast<float>(channels);
                        }
                    } else if (isPcm24) {
                        for (UINT32 i = 0; i < frames; ++i) {
                            float sum = 0.0f;
                            for (UINT32 c = 0; c < channels; ++c) {
                                const BYTE *p = data + (i * channels + c) * block;
                                int32_t v = static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8) |
                                            (static_cast<int32_t>(static_cast<int8_t>(p[2])) << 16);
                                sum += static_cast<float>(v) / 8388608.0f;
                            }
                            mono[i] = sum / static_cast<float>(channels);
                        }
                    } else {
                        for (UINT32 i = 0; i < frames; ++i) {
                            float sum = 0.0f;
                            for (UINT32 c = 0; c < channels; ++c)
                                sum += static_cast<float>(reinterpret_cast<const int32_t *>(data)[i * channels + c]) / 2147483648.0f;
                            mono[i] = sum / static_cast<float>(channels);
                        }
                    }
                    append(mono.data(), mono.size());
                    got = true;
                }
                hrPacket = capture->ReleaseBuffer(frames);
                if (FAILED(hrPacket)) break;
                hrPacket = capture->GetNextPacketSize(&packet);
                if (FAILED(hrPacket)) break;
            }
            if (FAILED(hrPacket)) break;
            if (!got) Sleep(8);
        }
        connected_.store(false);
        client->Stop();
        release();
        return true;
    }

    void run()
    {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool uninit = SUCCEEDED(com);
        while (running_.load()) {
            const bool hadSession = runSession();
            connected_.store(false);
            if (!running_.load()) break;
            // No endpoint or a device change: retry quietly. A session that failed immediately is
            // retried slowly so a missing audio device does not spin a CPU core.
            if (!hadSession) Sleep(1500);
            else Sleep(300);
        }
        if (uninit) CoUninitialize();
    }

    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};
    std::thread thread_;
    std::mutex mutex_;
    std::array<float, RING> ring_{};
    size_t write_ = 0;
    std::chrono::steady_clock::time_point lastWrite_{};
    std::atomic<float> sampleRate_{48000.0f};
    std::atomic<uint64_t> generation_{0};
};
