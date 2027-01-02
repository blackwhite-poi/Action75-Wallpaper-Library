// Expose standard Windows SDK WASAPI COM GUIDs for MSVC builds without modifying pickup.cpp.
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>

extern "C" {
const CLSID CLSID_MMDeviceEnumerator = __uuidof(MMDeviceEnumerator);
const IID IID_IMMDeviceEnumerator    = __uuidof(IMMDeviceEnumerator);
const IID IID_IAudioClient           = __uuidof(IAudioClient);
const IID IID_IAudioCaptureClient    = __uuidof(IAudioCaptureClient);
}
