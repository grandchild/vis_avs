#pragma once

#include "audio_in.h"

#include "../platform.h"

#include <chrono>
#include <string>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

struct LibPipewire {
    pw_thread_loop* loop = nullptr;
    pw_stream* stream = nullptr;
    pw_context* context = nullptr;
    pw_core* core = nullptr;
    pw_registry* registry = nullptr;
    bool loop_started = false;
    spa_source* silence_timer = nullptr;
    pw_stream_state state = PW_STREAM_STATE_UNCONNECTED;
    spa_audio_info format = {};
    uint32_t capture_rate = 0;
    std::chrono::steady_clock::time_point last_buffer;
    uint64_t silence_frames = 0;
    std::string device_id;
    std::chrono::steady_clock::time_point next_reconnect;
    bool loaded = false;

    avs_audio_input_handler user_callback;
    void* user_data;

    static decltype(&pw_context_new) context_new;
    static decltype(&pw_context_destroy) context_destroy;
    static decltype(&pw_context_connect) context_connect;
    static decltype(&pw_core_disconnect) core_disconnect;
    static decltype(&pw_proxy_destroy) proxy_destroy;
    static decltype(&pw_deinit) deinit;
    static decltype(&pw_init) init;
    static decltype(&pw_properties_new) properties_new;
    static decltype(&pw_stream_connect) stream_connect;
    static decltype(&pw_stream_dequeue_buffer) stream_dequeue_buffer;
    static decltype(&pw_stream_destroy) stream_destroy;
    static decltype(&pw_stream_new_simple) stream_new_simple;
    static decltype(&pw_stream_queue_buffer) stream_queue_buffer;
    static decltype(&pw_thread_loop_destroy) thread_loop_destroy;
    static decltype(&pw_thread_loop_get_loop) thread_loop_get_loop;
    static decltype(&pw_thread_loop_new) thread_loop_new;
    static decltype(&pw_thread_loop_start) thread_loop_start;
    static decltype(&pw_thread_loop_stop) thread_loop_stop;
    static decltype(&pw_thread_loop_lock) thread_loop_lock;
    static decltype(&pw_thread_loop_unlock) thread_loop_unlock;
    static decltype(&pw_thread_loop_signal) thread_loop_signal;
    static decltype(&pw_thread_loop_get_time) thread_loop_get_time;
    static decltype(&pw_thread_loop_timed_wait_full) thread_loop_timed_wait_full;

    LibPipewire(avs_audio_input_handler callback, void* data)
        : loaded(load_pipewire_dlib()), user_callback(callback), user_data(data) {}
    ~LibPipewire();
    LibPipewire(const LibPipewire&) = delete;
    LibPipewire& operator=(const LibPipewire&) = delete;

    static bool load_pipewire_dlib();
    static std::string load_error;
};
