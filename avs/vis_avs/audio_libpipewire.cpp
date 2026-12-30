#ifndef NO_PIPEWIRE

#include "audio_libpipewire.h"

#include "../optional_lib_helper.h"

#include <memory>

static bool load_pipewire_functions(dlib_t* libpipewire) {
    LOAD_FUNC(LibPipewire, libpipewire, pw, deinit);
    LOAD_FUNC(LibPipewire, libpipewire, pw, init);
    LOAD_FUNC(LibPipewire, libpipewire, pw, properties_new);
    LOAD_FUNC(LibPipewire, libpipewire, pw, stream_connect);
    LOAD_FUNC(LibPipewire, libpipewire, pw, stream_dequeue_buffer);
    LOAD_FUNC(LibPipewire, libpipewire, pw, stream_destroy);
    LOAD_FUNC(LibPipewire, libpipewire, pw, stream_new_simple);
    LOAD_FUNC(LibPipewire, libpipewire, pw, stream_queue_buffer);
    LOAD_FUNC(LibPipewire, libpipewire, pw, thread_loop_destroy);
    LOAD_FUNC(LibPipewire, libpipewire, pw, thread_loop_get_loop);
    LOAD_FUNC(LibPipewire, libpipewire, pw, thread_loop_new);
    LOAD_FUNC(LibPipewire, libpipewire, pw, thread_loop_start);
    LOAD_FUNC(LibPipewire, libpipewire, pw, thread_loop_stop);
    return true;
}

bool LibPipewire::load_pipewire_dlib() {
    struct Library {
        std::unique_ptr<dlib_t, decltype(&library_unload)> handle{
            library_load("libpipewire-0.3.so.0"),
            library_unload};
        bool loaded = false;

        Library() {
            if (!this->handle) {
                LibPipewire::load_error = "loading libpipewire-0.3.so.0: ";
                LibPipewire::load_error += library_error();
                return;
            }
            if (!load_pipewire_functions(this->handle.get())) {
                this->handle.reset();
                return;
            }
            LibPipewire::init(nullptr, nullptr);
            this->loaded = true;
        }

        ~Library() {
            if (this->loaded) {
                LibPipewire::deinit();
            }
        }
    };
    static const Library library;
    return library.loaded;
}

LibPipewire::~LibPipewire() {
    if (this->loop_started) {
        this->thread_loop_stop(this->loop);
    }
    if (this->stream != nullptr) {
        this->stream_destroy(this->stream);
    }
    if (this->loop != nullptr) {
        this->thread_loop_destroy(this->loop);
    }
}

std::string LibPipewire::load_error;
DEFINE_FUNC(LibPipewire, pw, deinit);
DEFINE_FUNC(LibPipewire, pw, init);
DEFINE_FUNC(LibPipewire, pw, properties_new);
DEFINE_FUNC(LibPipewire, pw, stream_connect);
DEFINE_FUNC(LibPipewire, pw, stream_dequeue_buffer);
DEFINE_FUNC(LibPipewire, pw, stream_destroy);
DEFINE_FUNC(LibPipewire, pw, stream_new_simple);
DEFINE_FUNC(LibPipewire, pw, stream_queue_buffer);
DEFINE_FUNC(LibPipewire, pw, thread_loop_destroy);
DEFINE_FUNC(LibPipewire, pw, thread_loop_get_loop);
DEFINE_FUNC(LibPipewire, pw, thread_loop_new);
DEFINE_FUNC(LibPipewire, pw, thread_loop_start);
DEFINE_FUNC(LibPipewire, pw, thread_loop_stop);

#endif
