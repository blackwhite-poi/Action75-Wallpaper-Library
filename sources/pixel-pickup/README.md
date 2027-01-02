# 透镜拾音器 · Lens Pickup (`pixel-pickup` v1.2.3)

- **接口与渲染**：Windows x64 Native Plugin · Direct3D 11 · Action75 ABI 1（`Action75GetWallpaper`）
- **交互与音频说明**：
  - 仅通过宿主 `onEvent` 接收按键坐标与长按起止时间用于折射波、蓄能与连击热度，松开或 `A75_INPUT_RESET` 时立即清零，不记录、不落盘、不上传任何按键内容。
  - 音频采集见 `engine/audio_tap.h` 与 `engine/audio_spectrum.h`：仅打开 Windows 默认播放端点的 WASAPI 共享模式输出回环（`eRender` + `AUDCLNT_STREAMFLAGS_LOOPBACK`），在内存内 8192 采样环形缓冲区做 1024 点 FFT 转为 16 段频谱与 32 点示波波形；不访问麦克风，不落盘录音，无任何网络请求。
  - 文件读取仅限于包内 `shaders/rift-vs.cso` 与 `shaders/rift-ps.cso`；静态链接 MSVC 运行库（`/MT`），仅依赖系统库 `ole32.dll`、`KERNEL32.dll`。

## 从源码编译（推荐：VS 2022 + CMake）

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DACTION75_SDK_INCLUDE="<Action75-Wallpaper>\skills\action75-wallpaper-author\sdk" `
  -DACTION75_SDK_VENDOR="<Action75-Wallpaper>\vendor-source\windows-native"
cmake --build build --config Release --parallel
cmake --install build --config Release --prefix dist-pack
```

`dist-pack` 即为可直接导入 Action75 的成品目录。

> 备注：原版亦支持 MinGW `g++` 编译（`-std=c++17 -O2 -shared -static engine/pickup.cpp engine/pickup.def -ld3d11 -lole32 -luuid -lwinmm`）与 `tools/compile_shaders.cpp` 独立编译着色器；为与 Action75 官方 VS 2022 `/MT` 构建链路保持一致并减小 DLL 体积，本 PR 中的 `packs/透镜拾音器.zip` 已统一由上述 MSVC CMake 工程编译产出。
