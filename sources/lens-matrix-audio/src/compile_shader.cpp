#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>

static std::string wideToAscii(const wchar_t *w) {
    std::string out;
    if (!w) return out;
    while (*w) { out.push_back(static_cast<char>(*w & 0x7Fu)); ++w; }
    return out;
}

int wmain(int argc, wchar_t **argv) {
    if (argc != 5) return 2;
    const std::string entry = wideToAscii(argv[2]);
    const std::string profile = wideToAscii(argv[3]);
    Microsoft::WRL::ComPtr<ID3DBlob> blob, errors;
    const HRESULT hr = D3DCompileFromFile(
        argv[1], nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
        entry.c_str(), profile.c_str(),
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0, &blob, &errors);
    if (errors && errors->GetBufferSize() > 0) {
        fwrite(errors->GetBufferPointer(), 1, errors->GetBufferSize(), stderr);
    }
    if (FAILED(hr) || !blob) return 1;
    return FAILED(D3DWriteBlobToFile(blob.Get(), argv[4], TRUE)) ? 1 : 0;
}
