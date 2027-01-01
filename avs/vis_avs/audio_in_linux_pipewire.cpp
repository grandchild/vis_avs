#include "audio_in.h"

#ifndef NO_PIPEWIRE
#include "audio_libpipewire.h"

#include "../platform.h"

#include <algorithm>
#include <cstring>
#include <memory>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

static int connect_stream(LibPipewire* pw);

static void capture_buffer(LibPipewire* pw, const spa_buffer* buffer) {
    if (pw->format.info.raw.rate == 0 || buffer == nullptr || buffer->n_datas != 1
        || buffer->datas == nullptr) {
        return;
    }
    const auto& plane = buffer->datas[0];
    if (plane.chunk == nullptr || plane.maxsize == 0) {
        return;
    }
    const auto& chunk = *plane.chunk;
    if (chunk.flags & SPA_CHUNK_FLAG_CORRUPTED) {
        return;
    }
    const bool silent = (chunk.flags & SPA_CHUNK_FLAG_EMPTY) != 0;
    if (!silent && plane.data == nullptr) {
        return;
    }
    const uint32_t stride = chunk.stride == 0 ? sizeof(AudioFrame) : chunk.stride;
    if (chunk.stride < 0 || stride < sizeof(AudioFrame)) {
        return;
    }
    const uint32_t num_frames = std::min(chunk.size, plane.maxsize) / stride;
    if (num_frames == 0) {
        return;
    }
    pw->last_buffer = std::chrono::steady_clock::now();
    pw->silence_frames = 0;
    uint32_t offset = chunk.offset % plane.maxsize;
    AudioFrame frames[256] = {};
    for (uint32_t start = 0; start < num_frames;) {
        const uint32_t count = std::min<uint32_t>(num_frames - start, 256);
        if (!silent) {
            for (uint32_t i = 0; i < count; ++i) {
                const size_t first =
                    std::min<size_t>(sizeof(AudioFrame), plane.maxsize - offset);
                memcpy(&frames[i], (const uint8_t*)plane.data + offset, first);
                if (first < sizeof(AudioFrame)) {
                    memcpy((uint8_t*)&frames[i] + first,
                           plane.data,
                           sizeof(AudioFrame) - first);
                }
                offset = ((uint64_t)offset + stride) % plane.maxsize;
            }
        }
        pw->user_callback(pw->user_data, frames, pw->format.info.raw.rate, count);
        start += count;
    }
}

static void on_silence(void* data, uint64_t) {
    auto pw = (LibPipewire*)data;
    const auto now = std::chrono::steady_clock::now();
    if (pw->loop && now >= pw->next_reconnect
        && (pw->state == PW_STREAM_STATE_ERROR
            || pw->state == PW_STREAM_STATE_UNCONNECTED
            || pw->state == PW_STREAM_STATE_CONNECTING)) {
        if (pw->stream) {
            pw->stream_destroy(pw->stream);
            pw->stream = nullptr;
        }
        connect_stream(pw);
    }
    if (pw->capture_rate == 0) {
        return;
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - pw->last_buffer)
                             .count();
    if (elapsed < 100 && pw->silence_frames == 0) {
        return;
    }
    // A stalled or disconnected stream must not leave the last waveform playing.
    const uint64_t total = uint64_t(elapsed) / 1000 * pw->capture_rate
                           + uint64_t(elapsed) % 1000 * pw->capture_rate / 1000;
    uint64_t remaining = std::min<uint64_t>(total - pw->silence_frames,
                                            std::max(pw->capture_rate / 10, 1u));
    AudioFrame frames[256] = {};
    while (remaining) {
        const uint32_t count = uint32_t(std::min<uint64_t>(remaining, 256));
        pw->user_callback(pw->user_data, frames, pw->capture_rate, count);
        remaining -= count;
    }
    pw->silence_frames = total;
}

static void on_process(void* data) {
    auto pw = (LibPipewire*)data;
    if (pw->stream == nullptr) {
        return;
    }
    auto buffer = pw->stream_dequeue_buffer(pw->stream);
    if (buffer == nullptr) {
        return;
    }
    capture_buffer(pw, buffer->buffer);
    pw->stream_queue_buffer(pw->stream, buffer);
}

static void on_stream_param_changed(void* data,
                                    uint32_t id,
                                    const struct spa_pod* param) {
    auto pw = (LibPipewire*)data;

    if (id != SPA_PARAM_Format) {
        return;
    }
    pw->format = {};
    spa_audio_info format = {};
    if (param == nullptr
        || spa_format_parse(param, &format.media_type, &format.media_subtype) < 0
        || format.media_type != SPA_MEDIA_TYPE_audio
        || format.media_subtype != SPA_MEDIA_SUBTYPE_raw
        || spa_format_audio_raw_parse(param, &format.info.raw) < 0
        || format.info.raw.format != SPA_AUDIO_FORMAT_F32
        || format.info.raw.channels != 2 || format.info.raw.rate == 0
        || format.info.raw.position[0] != SPA_AUDIO_CHANNEL_FL
        || format.info.raw.position[1] != SPA_AUDIO_CHANNEL_FR) {
        return;
    }
    pw->format = format;
    pw->capture_rate = format.info.raw.rate;
    pw->last_buffer = std::chrono::steady_clock::now();
    pw->silence_frames = 0;
}

static void on_stream_state_changed(void* data,
                                    pw_stream_state,
                                    pw_stream_state state,
                                    const char* error) {
    auto pw = (LibPipewire*)data;
    pw->state = state;
    pw->thread_loop_signal(pw->loop, false);
    if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED) {
        pw->format = {};
    }
    if (state == PW_STREAM_STATE_ERROR) {
        log_err("PipeWire stream error: %s",
                error != nullptr ? error : "unknown error");
    }
}

static const pw_stream_events stream_events = []() {
    pw_stream_events events = {};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.state_changed = on_stream_state_changed;
    events.param_changed = on_stream_param_changed;
    events.process = on_process;
    return events;
}();

static int connect_stream(LibPipewire* pw) {
    pw->state = PW_STREAM_STATE_UNCONNECTED;
    pw->next_reconnect = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    auto props = pw->properties_new(PW_KEY_MEDIA_TYPE,
                                    "Audio",
                                    PW_KEY_STREAM_CAPTURE_SINK,
                                    "true",
                                    PW_KEY_TARGET_OBJECT,
                                    pw->device_id.c_str(),
                                    PW_KEY_MEDIA_CATEGORY,
                                    "Capture",
                                    PW_KEY_MEDIA_ROLE,
                                    "Music",
                                    nullptr);
    if (!props) {
        return -ENOMEM;
    }
    pw->stream = pw->stream_new_simple(
        pw->thread_loop_get_loop(pw->loop), "Visuals Audio", props, &stream_events, pw);
    if (!pw->stream) {
        return errno ? -errno : -EIO;
    }
    uint8_t buffer[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    spa_audio_info_raw info = {};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.channels = 2;
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    const spa_pod* params[] = {
        spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info)};
    int result = pw->stream_connect(
        pw->stream,
        PW_DIRECTION_INPUT,
        PW_ID_ANY,
        (pw_stream_flags)(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS),
        params,
        1);
    if (result >= 0) {
        pw->next_reconnect = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    }
    return result;
}

AVS_Audio_Input* audio_in_start(avs_audio_input_handler callback,
                                void* data,
                                const char* device_id) {
    if (callback == nullptr) {
        return nullptr;
    }
    if (device_id && *device_id) {
        std::vector<AudioInputDevice> devices;
        if (!audio_in_devices(devices)
            || std::none_of(devices.begin(),
                            devices.end(),
                            [device_id](const AudioInputDevice& device) {
                                return device.id == device_id;
                            })) {
            log_err("PipeWire playback endpoint not found: %s", device_id);
            return nullptr;
        }
    }
    auto pw = std::make_unique<LibPipewire>(callback, data);
    if (!pw->loaded) {
        log_warn("failed to load PipeWire: %s", pw->load_error.c_str());
        return nullptr;
    }
    pw->loop = pw->thread_loop_new("AVS audio", nullptr);
    if (pw->loop == nullptr) {
        log_err("failed to create PipeWire thread loop");
        return nullptr;
    }
    pw->device_id = device_id ? device_id : "";
    pw->silence_timer =
        pw_loop_add_timer(pw->thread_loop_get_loop(pw->loop), on_silence, pw.get());
    timespec interval = {0, 20000000};
    if (pw->silence_timer == nullptr
        || pw_loop_update_timer(pw->thread_loop_get_loop(pw->loop),
                                pw->silence_timer,
                                &interval,
                                &interval,
                                false)
               < 0) {
        log_err("failed to create PipeWire silence timer");
        return nullptr;
    }

    pw->thread_loop_lock(pw->loop);
    int result = connect_stream(pw.get());
    if (result < 0) {
        pw->thread_loop_unlock(pw->loop);
        log_err("failed to connect PipeWire stream: %s", strerror(-result));
        return nullptr;
    }
    result = pw->thread_loop_start(pw->loop);
    if (result < 0) {
        pw->thread_loop_unlock(pw->loop);
        log_err("failed to start PipeWire thread loop: %s", strerror(-result));
        return nullptr;
    }
    pw->loop_started = true;
    timespec deadline = {};
    result = pw->thread_loop_get_time(pw->loop, &deadline, 3000000000ll);
    while (result >= 0 && pw->state == PW_STREAM_STATE_CONNECTING) {
        result = pw->thread_loop_timed_wait_full(pw->loop, &deadline);
    }
    const bool connected = result >= 0
                           && (pw->state == PW_STREAM_STATE_PAUSED
                               || pw->state == PW_STREAM_STATE_STREAMING);
    pw->thread_loop_unlock(pw->loop);
    if (!connected) {
        log_err("PipeWire capture startup failed: %s",
                result < 0 ? strerror(-result) : "stream disconnected");
        return nullptr;
    }
    return pw.release();
}

void audio_in_stop(AVS_Audio_Input* audio_in) { delete (LibPipewire*)audio_in; }

struct DeviceEnumeration {
    LibPipewire* pw;
    std::vector<AudioInputDevice>& devices;
    spa_hook core_listener = {};
    spa_hook registry_listener = {};
    int sequence = 0;
    bool done = false;
    bool failed = false;
};

static void on_device(void* data,
                      uint32_t,
                      uint32_t,
                      const char* type,
                      uint32_t,
                      const spa_dict* props) {
    if (strcmp(type, PW_TYPE_INTERFACE_Node) || props == nullptr) {
        return;
    }
    const char* media_class = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
    const char* name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
    if (media_class == nullptr || strncmp(media_class, "Audio/Sink", 10)
        || name == nullptr) {
        return;
    }
    const char* description = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
    if (description == nullptr) {
        description = spa_dict_lookup(props, PW_KEY_NODE_NICK);
    }
    auto enumeration = (DeviceEnumeration*)data;
    enumeration->devices.push_back({name, description ? description : name});
}

static void on_enumeration_done(void* data, uint32_t id, int sequence) {
    auto enumeration = (DeviceEnumeration*)data;
    if (id == PW_ID_CORE && sequence == enumeration->sequence) {
        enumeration->done = true;
        enumeration->pw->thread_loop_signal(enumeration->pw->loop, false);
    }
}

static void on_enumeration_error(void* data, uint32_t, int, int, const char* message) {
    auto enumeration = (DeviceEnumeration*)data;
    enumeration->failed = true;
    log_err("PipeWire enumeration failed: %s", message ? message : "unknown error");
    enumeration->pw->thread_loop_signal(enumeration->pw->loop, false);
}

bool audio_in_devices(std::vector<AudioInputDevice>& devices) {
    devices.clear();
    DeviceEnumeration enumeration{nullptr, devices};
    LibPipewire pw(nullptr, nullptr);
    enumeration.pw = &pw;
    if (!pw.loaded
        || (pw.loop = pw.thread_loop_new("AVS devices", nullptr)) == nullptr) {
        return false;
    }
    pw.context = pw.context_new(pw.thread_loop_get_loop(pw.loop), nullptr, 0);
    if (pw.context == nullptr
        || (pw.core = pw.context_connect(pw.context, nullptr, 0)) == nullptr) {
        return false;
    }
    pw.registry = pw_core_get_registry(pw.core, PW_VERSION_REGISTRY, 0);
    if (pw.registry == nullptr) {
        return false;
    }
    static const pw_core_events core_events = [] {
        pw_core_events events = {};
        events.version = PW_VERSION_CORE_EVENTS;
        events.done = on_enumeration_done;
        events.error = on_enumeration_error;
        return events;
    }();
    static const pw_registry_events registry_events = [] {
        pw_registry_events events = {};
        events.version = PW_VERSION_REGISTRY_EVENTS;
        events.global = on_device;
        return events;
    }();
    pw.thread_loop_lock(pw.loop);
    int result = pw_core_add_listener(
        pw.core, &enumeration.core_listener, &core_events, &enumeration);
    if (result >= 0) {
        result = pw_registry_add_listener(pw.registry,
                                          &enumeration.registry_listener,
                                          &registry_events,
                                          &enumeration);
    }
    if (result >= 0) {
        result = enumeration.sequence = pw_core_sync(pw.core, PW_ID_CORE, 0);
    }
    if (result >= 0) {
        result = pw.thread_loop_start(pw.loop);
        pw.loop_started = result >= 0;
    }
    timespec deadline = {};
    if (result >= 0) {
        result = pw.thread_loop_get_time(pw.loop, &deadline, 3000000000ll);
    }
    while (result >= 0 && !enumeration.done && !enumeration.failed) {
        result = pw.thread_loop_timed_wait_full(pw.loop, &deadline);
    }
    bool success = result >= 0 && enumeration.done && !enumeration.failed;
    pw.thread_loop_unlock(pw.loop);
    if (!success) {
        devices.clear();
    }
    return success;
}

#else  // NO_PIPEWIRE

AVS_Audio_Input* audio_in_start(avs_audio_input_handler, void*, const char*) {
    return nullptr;
}
void audio_in_stop(AVS_Audio_Input*) {}
bool audio_in_devices(std::vector<AudioInputDevice>& devices) {
    devices.clear();
    return false;
}

#endif
