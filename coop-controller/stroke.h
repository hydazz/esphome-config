#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace coop {

enum class Result { RUNNING, END, EARLY_LOAD, NO_SIGNAL, ADC_FAULT, GAP, TIMEOUT, STOPPED };

struct Stroke {
  static constexpr uint32_t PERIOD_US = 400;
  static constexpr uint32_t MAX_US = 6000000;

  bool closing;
  // A load rise can only suggest arrival in a plausible full-stroke window.
  // The 6 supervised strokes took 4.57-4.58 s down and 5.44-5.50 s up.
  uint32_t earliest() const { return closing ? 4450000 : 5300000; }
  uint32_t deadline() const { return closing ? 5000000 : MAX_US; }

  // One stroke in RAM, packed as 16 us ticks and 12-bit CS millivolts.
  // The same samples feed the trailing mean and the post-stop diagnostics.
  uint32_t samples[MAX_US / PERIOD_US];
  unsigned count, mean_mv, start_peak_mv, travel_peak_mv, max_gap_us;
  uint32_t last_us;
  unsigned left, sum;
  uint32_t activity_us;
  unsigned low, high;

  void begin(bool close) {
    closing = close;
    count = mean_mv = start_peak_mv = travel_peak_mv = max_gap_us = 0;
    left = sum = last_us = activity_us = high = 0;
    low = 4095;
  }

  uint32_t time(unsigned i) const { return (samples[i] >> 13) * 16; }
  unsigned mv(unsigned i) const { return samples[i] & 4095; }

  Result sample(uint32_t us, float volts) {
    if (us >= deadline()) return Result::TIMEOUT;
    max_gap_us = std::max(max_gap_us, unsigned(us - last_us));
    if (max_gap_us > 20000 || count >= MAX_US / PERIOD_US) return Result::GAP;
    if (!std::isfinite(volts) || volts <= 0 || volts > 3.3f) return Result::ADC_FAULT;
    last_us = us;
    const unsigned value = unsigned(volts * 1000 + 0.5f);
    samples[count++] = ((us / 16) << 13) | value;
    sum += value;
    while (time(left) + 10000 <= us) sum -= mv(left++);
    mean_mv = sum / (count - left);

    // Normal closing regularly touches the ADC floor. Require sustained loss
    // of activity before treating this as a disconnected motor or flat CS.
    low = std::min(low, value);
    high = std::max(high, value);
    if (us - activity_us >= 40000) {
      if (high - low < 40 || high < 200) return Result::NO_SIGNAL;
      low = 4095;
      high = 0;
      activity_us = us;
    }

    // Inrush peaked at 2398 mV. All 6 runs decayed below 1 V by 50 ms.
    if (us < 25000) start_peak_mv = std::max(start_peak_mv, value);
    if (us >= 25000 && start_peak_mv < 900) return Result::NO_SIGNAL;
    if (value >= 2600) return Result::EARLY_LOAD;
    if (us < 25000) return Result::RUNNING;
    const unsigned limit = us < 50000 ? 1800 : us < 80000 ? 1000 : closing ? 600 : 825;
    if (mean_mv >= limit) {
      if (us < earliest()) return Result::EARLY_LOAD;
      // A lone peak just after a scheduling gap isn't a filtered endpoint.
      if (count - left < 5 || us - time(left) < 7000) return Result::GAP;
      return Result::END;
    }
    // Keep the expected end ramp and inrush out of the travel metric.
    if (us >= 200000 && us < earliest() - 100000)
      travel_peak_mv = std::max(travel_peak_mv, mean_mv);
    return Result::RUNNING;
  }
};

}  // namespace coop
