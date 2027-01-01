#include "audio_in.h"

// clang-format off
#include <initguid.h>
// clang-format on

#include "../platform.h"

#include <algorithm>
#include <audioclient.h>
#include <cmath>
#include <cstring>
// clang-format off
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
// clang-format on
#include <ksmedia.h>
#include <memory>
#include <mmdeviceapi.h>
#include <new>

namespace {

template <typename T>
class ComPtr {
   public:
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ~ComPtr() {
        if (value) {
            value->Release();
        }
    }
    T** address() { return &value; }
    T* operator->() const { return value; }

   private:
    T* value = nullptr;
};

struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() {
        if (SUCCEEDED(result)) {
            CoUninitialize();
        }
    }
};

struct TaskMemory {
    void operator()(void* pointer) const { CoTaskMemFree(pointer); }
};

class Event {
   public:
    Event() : value(CreateEvent(nullptr, TRUE, FALSE, nullptr)) {}
    ~Event() {
        if (value) {
            CloseHandle(value);
        }
    }
    HANDLE value;
};

bool check(HRESULT result, const char* operation) {
    if (SUCCEEDED(result)) {
        return true;
    }
    log_err("WASAPI %s failed: 0x%08lx", operation, (unsigned long)result);
    return false;
}

std::string utf8(const wchar_t* text) {
    if (!text) {
        return {};
    }
    int length =
        WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string result(length, '\0');
    if (!WideCharToMultiByte(
            CP_UTF8, 0, text, -1, &result[0], length, nullptr, nullptr)) {
        return {};
    }
    result.pop_back();
    return result;
}

std::wstring utf16(const char* text) {
    int length =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring result(length, L'\0');
    if (!MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, &result[0], length)) {
        return {};
    }
    result.pop_back();
    return result;
}

struct SampleFormat {
    uint32_t rate = 0;
    uint16_t stride = 0;
    uint16_t bytes = 0;
    uint16_t valid_bits = 0;
    uint16_t left = 0;
    uint16_t right = 0;
    bool floating = false;

    bool init(const WAVEFORMATEX& format) {
        WORD tag = format.wFormatTag;
        DWORD mask = 0;
        valid_bits = format.wBitsPerSample;
        if (tag == WAVE_FORMAT_EXTENSIBLE) {
            if (format.cbSize < sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) {
                return false;
            }
            const auto& ext = (const WAVEFORMATEXTENSIBLE&)format;
            const GUID pcm = {STATIC_KSDATAFORMAT_SUBTYPE_PCM};
            const GUID ieee_float = {STATIC_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT};
            if (IsEqualGUID(ext.SubFormat, pcm)) {
                tag = WAVE_FORMAT_PCM;
            } else if (IsEqualGUID(ext.SubFormat, ieee_float)) {
                tag = WAVE_FORMAT_IEEE_FLOAT;
            } else {
                return false;
            }
            valid_bits = ext.Samples.wValidBitsPerSample;
            mask = ext.dwChannelMask;
        }
        floating = tag == WAVE_FORMAT_IEEE_FLOAT;
        if ((!floating && tag != WAVE_FORMAT_PCM) || format.nChannels == 0
            || format.nSamplesPerSec == 0 || format.wBitsPerSample % 8 != 0
            || (floating && format.wBitsPerSample != 32 && format.wBitsPerSample != 64)
            || (!floating && format.wBitsPerSample != 8 && format.wBitsPerSample != 16
                && format.wBitsPerSample != 24 && format.wBitsPerSample != 32)
            || valid_bits == 0 || valid_bits > format.wBitsPerSample
            || (floating && valid_bits != format.wBitsPerSample)) {
            return false;
        }
        rate = format.nSamplesPerSec;
        bytes = format.wBitsPerSample / 8;
        stride = format.nBlockAlign;
        if (uint32_t(bytes) * format.nChannels > stride) {
            return false;
        }
        right = format.nChannels == 1 ? 0 : 1;
        if (mask) {
            unsigned channel = 0;
            bool have_left = false, have_right = false;
            for (unsigned bit = 0; bit < 32; bit++) {
                if (!(mask & (DWORD(1) << bit))) {
                    continue;
                }
                if (bit == 0) {
                    left = channel;
                    have_left = true;
                } else if (bit == 1) {
                    right = channel;
                    have_right = true;
                }
                channel++;
            }
            if (channel != format.nChannels) {
                return false;
            }
            if (format.nChannels > 1 && (!have_left || !have_right)) {
                left = 0;
                right = 1;
            }
        }
        return true;
    }

    float sample(const BYTE* data) const {
        double value;
        if (floating) {
            if (bytes == 4) {
                float input;
                memcpy(&input, data, sizeof(input));
                value = input;
            } else {
                memcpy(&value, data, sizeof(value));
            }
        } else {
            uint32_t raw = 0;
            for (unsigned i = 0; i < bytes; i++) {
                raw |= uint32_t(data[i]) << (i * 8);
            }
            unsigned bits = bytes * 8;
            raw &= ~((uint32_t(1) << (bits - valid_bits)) - 1);
            int64_t signed_value = bytes == 1 ? int64_t(raw) - 128
                                   : raw & (uint32_t(1) << (bits - 1))
                                       ? int64_t(raw) - (int64_t(1) << bits)
                                       : int64_t(raw);
            value = double(signed_value) / double(uint64_t(1) << (bits - 1));
        }
        return std::isfinite(value) ? float(std::max(-1.0, std::min(1.0, value)))
                                    : 0.0f;
    }
};

class Capture {
   public:
    Capture(avs_audio_input_handler callback, void* data, const char* id)
        : callback(callback), data(data), id(id ? id : "") {}
    ~Capture() {
        if (thread) {
            SetEvent(stop.value);
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
        }
    }

    bool start() {
        if (!stop.value || !ready.value) {
            log_err("WASAPI cannot create capture events: %lu", GetLastError());
            return false;
        }
        thread = CreateThread(nullptr, 0, run, this, 0, nullptr);
        if (!thread) {
            log_err("WASAPI cannot create capture thread: %lu", GetLastError());
            return false;
        }
        return WaitForSingleObject(ready.value, INFINITE) == WAIT_OBJECT_0 && started;
    }

   private:
    avs_audio_input_handler callback;
    void* data;
    std::string id;
    Event stop, ready;
    HANDLE thread = nullptr;
    bool started = false;

    void deliver(const BYTE* buffer, uint64_t count, const SampleFormat& format) {
        AudioFrame frames[256];
        for (uint64_t offset = 0; offset < count;) {
            if (WaitForSingleObject(stop.value, 0) != WAIT_TIMEOUT) {
                return;
            }
            UINT32 length = UINT32(std::min<uint64_t>(count - offset, 256));
            for (UINT32 i = 0; i < length; i++) {
                if (!buffer) {
                    frames[i] = {0, 0};
                } else {
                    const BYTE* frame = buffer + size_t(offset + i) * format.stride;
                    frames[i] = {format.sample(frame + format.left * format.bytes),
                                 format.sample(frame + format.right * format.bytes)};
                }
            }
            callback(data, frames, format.rate, length);
            offset += length;
        }
    }

    static DWORD WINAPI run(void* self) {
        auto capture = (Capture*)self;
        capture->capture();
        SetEvent(capture->ready.value);
        return 0;
    }

    void capture() {
        ComApartment apartment;
        if (!check(apartment.result, "COM initialization")) {
            return;
        }
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioCaptureClient> source;
        if (!check(CoCreateInstance(__uuidof(MMDeviceEnumerator),
                                    nullptr,
                                    CLSCTX_ALL,
                                    __uuidof(IMMDeviceEnumerator),
                                    (void**)enumerator.address()),
                   "enumerator creation")) {
            return;
        }
        if (id.empty()) {
            if (!check(enumerator->GetDefaultAudioEndpoint(
                           eRender, eMultimedia, device.address()),
                       "default playback endpoint")) {
                return;
            }
        } else {
            auto wide_id = utf16(id.c_str());
            if (wide_id.empty()
                || !check(enumerator->GetDevice(wide_id.c_str(), device.address()),
                          "playback endpoint selection")) {
                return;
            }
        }
        if (!check(device->Activate(__uuidof(IAudioClient),
                                    CLSCTX_ALL,
                                    nullptr,
                                    (void**)client.address()),
                   "audio client activation")) {
            return;
        }
        WAVEFORMATEX* raw_format = nullptr;
        if (!check(client->GetMixFormat(&raw_format), "mix format query")) {
            return;
        }
        std::unique_ptr<WAVEFORMATEX, TaskMemory> owned_format(raw_format);
        SampleFormat format;
        if (!raw_format || !format.init(*raw_format)) {
            log_err("WASAPI unsupported playback mix format");
            return;
        }
        // Polling also supports loopback on Windows versions without event-driven
        // loopback.
        if (!check(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                      AUDCLNT_STREAMFLAGS_LOOPBACK,
                                      1000000,
                                      0,
                                      raw_format,
                                      nullptr),
                   "loopback initialization")
            || !check(client->GetService(__uuidof(IAudioCaptureClient),
                                         (void**)source.address()),
                      "capture service")
            || !check(client->Start(), "capture start")) {
            return;
        }
        started = true;
        SetEvent(ready.value);
        bool healthy = true;
        bool filling_silence = false;
        uint64_t last_packet_ms = GetTickCount64();
        uint64_t silence_frames = 0;
        while (healthy) {
            DWORD result = WaitForSingleObject(stop.value, 10);
            if (result == WAIT_OBJECT_0) {
                break;
            }
            if (result != WAIT_TIMEOUT) {
                log_err("WASAPI capture wait failed: %lu", GetLastError());
                break;
            }
            UINT32 pending = 0;
            healthy = check(source->GetNextPacketSize(&pending), "packet size query");
            while (healthy && pending
                   && WaitForSingleObject(stop.value, 0) == WAIT_TIMEOUT) {
                BYTE* buffer = nullptr;
                UINT32 count = 0;
                DWORD flags = 0;
                if (!check(source->GetBuffer(&buffer, &count, &flags, nullptr, nullptr),
                           "packet acquisition")) {
                    healthy = false;
                    break;
                }
                if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) {
                    log_debug("WASAPI capture discontinuity");
                }
                if (count > SIZE_MAX / format.stride) {
                    log_err("WASAPI packet exceeds addressable memory");
                } else {
                    deliver(flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : buffer,
                            count,
                            format);
                }
                last_packet_ms = GetTickCount64();
                silence_frames = 0;
                filling_silence = false;
                healthy = check(source->ReleaseBuffer(count), "packet release");
                if (healthy) {
                    healthy =
                        check(source->GetNextPacketSize(&pending), "packet size query");
                }
            }
            uint64_t idle_ms = GetTickCount64() - last_packet_ms;
            // Loopback may stop producing packets when playback becomes idle.
            if (healthy && (filling_silence || idle_ms >= 100)) {
                uint64_t elapsed_frames =
                    idle_ms / 1000 * format.rate + idle_ms % 1000 * format.rate / 1000;
                deliver(nullptr, elapsed_frames - silence_frames, format);
                silence_frames = elapsed_frames;
                filling_silence = true;
            }
        }
        check(client->Stop(), "capture stop");
    }
};

}  // namespace

AVS_Audio_Input* audio_in_start(avs_audio_input_handler callback,
                                void* data,
                                const char* id) {
    if (!callback) {
        return nullptr;
    }
    std::unique_ptr<Capture> capture(new (std::nothrow) Capture(callback, data, id));
    return capture && capture->start() ? capture.release() : nullptr;
}

void audio_in_stop(AVS_Audio_Input* audio_in) { delete (Capture*)audio_in; }

bool audio_in_devices(std::vector<AudioInputDevice>& devices) {
    devices.clear();
    ComApartment apartment;
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) {
        check(apartment.result, "device enumeration COM initialization");
        return false;
    }
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> collection;
    if (!check(CoCreateInstance(__uuidof(MMDeviceEnumerator),
                                nullptr,
                                CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator),
                                (void**)enumerator.address()),
               "enumerator creation")
        || !check(enumerator->EnumAudioEndpoints(
                      eRender, DEVICE_STATE_ACTIVE, collection.address()),
                  "playback endpoint enumeration")) {
        return false;
    }
    UINT count = 0;
    if (!check(collection->GetCount(&count), "endpoint count")) {
        return false;
    }
    for (UINT i = 0; i < count; i++) {
        ComPtr<IMMDevice> device;
        ComPtr<IPropertyStore> properties;
        if (FAILED(collection->Item(i, device.address()))) {
            continue;
        }
        LPWSTR raw_id = nullptr;
        if (FAILED(device->GetId(&raw_id))) {
            continue;
        }
        std::unique_ptr<wchar_t, TaskMemory> owned_id(raw_id);
        AudioInputDevice entry{utf8(raw_id), {}};
        if (entry.id.empty()) {
            continue;
        }
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, properties.address()))) {
            PROPVARIANT value = {};
            if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value))
                && value.vt == VT_LPWSTR) {
                entry.name = utf8(value.pwszVal);
            }
            PropVariantClear(&value);
        }
        if (entry.name.empty()) {
            entry.name = entry.id;
        }
        devices.push_back(std::move(entry));
    }
    return true;
}
