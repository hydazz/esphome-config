#pragma once

#include <atomic>
#include <esp_timer.h>
#include "ripple.h"

namespace coop {

using namespace esphome::cover;

static Stroke stroke;
static Ripple ripple;
static esphome::HighFrequencyLoopRequester fast_loop;
static esp_timer_handle_t cutoff;
static std::atomic_bool expired;
static int64_t started;
static uint32_t stopped_ms, elapsed, renewed;
static bool analysing, light_on;
static Result result = Result::STOPPED;

inline bool moving() { return result == Result::RUNNING; }

inline const char *status() {
  switch (result) {
    case Result::RUNNING: return stroke.closing ? "Closing" : "Opening";
    case Result::END: return stroke.closing ? "Inferred closed" : "Inferred open";
    case Result::EARLY_LOAD: return stroke.closing ? "Unexpected load closing" : "Unexpected load opening";
    case Result::NO_SIGNAL: return "No motor signal";
    case Result::ADC_FAULT: return "Invalid current reading";
    case Result::GAP: return "Sampling interrupted";
    case Result::TIMEOUT: return "Travel timeout";
    case Result::STOPPED: return "Stopped";
  }
  return "Unverified";
}

inline void report() {
  char line[240];
  snprintf(line, sizeof(line),
           "%s %u ms, %s, light %s, CS start %u travel %u stop %u mV, gap %u us, "
           "middle %u mV at %u ms (%u Hz), %.0f cycles in %u/%u frames",
           stroke.closing ? "Close" : "Open", unsigned(elapsed / 1000), status(), light_on ? "on" : "off",
           stroke.start_peak_mv, stroke.travel_peak_mv, stroke.mean_mv, stroke.max_gap_us,
           ripple.mid_mv, ripple.mid_ms, ripple.mid_hz, ripple.cycles, ripple.accepted, unsigned(elapsed / 40000));
  door_last_run->publish_state(line);
  analysing = false;
}

inline void setup() {
  motor_en->turn_off();
  // The timer task can drop EN even if ESPHome stops polling the ADC.
  esp_timer_create_args_t args{};
  args.name = "coop-cutoff";
  args.callback = [](void *) {
    motor_en->turn_off();
    expired = true;
  };
  if (esp_timer_create(&args, &cutoff) != ESP_OK) cutoff = nullptr;
  door_status->publish_state(cutoff ? "Unverified" : "Cutoff unavailable");
  door_problem->publish_state(true);
}

inline void stop(Result reason = Result::STOPPED) {
  if (!moving()) return;
  motor_en->turn_off();
  elapsed = esp_timer_get_time() - started;
  stopped_ms = esphome::millis();
  fast_loop.stop();
  if (esp_timer_stop_blocking(cutoff, 2) != ESP_OK || expired) reason = Result::GAP;
  result = elapsed >= stroke.deadline() ? Result::TIMEOUT : reason;
  chicken_door->current_operation = COVER_OPERATION_IDLE;
  // HA has only open/closed here. Reserve closed for a plausible full close.
  chicken_door->position = result == Result::END && stroke.closing ? COVER_CLOSED : COVER_OPEN;
  chicken_door->publish_state(false);
  door_status->publish_state(status());
  door_problem->publish_state(result != Result::END);
  door_run_time->publish_state(elapsed / 1000);
  door_travel_peak->publish_state(stroke.travel_peak_mv ? float(stroke.travel_peak_mv) : NAN);
  ESP_LOGI("coop", "%s at %u ms, CS %u mV", status(), unsigned(elapsed / 1000), stroke.mean_mv);
  ripple = {};
  analysing = true;
}

inline void start(bool close) {
  if (moving()) {
    if (stroke.closing != close) stop();
    return;
  }
  if (!cutoff || esphome::millis() - stopped_ms < 250) return;
  if (result == Result::END && stroke.closing == close) return;
  if (motor_current->is_failed()) {
    door_status->publish_state("ADC unavailable");
    door_problem->publish_state(true);
    return;
  }
  if (analysing) report();
  stroke.begin(close);
  light_on = light_relay->state;
  motor_dir->set_state(close);
  expired = false;
  renewed = 0;
  started = esp_timer_get_time();
  result = Result::RUNNING;
  if (esp_timer_start_once_at(cutoff, started + 25000) != ESP_OK) return stop(Result::GAP);
  motor_en->turn_on();
  if (expired) return stop(Result::GAP);
  fast_loop.start();
  chicken_door->current_operation = close ? COVER_OPERATION_CLOSING : COVER_OPERATION_OPENING;
  door_status->publish_state(status());
}

inline void poll() {
  if (!moving()) {
    if (analysing && !ripple.next(stroke)) report();
    return;
  }
  const uint32_t now = esp_timer_get_time() - started;
  if (now >= stroke.deadline()) return stop(Result::TIMEOUT);
  if (expired) return stop(Result::GAP);
  if (now - stroke.last_us < Stroke::PERIOD_US) return;
  const float volts = motor_current->sample();
  const uint32_t us = esp_timer_get_time() - started;
  const auto decision = stroke.sample(us, volts);
  if (decision != Result::RUNNING) return stop(decision);
  // Never extend the watchdog beyond the absolute travel deadline.
  if (us - renewed >= 5000) {
    const auto until = started + std::min(us + 25000, stroke.deadline());
    if (esp_timer_restart_at(cutoff, 0, until) != ESP_OK) return stop(Result::GAP);
    renewed = us;
  }
}

}  // namespace coop
