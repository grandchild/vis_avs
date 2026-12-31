#pragma once

#include <cstddef>
#include <stdint.h>
#include <string>
#include <vector>

struct AudioFrame {
    float left;
    float right;
};

typedef void AVS_Audio_Input;
typedef void (*avs_audio_input_handler)(void* data,
                                        AudioFrame* audio,
                                        size_t samples_per_second,
                                        uint32_t num_samples);

struct AudioInputDevice {
    std::string id;
    std::string name;
};

AVS_Audio_Input* audio_in_start(avs_audio_input_handler callback,
                                void* data,
                                const char* device_id = nullptr);
void audio_in_stop(AVS_Audio_Input* audio_in);
bool audio_in_devices(std::vector<AudioInputDevice>& devices);
