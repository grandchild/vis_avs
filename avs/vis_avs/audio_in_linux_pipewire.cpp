#include "audio_in.h"

#ifndef NO_PIPEWIRE
#include "audio_libpipewire.h"

#include "../platform.h"

#include <algorithm>
#include <cstring>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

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
}

static const pw_stream_events stream_events = []() {
    pw_stream_events events = {};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.param_changed = on_stream_param_changed;
    events.process = on_process;
    return events;
}();

AVS_Audio_Input* audio_in_start(avs_audio_input_handler callback, void* data) {
    auto pw = new LibPipewire(callback, data);
    if (!pw->loaded) {
        log_warn("failed to load pipewire: %s", pw->load_error.c_str());
        free(pw);
        return nullptr;
    }
    const struct spa_pod* params[1];
    uint8_t buffer[1024];
    struct pw_properties* props;
    struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));

    pw->init(0, nullptr);
    pw->loop = pw->thread_loop_new("my thread", NULL);

    /* If you plan to autoconnect your stream, you need to provide at least
     * media, category and role properties.
     * Pass your events and a user_data pointer as the last arguments. This
     * will inform you about the stream state. The most important event
     * you need to listen to is the process event where you need to produce
     * the data.
     */
    props = pw->properties_new(PW_KEY_MEDIA_TYPE,
                               "Audio",
                               PW_KEY_CONFIG_NAME,
                               "client-rt.conf",
                               PW_KEY_MEDIA_CATEGORY,
                               "Capture",
                               PW_KEY_MEDIA_ROLE,
                               "Music",
                               nullptr);
    // uncomment if you want to capture from the sink monitor ports
    // TODO: make input device selectable both from the outside and from the inside
    // pw->properties_set(props, PW_KEY_STREAM_CAPTURE_SINK, "true");
    pw->stream = pw->stream_new_simple(
        pw->thread_loop_get_loop(pw->loop), "Visuals Audio", props, &stream_events, pw);

    if (pw->stream == nullptr) {
        log_err("failed to create stream");
        return nullptr;
    }

    spa_audio_info_raw info = {};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.channels = 2;
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    params[0] = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info);

    pw->stream_connect(
        pw->stream,
        PW_DIRECTION_INPUT,
        PW_ID_ANY,
        (pw_stream_flags)(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS),
        params,
        1);

    pw->thread_loop_start(pw->loop);
    return pw;
}

void audio_in_stop(AVS_Audio_Input* audio_in) {
    auto pw = (LibPipewire*)audio_in;
    // pw->thread_loop_unlock(pw->loop);  // we don't lock the thread (yet?)
    pw->thread_loop_stop(pw->loop);
    pw->stream_destroy(pw->stream);
    pw->thread_loop_destroy(pw->loop);
    pw->deinit();
    free(audio_in);
}

#else  // NO_PIPEWIRE

AVS_Audio_Input* audio_in_start(avs_audio_input_handler, void*) { return nullptr; }
void audio_in_stop(AVS_Audio_Input*) {}

#endif
