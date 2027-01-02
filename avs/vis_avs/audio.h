#pragma once

#include "audio_beat.h"
#include "audio_in.h"

#include "../platform.h"

#include <cstdint>
#include <map>
#include <tuple>
#include <vector>

#define AUDIO_BUFFER_LEN 576

class FFT;  // in "../3rdparty/md_fft.h"

struct AudioChannels {
    float left[AUDIO_BUFFER_LEN];
    float right[AUDIO_BUFFER_LEN];
    float center[AUDIO_BUFFER_LEN];
    void average_center() {
        for (int i = 0; i < AUDIO_BUFFER_LEN; ++i) {
            this->center[i] = (this->left[i] + this->right[i]) / 2.0f;
        }
    }
};

class Audio {
   public:
    explicit Audio(size_t ring_buffer_length = 1024);
    ~Audio();
    int32_t set(const float* audio_left,
                const float* audio_right,
                size_t audio_length,
                size_t samples_per_second,
                int64_t end_time_in_samples);
    void get();
    void get(int64_t until_time_in_samples);
    void get_at_time_in_ms(int64_t time_in_ms);
    static void capture_handler(void* data,
                                AudioFrame* audio,
                                size_t samples_per_second,
                                uint32_t num_samples);
    void audio_in_start();
    void audio_in_stop();
    int32_t device_count();
    const char* const* device_names();
    bool device_set(int32_t index);
    const std::string& device_error() const { return input_error; }

    AudioChannels osc{};
    AudioChannels spec{};
    bool is_beat = false;
    void to_legacy_visdata(char visdata[2][2][AUDIO_BUFFER_LEN]);

   private:
    void get_at_sample_time(int64_t until_time_in_samples, bool use_latest);
    void fill_audio_window(int64_t until_time_in_samples);
    void analyze();
    int32_t available_before(uint64_t start_time_in_samples) const;
    void append_silence(uint64_t num_samples);

    lock_t* lock = nullptr;
    AVS_Audio_Input* audio_in = nullptr;
    /** audio data ring buffer */
    std::vector<AudioFrame> buffer;
    /** index of the latest audio sample */
    uint64_t write_head;
    int64_t latest_sample_time;
    size_t samples_per_second;
    FFT* fft;
    BeatDetectorOnsetLegacy onset;
    bool reset_analysis = false;
    std::vector<AudioInputDevice> input_devices;
    std::vector<const char*> input_names;
    std::string selected_device;
    std::string input_error;
    bool devices_loaded = false;
};
