#include "ecg_monitor.h"

#include <algorithm>
#include <esp_timer.h>

namespace esphome::ecg_monitor {
namespace {
using display::TextAlign;
const Color BLACK{0, 0, 0};
const Color WHITE{255, 255, 255};
const Color TRACE{64, 234, 117};
const Color MARKER{255, 150, 60};

constexpr int CENTER_X = 512;
constexpr int BPM_Y = 152;
constexpr int BPM_AREA_W = 512;
constexpr int BPM_AREA_H = 200;
constexpr int PLOT_W = 652;
constexpr int PLOT_X = CENTER_X - PLOT_W / 2;
constexpr int PLOT_Y = 375;
constexpr int PLOT_H = 190;
constexpr int32_t SCALE_UV = 1000;
constexpr int64_t SECOND_US = 1000000;
constexpr int64_t WINDOW_US = ECG_WINDOW_SECONDS * SECOND_US;
// A Polar notification can contain almost 600 ms of samples. Leave room for delivery jitter.
constexpr int64_t DISPLAY_DELAY_US = 800000;
constexpr std::array<uint16_t, PLOT_W> BLACK_ROW{};
}  // namespace

void ECGMonitor::draw_plot_(display::Display &screen, int64_t end_us) {
  // Use the display's RGB565 block-copy path as this area scrolls on every draw.
  const auto *pixels = reinterpret_cast<const uint8_t *>(BLACK_ROW.data());
  for (int y = PLOT_Y; y < PLOT_Y + PLOT_H; ++y) {
    screen.draw_pixels_at(PLOT_X, y, PLOT_W, 1, pixels, display::COLOR_BITNESS_565, true);
  }

  int previous_x = 0;
  int previous_y = 0;
  bool previous_valid = false;
  for (size_t i = 0; i < shown_samples_.size(); ++i) {
    const int32_t point = shown_samples_[i];
    if (point == ECG_NO_POINT) {
      previous_valid = false;
      continue;
    }
    const int x = PLOT_X + i * (PLOT_W - 1) / (ECG_WINDOW_POINTS - 1);
    const int clamped = std::clamp(point, -SCALE_UV, SCALE_UV);
    const int y = PLOT_Y + (SCALE_UV - clamped) * (PLOT_H - 2) / (2 * SCALE_UV);
    if (previous_valid) {
      screen.line(previous_x, previous_y, x, y, TRACE);
      screen.line(previous_x, previous_y + 1, x, y + 1, TRACE);
    } else {
      screen.draw_pixel_at(x, y, TRACE);
    }
    previous_x = x;
    previous_y = y;
    previous_valid = true;
  }

  markers_visible_ = false;
  for (const int64_t marker_us : marker_times_) {
    const int64_t age_us = std::max<int64_t>(0, end_us - marker_us);
    if (marker_us == 0 || age_us > WINDOW_US) {
      continue;
    }
    // A marker can arrive between ECG packets. Show it at the right edge until the trace catches up.
    const int offset = static_cast<int>((WINDOW_US - age_us) * (PLOT_W - 1) / WINDOW_US);
    const int x = PLOT_X + std::min(offset, PLOT_W - 2);
    screen.vertical_line(x, PLOT_Y, PLOT_H, MARKER);
    screen.vertical_line(x + 1, PLOT_Y, PLOT_H, MARKER);
    markers_visible_ = true;
  }
}

void ECGMonitor::draw(display::Display &screen, display::BaseFont *bpm_font) {
  if (!painted_) {
    screen.fill(BLACK);
  }

  const int64_t now = esp_timer_get_time();
  const bool live = status_ == PolarStatus::LIVE;
  if (!painted_ || live || shown_status_ != status_ || shown_marker_sequence_ != marker_sequence_ || markers_visible_) {
    const int64_t end_us = live ? now - DISPLAY_DELAY_US : now;
    const int64_t scaled_offset = live ? (end_us - last_ecg_boot_us_) * ECG_HZ : 0;
    const int64_t rounding = scaled_offset < 0 ? -SECOND_US / 2 : SECOND_US / 2;
    const int sample_offset = static_cast<int>((scaled_offset + rounding) / SECOND_US);
    ecg_window_copy(&window_, shown_samples_.data(), sample_offset);
    shown_status_ = status_;
    shown_marker_sequence_ = marker_sequence_;
    draw_plot_(screen, end_us);
  }

  const uint16_t bpm = now - last_bpm_us_ < 5000000 ? bpm_ : 0;
  if (!painted_ || bpm != shown_bpm_) {
    shown_bpm_ = bpm;
    screen.filled_rectangle(CENTER_X - BPM_AREA_W / 2, BPM_Y - BPM_AREA_H / 2, BPM_AREA_W, BPM_AREA_H, BLACK);
    if (bpm) {
      screen.printf(CENTER_X, BPM_Y, bpm_font, WHITE, TextAlign::CENTER, "%u", static_cast<unsigned>(bpm));
    } else {
      screen.print(CENTER_X, BPM_Y, bpm_font, WHITE, TextAlign::CENTER, "--");
    }
  }
  painted_ = true;
}

}  // namespace esphome::ecg_monitor
