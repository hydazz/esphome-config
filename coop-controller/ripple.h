#pragma once

#include "stroke.h"

namespace coop {

// Passive observer. Process one completed 40 ms frame per idle loop, using
// sample times directly to account for uneven ADC sampling.
struct Ripple {
  static constexpr unsigned FRAME = 40000;
  unsigned first = 0, frames = 0, accepted = 0;
  unsigned mid_mv = 0, mid_ms = 0, mid_hz = 0;
  float cycles = 0;

  bool next(const Stroke &s) {
    const unsigned start = FRAME * frames;
    if (start + FRAME > s.last_us) return false;
    ++frames;
    unsigned begin = first;
    float sum = 0, total_t = 0;
    unsigned prev = start, gap = 0;
    while (first < s.count && s.time(first) < start + FRAME) {
      const unsigned t = s.time(first);
      gap = std::max(gap, t - prev);
      prev = t;
      sum += s.mv(first++);
      total_t += t - start;
    }
    const unsigned n = first - begin;
    if (n < 30 || gap > 5000 || start + FRAME - prev > 5000) return true;

    // Remove a linear current ramp before looking for the rotating signal.
    float tt = 0, ty = 0;
    for (unsigned i = begin; i < first; ++i) {
      const float t = (s.time(i) - start) - total_t / n;
      tt += t * t;
      ty += t * (s.mv(i) - sum / n);
    }
    float energy = 0, re[49]{}, im[49]{};
    for (unsigned i = begin; i < first; ++i) {
      const float t = s.time(i) - start;
      const float y = s.mv(i) - sum / n - ty / tt * (t - total_t / n);
      energy += y * y;
      // DFT in 10 Hz steps with one complex rotation per bin.
      const float angle = 6.2831853e-5f * t;
      const float c = std::cos(angle), d = std::sin(angle);
      float x = y, z = 0;
      for (unsigned k = 1; k <= 48; ++k) {
        const float a = c * x - d * z;
        z = c * z + d * x;
        x = a;
        re[k] += x;
        im[k] += z;
      }
    }
    float peak = 0;
    unsigned bin = 0;
    for (unsigned k = 12; k <= 48; ++k) {
      const float power = re[k] * re[k] + im[k] * im[k];
      if (power > peak) {
        peak = power;
        bin = k;
      }
    }
    // Reject flat, weak and out-of-band frames. Never fill in missing cycles.
    unsigned hz = 0;
    if (energy >= 100 * n && 2 * peak >= 0.25f * n * energy && bin > 12 && bin < 48) {
      ++accepted;
      hz = bin * 10;
      cycles += hz * 0.04f;
    }
    const unsigned centre = start + FRAME / 2;
    const unsigned nominal = s.closing ? 4570000 : 5480000;
    if (centre > nominal * 35 / 100 && centre < nominal * 65 / 100 && unsigned(sum / n) > mid_mv) {
      mid_mv = unsigned(sum / n);
      mid_ms = centre / 1000;
      mid_hz = hz;
    }
    return true;
  }
};

}  // namespace coop
