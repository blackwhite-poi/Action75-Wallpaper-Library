// Build-time shader compiler for Prism Rift.
// Loads d3dcompiler_47.dll dynamically so the tool itself has no DirectX link dependency.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3dcompiler.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using D3DCompileFn = HRESULT(WINAPI *)(
    LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT,
    UINT, ID3DBlob **, ID3DBlob **);

std::string narrow(const wchar_t *wide) {
    if (!wide) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string text(static_cast<size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, text.data(), size, nullptr, nullptr);
    return text;
}

int compile(D3DCompileFn compileFn, const std::filesystem::path &source,
            const wchar_t *entry, const char *target, const std::filesystem::path &output) {
    std::ifstream input(source, std::ios::binary);
    if (!input) {
        std::wcerr << L"Cannot read shader: " << source.wstring() << L"\n";
        return 1;
    }
    const std::string sourceText((std::istreambuf_iterator<char>(input)),
                                 std::istreambuf_iterator<char>());
    const std::string sourceName = narrow(source.c_str());
    const std::string entryName = narrow(entry);
    ID3DBlob *bytecode = nullptr;
    ID3DBlob *errors = nullptr;
    const HRESULT hr = compileFn(sourceText.data(), sourceText.size(), sourceName.c_str(),
                                 nullptr, nullptr, entryName.c_str(), target,
                                 D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS,
                                 0, &bytecode, &errors);
    if (errors) {
        const char *text = static_cast<const char *>(errors->GetBufferPointer());
        if (FAILED(hr) || text) std::cerr << (text ? text : "");
        errors->Release();
    }
    if (FAILED(hr) || !bytecode) {
        std::cerr << "Shader compilation failed for " << narrow(entry) << " (" << target
                  << "): 0x" << std::hex << static_cast<unsigned long>(hr) << std::dec << "\n";
        if (bytecode) bytecode->Release();
        return 1;
    }
    std::ofstream out(output, std::ios::binary | std::ios::trunc);
    if (!out) {
        std::wcerr << L"Cannot write shader: " << output.wstring() << L"\n";
        bytecode->Release();
        return 1;
    }
    out.write(static_cast<const char *>(bytecode->GetBufferPointer()),
              static_cast<std::streamsize>(bytecode->GetBufferSize()));
    if (!out) {
        std::wcerr << L"Failed while writing shader: " << output.wstring() << L"\n";
        bytecode->Release();
        return 1;
    }
    std::cout << "compiled " << narrow(entry) << " (" << target << ") -> "
              << narrow(output.c_str()) << " [" << bytecode->GetBufferSize() << " bytes]\n";
    bytecode->Release();
    return 0;
}

} // namespace

int wmain(int argc, wchar_t **argv) {
    if (argc != 3) {
        std::wcerr << L"Usage: compile_shaders <shader.hlsl> <output-directory>\n";
        return 2;
    }
    const std::filesystem::path source(argv[1]);
    const std::filesystem::path outputDir(argv[2]);
    std::error_code ec;
    std::filesystem::create_directories(outputDir, ec);
    if (ec) {
        std::wcerr << L"Cannot create output directory: " << outputDir.wstring() << L"\n";
        return 1;
    }
    HMODULE compiler = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!compiler) {
        std::wcerr << L"d3dcompiler_47.dll is not available\n";
        return 1;
    }
    auto compileFn = reinterpret_cast<D3DCompileFn>(
        reinterpret_cast<void *>(GetProcAddress(compiler, "D3DCompile")));
    if (!compileFn) {
        std::wcerr << L"D3DCompile was not exported by d3dcompiler_47.dll\n";
        FreeLibrary(compiler);
        return 1;
    }
    int result = compile(compileFn, source, L"VSMain", "vs_5_0", outputDir / L"rift-vs.cso");
    if (!result) {
        result = compile(compileFn, source, L"PSMain", "ps_5_0", outputDir / L"rift-ps.cso");
    }
    FreeLibrary(compiler);
    return result;
}
