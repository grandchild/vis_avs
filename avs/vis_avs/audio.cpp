#include "audio.h"

#include "../3rdparty/md_fft.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

static constexpr size_t FFT_BUFFER_LEN = 1024;
static_assert(AUDIO_BUFFER_LEN <= FFT_BUFFER_LEN, "FFT must cover all spectrum bins");

Audio::Audio(size_t ring_buffer_length)
    : lock(lock_init()),
      write_head(0),
      latest_sample_time(0),
      samples_per_second(0),
      fft(new FFT()) {
    this->buffer.resize(ring_buffer_length, {0, 0});
    if (this->fft) {
        this->fft->Init(AUDIO_BUFFER_LEN,
                        FFT_BUFFER_LEN,
                        1.0f,  // equalize
                        1.0f   // window-function exponent
        );
    }
}

Audio::~Audio() {
    this->audio_in_stop();
    lock_destroy(this->lock);
    if (this->fft) {
        this->fft->CleanUp();
    }
    delete this->fft;
}

void Audio::get() { this->get_at_sample_time(0, true); }

void Audio::get(int64_t until_time_in_samples) {
    this->get_at_sample_time(until_time_in_samples, false);
}

static uint64_t time_ms_to_samples(uint64_t time_in_ms, uint64_t samples_per_second) {
    const uint64_t whole_seconds = time_in_ms / 1000;
    const uint64_t remaining_ms = time_in_ms % 1000;
    if (whole_seconds > (uint64_t)INT64_MAX / samples_per_second) {
        return INT64_MAX;
    }
    const uint64_t whole_samples = whole_seconds * samples_per_second;
    const uint64_t fractional_samples =
        (samples_per_second / 1000) * remaining_ms
        + (samples_per_second % 1000) * remaining_ms / 1000;
    if (fractional_samples > (uint64_t)INT64_MAX - whole_samples) {
        return INT64_MAX;
    }
    return whole_samples + fractional_samples;
}

void Audio::get_at_time_in_ms(int64_t time_in_ms) {
    lock_lock(this->lock);
    uint64_t until_time_in_samples = 0;
    if (time_in_ms > 0 && this->samples_per_second != 0) {
        until_time_in_samples = time_ms_to_samples((uint64_t)time_in_ms,
                                                   (uint64_t)this->samples_per_second);
    }
    this->fill_audio_window((int64_t)until_time_in_samples);
    lock_unlock(this->lock);

    this->analyze();
}

void Audio::get_at_sample_time(int64_t until_time_in_samples, bool use_latest) {
    lock_lock(this->lock);
    if (use_latest) {
        until_time_in_samples = this->latest_sample_time;
    }
    this->fill_audio_window(until_time_in_samples);
    lock_unlock(this->lock);

    this->analyze();
}

void Audio::analyze() {
    this->is_beat = this->onset.detect(this->osc.left, this->osc.right);

    float spectrum[FFT_BUFFER_LEN] = {};
    this->fft->time_to_frequency_domain(this->osc.left, spectrum);
    std::copy_n(spectrum, AUDIO_BUFFER_LEN, this->spec.left);
    this->fft->time_to_frequency_domain(this->osc.right, spectrum);
    std::copy_n(spectrum, AUDIO_BUFFER_LEN, this->spec.right);
    this->osc.average_center();
    this->spec.average_center();
}

void Audio::fill_audio_window(int64_t until_time_in_samples) {
    if (this->reset_analysis) {
        this->onset = BeatDetectorOnsetLegacy{};
        this->reset_analysis = false;
    }
    memset(this->osc.left, 0, sizeof(this->osc.left));
    memset(this->osc.right, 0, sizeof(this->osc.right));
    if (until_time_in_samples <= 0 || this->latest_sample_time <= 0
        || this->buffer.empty()) {
        return;
    }
    const uint64_t until = (uint64_t)until_time_in_samples;
    const uint64_t latest = (uint64_t)this->latest_sample_time;
    const uint64_t oldest =
        latest > this->buffer.size() ? latest - this->buffer.size() : 0;
    const uint64_t newest_ring = (this->write_head - 1) % this->buffer.size();
    for (size_t i = 0; i < AUDIO_BUFFER_LEN; ++i) {
        const uint64_t samples_before_end = AUDIO_BUFFER_LEN - i;
        if (until < samples_before_end) {
            continue;
        }
        const uint64_t sample_time = until - samples_before_end;
        if (sample_time < oldest || sample_time >= latest) {
            continue;
        }
        const uint64_t distance = latest - 1 - sample_time;
        const size_t ring_index =
            (newest_ring + this->buffer.size() - distance % this->buffer.size())
            % this->buffer.size();
        this->osc.left[i] = this->buffer[ring_index].left;
        this->osc.right[i] = this->buffer[ring_index].right;
    }
}

int32_t Audio::set(const float* audio_left,
                   const float* audio_right,
                   size_t audio_length,
                   size_t samples_per_second,
                   int64_t end_time_in_samples) {
    if (end_time_in_samples < 0
        || (audio_length != 0
            && (audio_left == nullptr || audio_right == nullptr
                || samples_per_second == 0))) {
        return -1;
    }

    lock_lock(this->lock);
    if (this->buffer.empty()) {
        lock_unlock(this->lock);
        return -1;
    }
    if (audio_length != 0 && this->samples_per_second != samples_per_second) {
        this->write_head = 0;
        this->latest_sample_time = 0;
        std::fill(this->buffer.begin(), this->buffer.end(), AudioFrame{0, 0});
        this->samples_per_second = samples_per_second;
        this->reset_analysis = true;
    }
    if (this->samples_per_second == 0) {
        lock_unlock(this->lock);
        return -1;
    }

    const uint64_t end = (uint64_t)end_time_in_samples;
    const uint64_t length = audio_length;
    const bool start_is_negative = length > end;
    const uint64_t block_start = start_is_negative ? 0 : end - length;
    const uint64_t valid_source_start = start_is_negative ? length - end : 0;
    const int32_t available = this->available_before(block_start);

    if (audio_length != 0) {
        const uint64_t append_start =
            std::max(block_start, (uint64_t)this->latest_sample_time);
        if (append_start > (uint64_t)this->latest_sample_time) {
            this->append_silence(append_start - this->latest_sample_time);
        }
        uint64_t append_count = end > append_start ? end - append_start : 0;
        uint64_t audio_source = valid_source_start + append_start - block_start;
        if (append_count > this->buffer.size()) {
            const uint64_t skip = append_count - this->buffer.size();
            audio_source += skip;
            this->write_head += skip;
            append_count = this->buffer.size();
        }
        for (uint64_t i = 0; i < append_count; ++i, ++this->write_head) {
            const auto source_index = (size_t)(audio_source + i);
            auto& destination = this->buffer[this->write_head % this->buffer.size()];
            destination.left = fminf(1.0f, fmaxf(-1.0f, audio_left[source_index]));
            destination.right = fminf(1.0f, fmaxf(-1.0f, audio_right[source_index]));
        }
        if (end > (uint64_t)this->latest_sample_time) {
            this->latest_sample_time = end_time_in_samples;
        }
    }
    lock_unlock(this->lock);

    if (audio_length > this->buffer.size()) {
        return INT32_MAX;
    }
    return available;
}

int32_t Audio::available_before(uint64_t start_time_in_samples) const {
    const uint64_t latest = (uint64_t)this->latest_sample_time;
    const bool underflow = start_time_in_samples > latest;
    const uint64_t samples =
        underflow
            ? start_time_in_samples - latest
            : std::min<uint64_t>(latest - start_time_in_samples, this->buffer.size());
    const long double milliseconds =
        (long double)samples * 1000.0L / (long double)this->samples_per_second;
    if (underflow) {
        const uint64_t gap_ms =
            milliseconds >= INT32_MAX ? INT32_MAX : (uint64_t)milliseconds;
        return gap_ms < 2 ? -2 : -(int32_t)gap_ms;
    }
    if (milliseconds >= INT32_MAX) {
        return INT32_MAX - 1;
    }
    return (int32_t)milliseconds;
}

void Audio::append_silence(uint64_t num_samples) {
    if (num_samples > this->buffer.size()) {
        this->write_head += num_samples - this->buffer.size();
        num_samples = this->buffer.size();
    }
    for (uint64_t i = 0; i < num_samples; ++i, ++this->write_head) {
        this->buffer[this->write_head % this->buffer.size()] = AudioFrame{0, 0};
    }
}

void Audio::to_legacy_visdata(char visdata[2][2][AUDIO_BUFFER_LEN]) {
    for (int i = 0; i < AUDIO_BUFFER_LEN; ++i) {
        auto ileft = (int8_t)(this->osc.left[i] * 127.0f);
        auto iright = (int8_t)(this->osc.right[i] * 127.0f);
        visdata[1 /*osc*/][0][i] = ileft;
        visdata[1 /*osc*/][1][i] = iright;
    }
    for (int i = 0; i < AUDIO_BUFFER_LEN; ++i) {
        auto ileft = (uint8_t)(this->spec.left[i] * 255.0f);
        auto iright = (uint8_t)(this->spec.right[i] * 255.0f);
        visdata[0 /*spec*/][0][i] = (int8_t)ileft;
        visdata[0 /*spec*/][1][i] = (int8_t)iright;
    }
}

void Audio::capture_handler(void* data,
                            AudioFrame* audio_data,
                            size_t samples_per_second,
                            uint32_t num_samples) {
    auto audio = (Audio*)data;
    if (audio_data == nullptr || samples_per_second == 0 || audio->buffer.empty()) {
        return;
    }
    lock_lock(audio->lock);
    if (audio->samples_per_second != samples_per_second) {
        audio->write_head = 0;
        audio->latest_sample_time = 0;
        std::fill(audio->buffer.begin(), audio->buffer.end(), AudioFrame{0, 0});
        audio->samples_per_second = samples_per_second;
        audio->reset_analysis = true;
    }
    const uint64_t max_samples = (uint64_t)INT64_MAX - audio->write_head;
    const uint64_t samples_to_append = std::min<uint64_t>(num_samples, max_samples);
    const uint64_t source_offset = samples_to_append > audio->buffer.size()
                                       ? samples_to_append - audio->buffer.size()
                                       : 0;
    audio->write_head += source_offset;
    for (uint64_t i = 0; i < samples_to_append - source_offset;
         ++i, ++audio->write_head) {
        auto sample = audio_data[source_offset + i];
        auto& destination = audio->buffer[audio->write_head % audio->buffer.size()];
        destination.left = fminf(1.0f, fmaxf(-1.0f, sample.left));
        destination.right = fminf(1.0f, fmaxf(-1.0f, sample.right));
    }
    audio->latest_sample_time = (int64_t)audio->write_head;
    lock_unlock(audio->lock);
}

void Audio::audio_in_start() {
    if (this->audio_in == nullptr) {
        this->audio_in =
            ::audio_in_start(capture_handler, this, selected_device.c_str());
    }
}

void Audio::audio_in_stop() {
    if (this->audio_in != nullptr) {
        ::audio_in_stop(this->audio_in);
        this->audio_in = nullptr;
    }
}

int32_t Audio::device_count() {
    input_error.clear();
    if (!devices_loaded && device_names() == nullptr) {
        return -1;
    }
    return int32_t(input_devices.size());
}

const char* const* Audio::device_names() {
    input_error.clear();
    input_names.clear();
    devices_loaded = false;
    if (!::audio_in_devices(input_devices) || input_devices.size() > INT32_MAX) {
        input_error = "Audio playback device enumeration failed";
        return nullptr;
    }
    for (const auto& device : input_devices) {
        input_names.push_back(device.name.c_str());
    }
    input_names.push_back(nullptr);
    devices_loaded = true;
    return input_names.data();
}

bool Audio::device_set(int32_t index) {
    input_error.clear();
    if (device_count() < 0) {
        return false;
    }
    if (index < 0 || size_t(index) >= input_devices.size()) {
        input_error = "Invalid audio playback device index";
        return false;
    }
    const auto& id = input_devices[index].id;
    audio_in_stop();
    audio_in = ::audio_in_start(capture_handler, this, id.c_str());
    if (!audio_in) {
        audio_in_start();
        input_error = "Failed to start audio playback capture";
        return false;
    }
    selected_device = id;
    return true;
}
