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
constexpr int PLOT_Y = 197;
constexpr int PLOT_W = 657;
constexpr int PLOT_H = 302;
constexpr int BUTTON_X = 801;
constexpr int BUTTON_W = 181;
constexpr int RECORD_Y = 338;
constexpr int SCALE_Y = 447;
constexpr int PAUSE_Y = 504;
constexpr int BUTTON_H = 44;

struct Scale {
  int32_t microvolts;
  const char *top;
  const char *bottom;
  const char *label;
};
constexpr Scale SCALES[] = {
    {500, "+0,5", "-0,5", "±0,5 mV"},
    {1000, "+1", "-1", "±1 mV"},
    {2000, "+2", "-2", "±2 mV"},
    {4000, "+4", "-4", "±4 mV"},
};

void button(display::Display &screen, display::BaseFont *font, int y, const char *label, bool active = true) {
  screen.filled_rectangle(BUTTON_X, y, BUTTON_W, BUTTON_H, BUTTON);
  screen.print(BUTTON_X + BUTTON_W / 2, y + BUTTON_H / 2, font, active ? TEXT : MUTED, TextAlign::CENTER, label);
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
    const char *hint = status_ == PolarStatus::SEARCHING ? "Doe de Polar H10-borstband om" : "Wachten op ECG-signaal";
    screen.print(PLOT_X + PLOT_W / 2, PLOT_Y + PLOT_H / 2 - 32, small, TEXT, TextAlign::CENTER, hint);
  }
}

void ECGMonitor::draw(display::Display &screen, display::BaseFont *small, display::BaseFont *medium,
                      display::BaseFont *large) {
  if (!painted_) {
    screen.fill(BACKGROUND);
    screen.print(24, 28, medium, TEXT, "ECG-monitor");
    screen.filled_rectangle(24, 96, 740, 477, PANEL);
    screen.print(45, 114, medium, TEXT, "Laatste 5 seconden");
    screen.print(736, 162, small, MUTED, TextAlign::TOP_RIGHT, "mV");
    for (int i = 0; i <= ECG_WINDOW_SECONDS; ++i) {
      const int x = PLOT_X + (PLOT_W - 1) * i / ECG_WINDOW_SECONDS;
      screen.printf(x, 507, small, MUTED, TextAlign::TOP_CENTER, "%d s", i - ECG_WINDOW_SECONDS);
    }
    screen.filled_rectangle(784, 96, 215, 153, PANEL);
    screen.print(801, 110, medium, TEXT, "Hartslag");
    screen.print(801, 213, small, MUTED, "slagen per minuut");
    screen.filled_rectangle(784, 262, 215, 135, PANEL);
    screen.print(801, 273, medium, TEXT, "Opname");
    screen.filled_rectangle(784, 410, 215, 163, PANEL);
    screen.print(801, 421, small, MUTED, "Grafiekschaal");
  }

  if (!painted_ || shown_status_ != status_) {
    shown_status_ = status_;
    const char *text;
    switch (status_) {
      case PolarStatus::LIVE: text = "Polar H10 verbonden"; break;
      case PolarStatus::CONNECTING: text = "Verbinden"; break;
      case PolarStatus::STARTING: text = "ECG starten"; break;
      default: text = "Polar H10 zoeken"; break;
    }
    screen.filled_rectangle(747, 25, 252, 47, PANEL);
    screen.filled_circle(767, 48, 5, status_ == PolarStatus::LIVE ? MINT : AMBER);
    screen.print(783, 48, small, TEXT, TextAlign::CENTER_LEFT, text);
    plot_dirty_ = true;
    controls_dirty_ = true;
  }

  const uint16_t bpm = esp_timer_get_time() - last_bpm_us_ < 5000000 ? bpm_ : 0;
  if (!painted_ || bpm != shown_bpm_) {
    shown_bpm_ = bpm;
    screen.filled_rectangle(801, 141, 181, 70, PANEL);
    if (bpm) {
      screen.printf(801, 140, large, MINT, "%u", static_cast<unsigned>(bpm));
    } else {
      screen.print(801, 140, large, MINT, "--");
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
    screen.filled_rectangle(45, 155, 445, 35, PANEL);
    screen.print(45, 162, small, paused_ ? AMBER : MUTED, paused_ ? "Grafiek gepauzeerd" : "Ruw signaal / 130 Hz");
    button(screen, small, SCALE_Y, SCALES[scale_].label);
    button(screen, small, PAUSE_Y, paused_ ? "Hervatten" : "Pauzeren", paused_ || status_ == PolarStatus::LIVE);
    controls_dirty_ = false;
  }

  const auto card = recording_.status();
  const auto drops = recording_.dropped_frames();
  if (!painted_ || shown_card_ != card || shown_drops_ != drops) {
    shown_card_ = card;
    shown_drops_ = drops;
    const char *state;
    switch (card) {
      case CardStatus::RECORDING: state = drops ? "SD: pakketten gemist" : "SD: schrijft"; break;
      case CardStatus::OPENING: state = "SD: openen"; break;
      case CardStatus::MISSING: state = "SD: niet beschikbaar"; break;
      case CardStatus::STOPPING: state = "SD: afsluiten"; break;
      case CardStatus::ERROR: state = "SD: schrijffout"; break;
      default: state = "SD: veilig te verwijderen"; break;
    }
    screen.filled_rectangle(794, 306, 195, 28, PANEL);
    screen.print(801, 306, small, card == CardStatus::RECORDING && !drops ? MINT : AMBER, state);
    const bool running = card == CardStatus::OPENING || card == CardStatus::RECORDING || card == CardStatus::MISSING;
    button(screen, small, RECORD_Y, running ? "Stoppen" : "Starten", card != CardStatus::STOPPING);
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
    screen.filled_rectangle(45, 537, 699, 27, PANEL);
    if (shown_marker_ == 0) {
      screen.print(45, 538, small, MUTED, "Shelly: wacht op een symptoommarkering");
    } else {
      const char *action = saved ? "opgeslagen" : pending ? "bezig met opslaan" : "niet opgeslagen op SD";
      screen.printf(45, 538, small, saved ? MINT : AMBER, "Shelly: %s (%s)", symptom_label(last_marker_.presses), action);
    }
  }
  painted_ = true;
}

void ECGMonitor::touch(int x, int y) {
  if (x < BUTTON_X || x >= BUTTON_X + BUTTON_W) {
    return;
  }
  if (y >= SCALE_Y && y < SCALE_Y + BUTTON_H) {
    scale_ = (scale_ + 1) % std::size(SCALES);
    plot_dirty_ = true;
    controls_dirty_ = true;
  } else if (y >= PAUSE_Y && y < PAUSE_Y + BUTTON_H && (paused_ || status_ == PolarStatus::LIVE)) {
    if (!paused_ && shown_revision_ != revision_) {
      ecg_window_copy(&window_, shown_samples_.data());
      shown_revision_ = revision_;
    }
    paused_ = !paused_;
    plot_dirty_ = true;
    controls_dirty_ = true;
  } else if (y >= RECORD_Y && y < RECORD_Y + BUTTON_H && recording_.status() != CardStatus::STOPPING) {
    recording_.set_requested(!recording_.requested());
  }
}

}  // namespace esphome::ecg_monitor
