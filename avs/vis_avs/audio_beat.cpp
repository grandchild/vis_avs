#include "audio_beat.h"

#include <algorithm>
#include <cmath>

bool BeatDetectorOnsetLegacy::detect(const float (&left)[576],
                                     const float (&right)[576]) {
    int energy_left = 0;
    int energy_right = 0;
    for (int i = 0; i < 576; ++i) {
        energy_left += std::abs((int)(left[i] * 127.0f));
        energy_right += std::abs((int)(right[i] * 127.0f));
    }
    return this->update(std::max(energy_left, energy_right));
}

bool BeatDetectorOnsetLegacy::update(int energy) {
    peak = (peak * 125 + floor * 3) / 128;
    if (energy >= peak * 34 / 32 && energy > 576 * 16) {
        peak = (energy + previous_peak) / 2;
        previous_peak = energy;
        return true;
    }
    floor = energy > floor ? energy : floor * 14 / 16;
    return false;
}
