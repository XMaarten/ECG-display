#pragma once

#include "ecg_data.h"
#include "recording.h"
#include "esphome/components/ble_client/ble_client.h"
#include "esphome/components/display/display.h"
#include "esphome/core/component.h"
#include "esphome/core/gpio.h"

#include <array>

namespace esphome::ecg_monitor {

class ECGMonitor : public Component, public ble_client::BLEClientNode {
 public:
  void set_sd_mode_pin(GPIOPin *pin) { sd_mode_pin_ = pin; }
  void setup() override;
  void on_safe_shutdown() override;
  void gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t interface,
                           esp_ble_gattc_cb_param_t *param) override;

  void shelly(const uint8_t *data, size_t length);
  void draw(display::Display &screen, display::BaseFont *bpm_font);
  // Keep the display lambda in existing ESPHome configurations compatible.
  void draw(display::Display &screen, display::BaseFont *, display::BaseFont *, display::BaseFont *large) {
    this->draw(screen, large);
  }

 private:
  enum class PolarStatus : uint8_t { SEARCHING, CONNECTING, STARTING, LIVE };
  struct Channel {
    uint16_t value{0};
    uint16_t cccd{0};
  };

  void discover_();
  void subscribe_();
  void start_ecg_();
  void notification_(uint16_t handle, const uint8_t *value, size_t length);
  void on_frame_(ECGPacket &packet, int64_t now);
  void fail_(const char *step, int code);
  void reset_link_();
  void publish_(const ECGPacket &packet);
  void publish_(const Symptom &symptom);
  void draw_plot_(display::Display &screen, int64_t end_us);

  std::array<Channel, 3> channel_{};
  size_t subscription_{0};
  bool mtu_ready_{false};
  bool waiting_for_start_{false};
  bool ecg_started_{false};
  int64_t deadline_us_{0};
  uint32_t connection_{0};
  uint64_t first_sensor_ns_{0};
  uint64_t last_sensor_ns_{0};
  int64_t first_boot_us_{0};
  int64_t last_ecg_boot_us_{0};
  bool time_anchor_{false};
  PolarStatus status_{PolarStatus::SEARCHING};
  ecg_window_t window_{};
  uint32_t revision_{0};
  int64_t last_bpm_us_{0};
  uint16_t bpm_{0};

  GPIOPin *sd_mode_pin_{nullptr};
  Recording recording_;
  uint32_t boot_id_{0};
  int packet_id_{-1};
  uint32_t marker_sequence_{0};
  std::array<int64_t, 16> marker_times_{};

  bool painted_{false};
  bool markers_visible_{false};
  PolarStatus shown_status_{PolarStatus::STARTING};
  uint16_t shown_bpm_{0};
  uint32_t shown_revision_{0};
  uint32_t shown_marker_sequence_{0};
  std::array<int32_t, ECG_WINDOW_POINTS> shown_samples_{};
};

}  // namespace esphome::ecg_monitor
