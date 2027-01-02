# 6 款投稿壁纸源码说明与编译指南

本目录包含本次 PR 投稿的 6 款原生互动壁纸对应版本的完整可编译源码，全部支持使用同一套 **Windows x64 + Visual Studio 2022 + Windows SDK + CMake (>= 3.20)** 工具链直接从源码编译、运行单元测试并导出完整可导入壁纸包。

## 目录一览与安全/权限审计摘要

| 目录 | 壁纸名称 | 版本 | 渲染 / ABI | 按键事件处理 | 系统音频采集 | 运行库依赖（`dumpbin /dependents`） |
|---|---|---|---|---|---|---|
| `sources/opal-fluid` | 流光曜墨 (`opal-fluid`) | `1.1.0` | D3D12 / ABI 2 | 仅使用坐标与按住状态驱动流体涡旋，不记录按键 | 无 | `d3d12.dll`, `KERNEL32.dll` |
| `sources/sunlit-ripples` | 浮光水镜 (`sunlit-ripples`) | `1.0.0` | D3D12 / ABI 2 | 仅使用坐标与时间驱动 3D 水面涟漪，不记录按键 | 无 | `d3d12.dll`, `KERNEL32.dll` |
| `sources/underwater-canopy` | 水底光界 (`underwater-canopy`) | `1.2.0` | D3D12 / ABI 2 | 仅使用坐标与按住状态驱动气泡与水面波纹，不记录按键 | 无 | `d3d12.dll`, `KERNEL32.dll` |
| `sources/sunset-doves` | 晴暮飞鸽 (`sunset-doves`) | `1.0.0` | D3D12 / ABI 2 | 仅使用坐标惊起白鸽并读取包内 3 张云贴图，不记录按键 | 无 | `d3d12.dll`, `ole32.dll`, `KERNEL32.dll` |
| `sources/lens-matrix-audio` | 镜阵音格 (`lens-matrix-audio`) | `1.0.2` | D3D12 / ABI 2 | 仅匹配 `layout.json` 键帽位置触发折射波与方框，不记录按键 | 仅内存内 WASAPI 播放输出回环（`src/wasapi_lens.hpp`） | `d3d12.dll`, `ole32.dll`, `KERNEL32.dll` |
| `sources/pixel-pickup` | 透镜拾音器 (`pixel-pickup`) | `1.2.3` | D3D11 / ABI 1 | 仅使用坐标与长按时长驱动折射波/热度，不记录按键 | 仅内存内 WASAPI 播放输出回环（`engine/audio_tap.h`） | `ole32.dll`, `KERNEL32.dll` |

### 隐私与设备安全要点
1. **无网络、无落盘、无注册表写入**：6 款插件均不调用 WinHTTP/WinSock/URL 等任何网络 API，不向磁盘或注册表写入任何文件或日志，仅只读加载各自 `pack_dir` 内的着色器（`.cso`）、贴图（`.png`）或键位几何（`layout.json`）。
2. **仅捕获播放回环、不触碰麦克风**：`lens-matrix-audio` 与 `pixel-pickup` 仅通过 `IMMDeviceEnumerator::GetDefaultAudioEndpoint(eRender, eConsole)` + `AUDCLNT_STREAMFLAGS_LOOPBACK` 读取系统当前播放音频流，在内存环形缓冲区内完成 1024 点 FFT 提取频谱/波形后即覆盖丢弃，不采集麦克风、不保存原始音频。
3. **全量静态链接运行库（`/MT`）**：6 款 DLL 均无外部 `VCRUNTIME140` / `MSVCP140` 或第三方 DLL 依赖。

---

## 一键从源码编译全部 6 款壁纸

准备环境：
- Windows 10/11 x64
- Visual Studio 2022（含 C++ 桌面开发组件与 MSVC x64 工具集）
- Windows 10/11 SDK（提供 `fxc.exe` 与 `d3dcompiler_47.dll`）
- CMake >= 3.20
- 本机已有一份 `Action75-Wallpaper` 仓库（提供公开 SDK 头文件与 `nlohmann/json.hpp`）

在本仓库根目录的 PowerShell 中执行：

```powershell
$Action75Repo = "C:\path\to\Action75-Wallpaper"
$SdkInclude   = Join-Path $Action75Repo "skills\action75-wallpaper-author\sdk"
$SdkVendor    = Join-Path $Action75Repo "vendor-source\windows-native"
$WorkDir      = Join-Path $env:TEMP "action75-build-six"

$Wallpapers = @(
  "opal-fluid",
  "sunlit-ripples",
  "underwater-canopy",
  "sunset-doves",
  "lens-matrix-audio",
  "pixel-pickup"
)

foreach ($id in $Wallpapers) {
  $src  = Join-Path "sources" $id
  $bld  = Join-Path $WorkDir "build-$id"
  $pack = Join-Path $WorkDir "pack-$id"

  cmake -S $src -B $bld -G "Visual Studio 17 2022" -A x64 `
    "-DACTION75_SDK_INCLUDE=$SdkInclude" `
    "-DACTION75_SDK_VENDOR=$SdkVendor"
  if ($LASTEXITCODE -ne 0) { throw "Configure failed: $id" }

  cmake --build $bld --config Release --parallel
  if ($LASTEXITCODE -ne 0) { throw "Build failed: $id" }

  if (Test-Path (Join-Path $bld "CTestTestfile.cmake")) {
    ctest --test-dir $bld -C Release --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "CTest failed: $id" }
  }

  cmake --install $bld --config Release --prefix $pack
  if ($LASTEXITCODE -ne 0) { throw "Install failed: $id" }
}
```

编译安装完成后，`$WorkDir\pack-<id>` 即为每款壁纸对应的完整可导入目录，可直接压缩为 ZIP（确保 `manifest.json` 位于压缩包根目录）或使用 `Action75-Wallpaper` 的 `tools/wallpaper_parameters.py --require-english` 及 `skills/action75-wallpaper-author/scripts/trace.py --hardware --fixture-execution-mode sandbox` 进行双语参数与 0.6.0 沙盒验证。
