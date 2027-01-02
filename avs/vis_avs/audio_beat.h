#pragma once

class BeatDetectorOnsetLegacy {
   public:
    bool detect(const float (&left)[576], const float (&right)[576]);
    bool update(int energy);

   private:
    int peak = 0;
    int floor = 0;
    int previous_peak = 0;
};
