#include "ecg_monitor.h"

#include <algorithm>
#include <cstdio>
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
const Color BUTTON{28, 49, 67};

constexpr int PLOT_X = 80;
constexpr int PLOT_Y = 110;
constexpr int PLOT_W = 657;
constexpr int PLOT_H = 376;
constexpr int HEART_X = 784;
constexpr int HEART_W = 216;
constexpr int HEART_CENTER_X = HEART_X + HEART_W / 2;
constexpr int FOOTER_Y = 546;
constexpr int FOOTER_H = 44;
constexpr int FOOTER_CENTER_Y = FOOTER_Y + FOOTER_H / 2;

struct FooterButton {
  int x;
  int width;

  bool contains(int point) const { return point >= x && point < x + width; }
};

constexpr FooterButton SCALE_BUTTON{474, 89};
constexpr FooterButton PAUSE_BUTTON{573, 89};
constexpr FooterButton RECORD_BUTTON{914, 86};

struct Scale {
  int32_t microvolts;
  const char *top;
  const char *bottom;
  const char *label;
};
constexpr Scale SCALES[] = {
    {500, "+0.5", "-0.5", "±0.5 mV"},
    {1000, "+1", "-1", "±1 mV"},
    {2000, "+2", "-2", "±2 mV"},
    {4000, "+4", "-4", "±4 mV"},
};

void draw_button(display::Display &screen, display::BaseFont *font, FooterButton button, const char *label,
                 bool active = true) {
  screen.filled_rectangle(button.x, FOOTER_Y + 4, button.width, FOOTER_H - 8, BUTTON);
  screen.print(button.x + button.width / 2, FOOTER_CENTER_Y, font, active ? TEXT : MUTED, TextAlign::CENTER, label);
}
}  // namespace

void ECGMonitor::draw_plot_(display::Display &screen, display::BaseFont *small) {
  screen.filled_rectangle(PLOT_X, PLOT_Y, PLOT_W, PLOT_H, PLOT);
  for (int i = 0; i <= 4; ++i) {
    screen.horizontal_line(PLOT_X, PLOT_Y + (PLOT_H - 1) * i / 4, PLOT_W, GRID);
  }
  for (int i = 0; i <= ECG_WINDOW_SECONDS; ++i) {
    screen.vertical_line(PLOT_X + (PLOT_W - 1) * i / ECG_WINDOW_SECONDS, PLOT_Y, PLOT_H, GRID);
  }

  const auto &scale = SCALES[scale_];
  screen.filled_rectangle(30, PLOT_Y - 10, 48, PLOT_H + 20, PANEL);
  screen.print(72, PLOT_Y - 10, small, MUTED, TextAlign::TOP_RIGHT, scale.top);
  screen.print(72, PLOT_Y + PLOT_H / 2 - 11, small, MUTED, TextAlign::TOP_RIGHT, "0");
  screen.print(72, PLOT_Y + PLOT_H - 13, small, MUTED, TextAlign::TOP_RIGHT, scale.bottom);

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
    const int clamped = std::clamp(point, -scale.microvolts, scale.microvolts);
    const int y = PLOT_Y + (scale.microvolts - clamped) * (PLOT_H - 2) / (2 * scale.microvolts);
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
  if (!paused_ && status_ != PolarStatus::LIVE) {
    const char *hint = status_ == PolarStatus::SEARCHING ? "Wear the Polar H10 chest strap" : "Waiting for ECG signal";
    screen.print(PLOT_X + PLOT_W / 2, PLOT_Y + PLOT_H / 2 - 32, small, TEXT, TextAlign::CENTER, hint);
  }
}

void ECGMonitor::draw(display::Display &screen, display::BaseFont *small, display::BaseFont *medium,
                      display::BaseFont *large) {
  if (!painted_) {
    screen.fill(BACKGROUND);
    screen.filled_rectangle(24, 24, 740, 502, PANEL);
    screen.print(45, 39, medium, TEXT, "Last 5 seconds");
    screen.print(736, 76, small, MUTED, TextAlign::TOP_RIGHT, "mV");
    for (int i = 0; i <= ECG_WINDOW_SECONDS; ++i) {
      const int x = PLOT_X + (PLOT_W - 1) * i / ECG_WINDOW_SECONDS;
      screen.printf(x, PLOT_Y + PLOT_H + 8, small, MUTED, TextAlign::TOP_CENTER, "%d s", i - ECG_WINDOW_SECONDS);
    }
    screen.filled_rectangle(HEART_X, 24, HEART_W, 502, PANEL);
    screen.print(HEART_CENTER_X, 183, medium, TEXT, TextAlign::CENTER, "Heart rate");
    screen.print(HEART_CENTER_X, 358, small, MUTED, TextAlign::CENTER, "beats per minute");
    screen.horizontal_line(24, 537, 976, GRID);
  }

  if (shown_status_ != status_) {
    shown_status_ = status_;
    plot_dirty_ = true;
    controls_dirty_ = true;
  }

  const uint16_t bpm = esp_timer_get_time() - last_bpm_us_ < 5000000 ? bpm_ : 0;
  if (!painted_ || bpm != shown_bpm_) {
    shown_bpm_ = bpm;
    screen.filled_rectangle(HEART_X, 205, HEART_W, 139, PANEL);
    if (bpm) {
      screen.printf(HEART_CENTER_X, 274, bpm < 1000 ? large : medium, MINT, TextAlign::CENTER, "%u",
                    static_cast<unsigned>(bpm));
    } else {
      screen.print(HEART_CENTER_X, 274, large, MINT, TextAlign::CENTER, "--");
    }
  }

  if (!paused_ && shown_revision_ != revision_) {
    ecg_window_copy(&window_, shown_samples_.data());
    shown_revision_ = revision_;
    plot_dirty_ = true;
  }
  if (plot_dirty_) {
    draw_plot_(screen, small);
    plot_dirty_ = false;
  }
  if (controls_dirty_) {
    screen.filled_rectangle(45, 73, 445, 27, PANEL);
    screen.print(45, 76, small, paused_ ? AMBER : MUTED, paused_ ? "Graph paused" : "Raw signal / 130 Hz");
    draw_button(screen, small, SCALE_BUTTON, SCALES[scale_].label);
    draw_button(screen, small, PAUSE_BUTTON, paused_ ? "Resume" : "Pause", paused_ || status_ == PolarStatus::LIVE);
    controls_dirty_ = false;
  }

  const auto card = recording_.status();
  const auto drops = recording_.dropped_frames();
  if (!painted_ || shown_card_ != card || shown_drops_ != drops) {
    shown_card_ = card;
    shown_drops_ = drops;
    const char *state;
    switch (card) {
      case CardStatus::RECORDING: state = drops ? "SD: packets dropped" : "SD: recording"; break;
      case CardStatus::OPENING: state = "SD: opening"; break;
      case CardStatus::MISSING: state = "SD: unavailable"; break;
      case CardStatus::STOPPING: state = "SD: closing"; break;
      case CardStatus::ERROR: state = "SD: write error"; break;
      default: state = "SD: safe to remove"; break;
    }
    screen.filled_rectangle(685, FOOTER_Y, 223, FOOTER_H, BACKGROUND);
    screen.print(698, FOOTER_CENTER_Y, small, card == CardStatus::RECORDING && !drops ? MUTED : AMBER,
                 TextAlign::CENTER_LEFT, state);
    const bool running = card == CardStatus::OPENING || card == CardStatus::RECORDING || card == CardStatus::MISSING;
    draw_button(screen, small, RECORD_BUTTON, running ? "Stop" : "Start", card != CardStatus::STOPPING);
  }

  const bool saved = last_marker_.sequence != 0 && recording_.saved_marker() == last_marker_.sequence;
  if (card != CardStatus::RECORDING && card != CardStatus::STOPPING) {
    marker_queued_ = false;
  }
  const bool pending = marker_queued_;
  const int marker_state = saved ? 2 : pending ? 1 : 0;
  if (!painted_ || shown_marker_ != last_marker_.sequence || shown_marker_state_ != marker_state) {
    shown_marker_ = last_marker_.sequence;
    shown_marker_state_ = marker_state;
    screen.filled_rectangle(24, FOOTER_Y, 440, FOOTER_H, BACKGROUND);
    if (shown_marker_ == 0) {
      screen.print(24, FOOTER_CENTER_Y, small, MUTED, TextAlign::CENTER_LEFT, "Shelly: waiting for a symptom marker");
    } else {
      const char *action = saved ? "saved" : pending ? "saving" : "not saved to SD";
      screen.printf(24, FOOTER_CENTER_Y, small, saved ? MINT : AMBER, TextAlign::CENTER_LEFT, "Shelly: %s (%s)",
                    symptom_label(last_marker_.presses), action);
    }
  }
  painted_ = true;
}

void ECGMonitor::touch(int x, int y) {
  if (y < FOOTER_Y || y >= FOOTER_Y + FOOTER_H) {
    return;
  }
  if (SCALE_BUTTON.contains(x)) {
    scale_ = (scale_ + 1) % std::size(SCALES);
    plot_dirty_ = true;
    controls_dirty_ = true;
  } else if (PAUSE_BUTTON.contains(x) && (paused_ || status_ == PolarStatus::LIVE)) {
    if (!paused_ && shown_revision_ != revision_) {
      ecg_window_copy(&window_, shown_samples_.data());
      shown_revision_ = revision_;
    }
    paused_ = !paused_;
    plot_dirty_ = true;
    controls_dirty_ = true;
  } else if (RECORD_BUTTON.contains(x) && recording_.status() != CardStatus::STOPPING) {
    recording_.set_requested(!recording_.requested());
  }
}

}  // namespace esphome::ecg_monitor
