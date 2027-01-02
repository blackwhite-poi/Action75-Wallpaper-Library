# 镜阵音格 · Lenticular Audio Matrix (`lens-matrix-audio` v1.0.2)

- **接口与渲染**：Windows x64 Native Plugin · Direct3D 12 · Action75 ABI 2（`Action75GetWallpaper12`）
- **交互与音频说明**：
  - 仅通过宿主 `onEvent` 接收按键坐标/键码用于定位键帽折射波与共振方框，不记录、不存储、不上传任何按键内容。
  - 音频采集见 `src/wasapi_lens.hpp`：仅打开 Windows 默认播放端点的 WASAPI 共享模式输出回环（`eRender` + `AUDCLNT_STREAMFLAGS_LOOPBACK`），在内存内做 1024 点 FFT 转为 64 段频谱驱动画面；不访问麦克风，不落盘录音，无任何网络请求。
  - 文件读取仅限于包内 `layout.json` 与 `shaders/*.cso`；静态链接 MSVC 运行库（`/MT`），仅依赖系统库 `d3d12.dll`、`ole32.dll`、`KERNEL32.dll`。

## 从源码编译

需要 Windows x64、Visual Studio 2022（C++ 桌面组件）、Windows SDK 与 CMake >= 3.20，并指向 `Action75-Wallpaper` 仓库中的公开 SDK 与 `nlohmann/json` 目录：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DACTION75_SDK_INCLUDE="<Action75-Wallpaper>\skills\action75-wallpaper-author\sdk" `
  -DACTION75_SDK_VENDOR="<Action75-Wallpaper>\vendor-source\windows-native"
cmake --build build --config Release --parallel
cmake --install build --config Release --prefix dist-pack
```

`dist-pack` 即为可直接导入 Action75 的成品目录。
