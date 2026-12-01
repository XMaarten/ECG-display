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
const Color AMBER{255, 199, 119};

constexpr int PLOT_X = 80;
constexpr int PLOT_Y = 55;
constexpr int PLOT_W = 657;
constexpr int PLOT_H = 431;
constexpr int32_t SCALE_UV = 1000;
constexpr int HEART_X = 784;
constexpr int HEART_W = 216;
constexpr int HEART_CENTER_X = HEART_X + HEART_W / 2;
constexpr int FOOTER_Y = 546;
constexpr int FOOTER_H = 44;
constexpr int FOOTER_CENTER_Y = FOOTER_Y + FOOTER_H / 2;
}  // namespace

void ECGMonitor::draw_plot_(display::Display &screen, display::BaseFont *small) {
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
  if (status_ != PolarStatus::LIVE) {
    const char *hint = status_ == PolarStatus::SEARCHING ? "Wear the Polar H10 chest strap" : "Waiting for ECG signal";
    screen.print(PLOT_X + PLOT_W / 2, PLOT_Y + PLOT_H / 2, small, TEXT, TextAlign::CENTER, hint);
  }
}

void ECGMonitor::draw(display::Display &screen, display::BaseFont *small, display::BaseFont *medium,
                      display::BaseFont *large) {
  if (!painted_) {
    screen.fill(BACKGROUND);
    screen.filled_rectangle(24, 24, 740, 502, PANEL);
    screen.print(736, 26, small, MUTED, TextAlign::TOP_RIGHT, "mV");
    screen.print(72, PLOT_Y - 10, small, MUTED, TextAlign::TOP_RIGHT, "+1");
    screen.print(72, PLOT_Y + PLOT_H / 2 - 11, small, MUTED, TextAlign::TOP_RIGHT, "0");
    screen.print(72, PLOT_Y + PLOT_H - 13, small, MUTED, TextAlign::TOP_RIGHT, "-1");
    for (int i = 0; i <= ECG_WINDOW_SECONDS; ++i) {
      const int x = PLOT_X + (PLOT_W - 1) * i / ECG_WINDOW_SECONDS;
      screen.printf(x, PLOT_Y + PLOT_H + 8, small, MUTED, TextAlign::TOP_CENTER, "%d s", i - ECG_WINDOW_SECONDS);
    }
    screen.filled_rectangle(HEART_X, 24, HEART_W, 502, PANEL);
    screen.print(HEART_CENTER_X, 346, small, MUTED, TextAlign::CENTER, "beats per minute");
    screen.horizontal_line(24, 537, 976, GRID);
  }

  const bool signal_changed = shown_status_ != status_;
  shown_status_ = status_;
  if (!painted_ || signal_changed || shown_revision_ != revision_) {
    ecg_window_copy(&window_, shown_samples_.data());
    shown_revision_ = revision_;
    draw_plot_(screen, small);
  }

  const uint16_t bpm = esp_timer_get_time() - last_bpm_us_ < 5000000 ? bpm_ : 0;
  if (!painted_ || bpm != shown_bpm_) {
    shown_bpm_ = bpm;
    screen.filled_rectangle(HEART_X, 185, HEART_W, 139, PANEL);
    if (bpm) {
      screen.printf(HEART_CENTER_X, 254, bpm < 1000 ? large : medium, MINT, TextAlign::CENTER, "%u",
                    static_cast<unsigned>(bpm));
    } else {
      screen.print(HEART_CENTER_X, 254, large, MINT, TextAlign::CENTER, "--");
    }
  }

  const auto card = recording_.status();
  const auto drops = recording_.dropped_frames();
  if (!painted_ || signal_changed || shown_card_ != card || shown_drops_ != drops) {
    shown_card_ = card;
    shown_drops_ = drops;
    const char *state;
    switch (card) {
      case CardStatus::READY:
        state = drops ? "SD: packets dropped" : status_ == PolarStatus::LIVE ? "SD: recording" : "SD: ready";
        break;
      case CardStatus::OPENING: state = "SD: opening"; break;
      case CardStatus::MISSING: state = "SD: unavailable"; break;
      default: state = "SD: write error"; break;
    }
    screen.filled_rectangle(784, FOOTER_Y, 216, FOOTER_H, BACKGROUND);
    screen.print(1000, FOOTER_Y + 10, small, card == CardStatus::READY && !drops ? MUTED : AMBER,
                 TextAlign::TOP_RIGHT, state);
  }

  const bool saved = last_marker_.sequence != 0 && recording_.saved_marker() == last_marker_.sequence;
  if (card != CardStatus::READY) {
    marker_queued_ = false;
  }
  const bool pending = marker_queued_;
  const int marker_state = saved ? 2 : pending ? 1 : 0;
  if (shown_marker_ != last_marker_.sequence || shown_marker_state_ != marker_state) {
    shown_marker_ = last_marker_.sequence;
    shown_marker_state_ = marker_state;
    screen.filled_rectangle(24, FOOTER_Y, 740, FOOTER_H, BACKGROUND);
    if (shown_marker_ != 0) {
      const char *action = saved ? "saved" : pending ? "saving" : "not saved to SD";
      screen.printf(24, FOOTER_CENTER_Y, small, saved ? MINT : AMBER, TextAlign::CENTER_LEFT, "Shelly: %s (%s)",
                    symptom_label(last_marker_.presses), action);
    }
  }
  painted_ = true;
}

}  // namespace esphome::ecg_monitor
