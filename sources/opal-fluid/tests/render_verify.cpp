#include "Action75Wallpaper12.h"

#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

static void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
static void hr(HRESULT result, const char* why) {
    check(SUCCEEDED(result), why);
}

static void writeRawRgba(const std::filesystem::path& path, const std::vector<uint8_t>& rgba) {
    std::ofstream f(path, std::ios::binary);
    check(static_cast<bool>(f), "Open output RGBA file");
    f.write(reinterpret_cast<const char*>(rgba.data()), static_cast<std::streamsize>(rgba.size()));
    check(static_cast<bool>(f), "Write output RGBA file");
}

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc >= 2, "Usage: render_verify <pack_dir> [out_raw_dir]");
        const auto packDir = std::filesystem::absolute(argv[1]);
        const bool dumpFrames = (argc >= 3);
        const std::filesystem::path outDir = dumpFrames ? std::filesystem::absolute(argv[2]) : std::filesystem::path{};
        if (dumpFrames) std::filesystem::create_directories(outDir);

        HMODULE module = LoadLibraryW((packDir / L"wallpaper.dll").c_str());
        check(module != nullptr, "Load wallpaper.dll");
        auto get = reinterpret_cast<A75GetWallpaper12>(GetProcAddress(module, "Action75GetWallpaper12"));
        check(get && !get(1) && get(2), "Negotiate ABI 2");
        const A75Wallpaper12* api = get(2);

        ComPtr<IDXGIFactory4> factory;
        ComPtr<IDXGIAdapter1> hwAdapter;
        ComPtr<ID3D12Device> device;
        hr(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "DXGI factory");
        for (UINT idx = 0; factory->EnumAdapters1(idx, &hwAdapter) != DXGI_ERROR_NOT_FOUND; ++idx) {
            DXGI_ADAPTER_DESC1 ad{};
            hwAdapter->GetDesc1(&ad);
            if (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
                hwAdapter.Reset();
                continue;
            }
            if (SUCCEEDED(D3D12CreateDevice(hwAdapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
                std::printf("D3D12 adapter: %ls\n", ad.Description);
                break;
            }
            hwAdapter.Reset();
        }
        if (!device) {
            ComPtr<IDXGIAdapter> warp;
            hr(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)), "WARP adapter");
            hr(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "WARP D3D12 device");
            std::puts("D3D12 adapter: WARP");
        }

        ComPtr<ID3D12CommandQueue> queue;
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> commands;
        ComPtr<ID3D12Fence> fence;
        D3D12_COMMAND_QUEUE_DESC q{};
        hr(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)), "Queue");
        hr(device->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&allocator)), "Allocator");
        hr(device->CreateCommandList(0, q.Type, allocator.Get(), nullptr, IID_PPV_ARGS(&commands)), "Command list");
        hr(commands->Close(), "Close initial list");
        hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "Fence");

        constexpr UINT W = 1920, H = 720;
        ComPtr<ID3D12Resource> target, readback;
        ComPtr<ID3D12DescriptorHeap> rtvHeap;
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = W;
        desc.Height = H;
        desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.DepthOrArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        hr(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                           D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&target)),
           "Target");
        D3D12_DESCRIPTOR_HEAP_DESC viewDesc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        hr(device->CreateDescriptorHeap(&viewDesc, IID_PPV_ARGS(&rtvHeap)), "RTV heap");
        const auto rtv = rtvHeap->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(target.Get(), nullptr, rtv);

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
        UINT64 totalBytes = 0;
        device->GetCopyableFootprints(&desc, 0, 1, 0, &fp, nullptr, nullptr, &totalBytes);
        D3D12_RESOURCE_DESC rbDesc{};
        rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rbDesc.Width = totalBytes;
        rbDesc.Height = 1;
        rbDesc.DepthOrArraySize = 1;
        rbDesc.MipLevels = 1;
        rbDesc.SampleDesc = {1, 0};
        rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        hr(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                                           D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback)),
           "Readback");

        A75Create12 init{sizeof(init), W, H, device.Get(), packDir.c_str(), "{}", nullptr, nullptr};
        void* instance = api->create(&init);
        check(instance != nullptr, "Create opal-fluid instance");

        UINT64 fenceVal = 0;
        double simSec = 0.0;
        std::vector<uint8_t> rgba(static_cast<size_t>(W) * H * 4);

        auto renderFrame = [&](bool doReadback) -> int32_t {
            hr(allocator->Reset(), "Reset allocator");
            hr(commands->Reset(allocator.Get(), nullptr), "Reset commands");
            D3D12_VIEWPORT vp{0, 0, float(W), float(H), 0, 1};
            D3D12_RECT sc{0, 0, LONG(W), LONG(H)};
            commands->RSSetViewports(1, &vp);
            commands->RSSetScissorRects(1, &sc);
            commands->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            A75Frame12 frame{sizeof(frame), W, H, simSec, commands.Get(), target.Get(), rtv};
            const int32_t sched = api->render(instance, &frame);
            check(sched >= -1, "Render returned error");
            if (doReadback) {
                D3D12_RESOURCE_BARRIER barrier{};
                barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition = {target.Get(), 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE};
                commands->ResourceBarrier(1, &barrier);
                D3D12_TEXTURE_COPY_LOCATION dst{};
                dst.pResource = readback.Get();
                dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                dst.PlacedFootprint = fp;
                D3D12_TEXTURE_COPY_LOCATION src{};
                src.pResource = target.Get();
                src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                commands->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
                commands->ResourceBarrier(1, &barrier);
            }
            hr(commands->Close(), "Close commands");
            ID3D12CommandList* lists[] = {commands.Get()};
            queue->ExecuteCommandLists(1, lists);
            hr(queue->Signal(fence.Get(), ++fenceVal), "Signal fence");
            hr(fence->SetEventOnCompletion(fenceVal, nullptr), "Wait fence");
            if (doReadback) {
                uint8_t* mapped = nullptr;
                D3D12_RANGE r{0, static_cast<SIZE_T>(totalBytes)};
                hr(readback->Map(0, &r, reinterpret_cast<void**>(&mapped)), "Map readback");
                for (UINT y = 0; y < H; ++y) {
                    std::memcpy(rgba.data() + static_cast<size_t>(y) * W * 4,
                                mapped + static_cast<size_t>(y) * fp.Footprint.RowPitch,
                                static_cast<size_t>(W) * 4);
                }
                D3D12_RANGE wRange{0, 0};
                readback->Unmap(0, &wRange);
            }
            return sched;
        };

        auto stepFrames = [&](int count) {
            for (int i = 0; i < count; ++i) {
                simSec += 1.0 / 60.0;
                renderFrame(false);
            }
        };

        auto emit = [&](uint32_t type, const char* code, float x, float y, const char* json = "{}") {
            A75Event e{sizeof(e), type, W, H, simSec, x, y, code, json};
            api->on_event(instance, &e);
        };

        auto meanRgb = [&](const std::vector<uint8_t>& buf) {
            double sum = 0.0;
            for (size_t i = 0; i < buf.size(); i += 4) sum += buf[i] + buf[i + 1] + buf[i + 2];
            return sum / (static_cast<double>(W) * H * 3.0);
        };

        auto premulViolations = [&](const std::vector<uint8_t>& buf) {
            size_t viol = 0;
            for (size_t i = 0; i < buf.size(); i += 4) {
                if (buf[i] > buf[i + 3] || buf[i + 1] > buf[i + 3] || buf[i + 2] > buf[i + 3]) ++viol;
            }
            return viol;
        };

        // 1. Idle Obsidian Opal (Style 0)
        stepFrames(24);
        renderFrame(true);
        const double idleMean = meanRgb(rgba);
        check(premulViolations(rgba) == 0, "Zero premul violations on idle");
        if (dumpFrames) writeRawRgba(outDir / L"01_idle_obsidian.rgba", rgba);

        // 2. Typing swirls -> hero preview
        const char* keys[] = {"KeyS", "KeyD", "KeyF", "KeyG", "KeyH", "KeyJ"};
        for (int i = 0; i < 6; ++i) {
            const float kx = 0.19f + 0.07f * i;
            emit(A75_KEY_DOWN, keys[i], kx, 0.56f);
            stepFrames(3);
            emit(A75_KEY_UP, keys[i], kx, 0.56f);
            stepFrames(3);
        }
        stepFrames(14);
        renderFrame(true);
        if (dumpFrames) writeRawRgba(outDir / L"hero_preview.rgba", rgba);

        // 3. Spacebar surge
        emit(A75_KEY_DOWN, "Space", 0.45f, 0.88f);
        stepFrames(3);
        emit(A75_KEY_UP, "Space", 0.45f, 0.88f);
        stepFrames(18);
        renderFrame(true);
        if (dumpFrames) writeRawRgba(outDir / L"04_space_surge.rgba", rgba);

        // 4. Style 1: Porcelain Opal (verify smooth continuous fluid & high brightness!)
        emit(A75_SETTINGS, "", 0, 0, R"({"fluidPalette":1})");
        stepFrames(18);
        renderFrame(true);
        const double porcMean = meanRgb(rgba);
        check(porcMean > 130.0, "Porcelain Opal should be bright and luminous");
        if (dumpFrames) writeRawRgba(outDir / L"05_style_porcelain.rgba", rgba);

        // 5. Style 2: Smokey Ink Rift
        emit(A75_SETTINGS, "", 0, 0, R"({"fluidPalette":2})");
        stepFrames(18);
        renderFrame(true);
        if (dumpFrames) writeRawRgba(outDir / L"06_style_smokey.rgba", rgba);

        // 6. Style 3: Liquid Prism
        emit(A75_SETTINGS, "", 0, 0, R"({"fluidPalette":3})");
        stepFrames(18);
        renderFrame(true);
        if (dumpFrames) writeRawRgba(outDir / L"07_style_prism.rgba", rgba);

        // 7. Contract QA: backgroundBrightness scaling & backgroundOpacity = 0% independence!
        emit(A75_SETTINGS, "", 0, 0, R"({"fluidPalette":0,"opalBrightness":1.45,"fluidOpacity":100,"backgroundOpacity":100,"backgroundBrightness":100})");
        stepFrames(10);
        emit(A75_PAUSE, "", 0, 0);

        emit(A75_SETTINGS, "", 0, 0, R"({"fluidOpacity":0,"backgroundOpacity":100,"backgroundBrightness":0})");
        renderFrame(true);
        const double bg0 = meanRgb(rgba);
        check(bg0 == 0.0, "Exact 0.0 black at 0% bgBrightness with fluidOpacity=0");

        emit(A75_SETTINGS, "", 0, 0, R"({"fluidOpacity":0,"backgroundOpacity":100,"backgroundBrightness":100})");
        renderFrame(true);
        const double bg100 = meanRgb(rgba);

        emit(A75_SETTINGS, "", 0, 0, R"({"fluidOpacity":0,"backgroundOpacity":100,"backgroundBrightness":200})");
        renderFrame(true);
        const double bg200 = meanRgb(rgba);
        check(bg0 < bg100 && bg100 < bg200, "Monotonic backgroundBrightness scaling");

        emit(A75_SETTINGS, "", 0, 0, R"({"fluidOpacity":100,"backgroundOpacity":0,"backgroundBrightness":0})");
        renderFrame(true);
        auto op0_b0 = rgba;
        check(premulViolations(op0_b0) == 0, "Zero premul violations at backgroundOpacity=0");
        if (dumpFrames) writeRawRgba(outDir / L"08_opacity_0.rgba", op0_b0);

        emit(A75_SETTINGS, "", 0, 0, R"({"fluidOpacity":100,"backgroundOpacity":0,"backgroundBrightness":200})");
        renderFrame(true);
        int maxDiff = 0;
        for (size_t i = 0; i < rgba.size(); ++i) {
            maxDiff = std::max(maxDiff, std::abs(int(rgba[i]) - int(op0_b0[i])));
        }
        check(maxDiff == 0, "backgroundBrightness must not leak when backgroundOpacity=0");

        const int32_t pausedSched = renderFrame(false);
        check(pausedSched == -1, "Paused render returns -1 sleep");

        emit(A75_RESUME, "", 0, 0);
        emit(A75_INPUT_RESET, "", 0, 0);
        api->destroy(instance);
        FreeLibrary(module);

        std::printf("D3D12 ABI2 QA PASSED: idleMean=%.2f porcMean=%.2f bgMeans=[%.2f, %.2f, %.2f] op0Diff=%d premulViol=0\n",
                    idleMean, porcMean, bg0, bg100, bg200, maxDiff);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "VERIFY FAILED: %s\n", e.what());
        return 1;
    }
}
