#include "ecg_monitor.h"

#include <algorithm>
#include <esp_timer.h>

namespace esphome::ecg_monitor {
namespace {
using display::TextAlign;
const Color BACKGROUND{10, 17, 25};
const Color PANEL{17, 29, 41};
const Color PLOT{13, 24, 34};
const Color GRID{44, 64, 81};
const Color TEXT{240, 246, 250};
const Color MUTED{162, 185, 203};
const Color MINT{93, 228, 181};
const Color MARKER{255, 150, 60};

constexpr int PLOT_X = 80;
constexpr int PLOT_Y = 55;
constexpr int PLOT_W = 657;
constexpr int PLOT_H = 481;
constexpr int PANEL_H = 552;
constexpr int32_t SCALE_UV = 1000;
constexpr int64_t WINDOW_US = ECG_WINDOW_SECONDS * INT64_C(1000000);
constexpr int HEART_X = 784;
constexpr int HEART_W = 216;
constexpr int HEART_CENTER_X = HEART_X + HEART_W / 2;
}  // namespace

void ECGMonitor::draw_plot_(display::Display &screen, display::BaseFont *small, int64_t end_us) {
  screen.filled_rectangle(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, PLOT);
  for (int i = 0; i <= 4; ++i) {
    screen.horizontal_line(PLOT_X, PLOT_Y + (PLOT_H - 1) * i / 4, PLOT_W, GRID);
  }
  for (int i = 0; i <= ECG_WINDOW_SECONDS; ++i) {
    screen.vertical_line(PLOT_X + (PLOT_W - 1) * i / ECG_WINDOW_SECONDS, PLOT_Y, PLOT_H, GRID);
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
      screen.line(previous_x, previous_y, x, y, MINT);
      screen.line(previous_x, previous_y + 1, x, y + 1, MINT);
    } else {
      screen.draw_pixel_at(x, y, MINT);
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
  if (status_ != PolarStatus::LIVE) {
    const char *hint = status_ == PolarStatus::SEARCHING ? "Wear the Polar H10 chest strap" : "Waiting for ECG signal";
    screen.print(PLOT_X + PLOT_W / 2, PLOT_Y + PLOT_H / 2, small, TEXT, TextAlign::CENTER, hint);
  }
}

void ECGMonitor::draw(display::Display &screen, display::BaseFont *small, display::BaseFont *medium,
                      display::BaseFont *large) {
  if (!painted_) {
    screen.fill(BACKGROUND);
    screen.filled_rectangle(24, 24, 740, PANEL_H, PANEL);
    screen.print(736, 26, small, MUTED, TextAlign::TOP_RIGHT, "mV");
    screen.print(72, PLOT_Y - 10, small, MUTED, TextAlign::TOP_RIGHT, "+1");
    screen.print(72, PLOT_Y + PLOT_H / 2 - 11, small, MUTED, TextAlign::TOP_RIGHT, "0");
    screen.print(72, PLOT_Y + PLOT_H - 13, small, MUTED, TextAlign::TOP_RIGHT, "-1");
    for (int i = 0; i <= ECG_WINDOW_SECONDS; ++i) {
      const int x = PLOT_X + (PLOT_W - 1) * i / ECG_WINDOW_SECONDS;
      screen.printf(x, PLOT_Y + PLOT_H + 8, small, MUTED, TextAlign::TOP_CENTER, "%d s", i - ECG_WINDOW_SECONDS);
    }
    screen.filled_rectangle(HEART_X, 24, HEART_W, PANEL_H, PANEL);
    screen.print(HEART_CENTER_X, 370, medium, MUTED, TextAlign::CENTER, "BPM");
  }

  const int64_t now = esp_timer_get_time();
  const bool live = status_ == PolarStatus::LIVE;
  if (!painted_ || shown_status_ != status_ || shown_revision_ != revision_ ||
      shown_marker_sequence_ != marker_sequence_ || (!live && markers_visible_)) {
    ecg_window_copy(&window_, shown_samples_.data());
    shown_status_ = status_;
    shown_revision_ = revision_;
    shown_marker_sequence_ = marker_sequence_;
    draw_plot_(screen, small, live ? last_ecg_boot_us_ : now);
  }

  const uint16_t bpm = now - last_bpm_us_ < 5000000 ? bpm_ : 0;
  if (!painted_ || bpm != shown_bpm_) {
    shown_bpm_ = bpm;
    screen.filled_rectangle(HEART_X, 207, HEART_W, 139, PANEL);
    if (bpm) {
      screen.printf(HEART_CENTER_X, 276, bpm < 1000 ? large : medium, MINT, TextAlign::CENTER, "%u",
                    static_cast<unsigned>(bpm));
    } else {
      screen.print(HEART_CENTER_X, 276, large, MINT, TextAlign::CENTER, "--");
    }
  }
  painted_ = true;
}

}  // namespace esphome::ecg_monitor
