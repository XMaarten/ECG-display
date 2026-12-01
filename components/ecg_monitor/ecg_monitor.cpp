#include "ecg_monitor.h"
#include "esphome/core/log.h"
#include "esphome/core/defines.h"

#ifdef USE_MQTT
#include "esphome/components/mqtt/mqtt_client.h"
#endif

#include <cstdlib>
#include <esp_random.h>
#include <esp_timer.h>
#include <sys/time.h>

namespace esphome::ecg_monitor {
namespace {
ESPHOME_LOG_TAG(TAG, "ecg.polar");
using esphome::esp32_ble_tracker::ClientState;
using esphome::esp32_ble_tracker::ESPBTUUID;

enum { CONTROL, DATA, HEART_RATE };
constexpr auto PMD_SERVICE = "FB005C80-02E7-F387-1CAD-8ACD2D8DF0C8";
constexpr auto PMD_CONTROL = "FB005C81-02E7-F387-1CAD-8ACD2D8DF0C8";
constexpr auto PMD_DATA = "FB005C82-02E7-F387-1CAD-8ACD2D8DF0C8";
constexpr int64_t SETUP_TIMEOUT_US = 18000000;
constexpr int64_t STREAM_TIMEOUT_US = 5000000;
constexpr uint8_t START = 0x02;
constexpr uint8_t ECG = 0x00;

int64_t utc_ms() {
  timeval now{};
  gettimeofday(&now, nullptr);
  return now.tv_sec >= 1735689600 ? static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_usec / 1000 : 0;
}
}  // namespace

void ECGMonitor::setup() {
  boot_id_ = esp_random();
  ecg_window_reset(&window_);
  shown_samples_.fill(ECG_NO_POINT);
  sd_mode_pin_->setup();
  sd_mode_pin_->digital_write(true);
  if (!recording_.setup()) {
    ESP_LOGW(TAG, "Could not start microSD writer");
  }
  this->set_interval(1000, [this] {
    if (deadline_us_ != 0 && esp_timer_get_time() >= deadline_us_) {
      fail_("ECG timeout", 0);
    }
  });
}

void ECGMonitor::on_safe_shutdown() { recording_.shutdown(); }

void ECGMonitor::reset_link_() {
  status_ = PolarStatus::SEARCHING;
  deadline_us_ = 0;
  mtu_ready_ = false;
  waiting_for_start_ = false;
  ecg_started_ = false;
  time_anchor_ = false;
  bpm_ = 0;
  last_bpm_us_ = 0;
  ecg_window_reset(&window_);
  ++revision_;
}

void ECGMonitor::fail_(const char *step, int code) {
  ESP_LOGW(TAG, "%s (%d); reconnecting", step, code);
  reset_link_();
  this->parent()->disconnect();
}

void ECGMonitor::discover_() {
  auto *parent = this->parent();
  const auto service = ESPBTUUID::from_raw(PMD_SERVICE);
  const std::array<esp32_ble_client::BLECharacteristic *, 3> characteristics{
      parent->get_characteristic(service, ESPBTUUID::from_raw(PMD_CONTROL)),
      parent->get_characteristic(service, ESPBTUUID::from_raw(PMD_DATA)),
      parent->get_characteristic(0x180d, 0x2a37),
  };
  for (size_t i = 0; i < channel_.size(); ++i) {
    const auto *chr = characteristics[i];
    const auto *cccd = chr ? parent->get_config_descriptor(chr->handle) : nullptr;
    if (!cccd) {
      fail_("Missing GATT channel", static_cast<int>(i));
      return;
    }
    channel_[i] = {chr->handle, cccd->handle};
  }
  this->node_state = ClientState::CONNECTED;
  subscription_ = 0;
  subscribe_();
}

void ECGMonitor::subscribe_() {
  if (subscription_ == channel_.size()) {
    this->node_state = ClientState::ESTABLISHED;
    start_ecg_();
    return;
  }
  const auto result = this->parent()->register_for_notify(channel_[subscription_].value);
  if (result != ESP_OK) {
    fail_("Registering for notifications", result);
  }
}

void ECGMonitor::start_ecg_() {
  if (!mtu_ready_ || subscription_ != channel_.size() || waiting_for_start_ || ecg_started_) {
    return;
  }
  // Start ECG with sample rate 130 Hz and the H10's 14-bit setting.
  uint8_t command[] = {START, ECG, 0x00, 0x01, ECG_HZ, 0x00, 0x01, 0x01, 0x0e, 0x00};
  const auto *parent = this->parent();
  waiting_for_start_ = true;
  status_ = PolarStatus::STARTING;
  const auto result = esp_ble_gattc_write_char(parent->get_gattc_if(), parent->get_conn_id(),
                                              channel_[CONTROL].value, sizeof(command), command,
                                              ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE);
  if (result != ESP_OK) {
    fail_("Writing PMD start", result);
  }
}

void ECGMonitor::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t interface,
                                    esp_ble_gattc_cb_param_t *param) {
  switch (event) {
    case ESP_GATTC_REG_EVT: {
      const auto result = esp_ble_gatt_set_local_mtu(ECG_ATT_MTU);
      if (result != ESP_OK) {
        ESP_LOGW(TAG, "Setting local ATT MTU failed: %s", esp_err_to_name(result));
      }
      break;
    }
    case ESP_GATTC_CONNECT_EVT:
      reset_link_();
      subscription_ = 0;
      ++connection_;
      status_ = PolarStatus::CONNECTING;
      deadline_us_ = esp_timer_get_time() + SETUP_TIMEOUT_US;
      break;
    case ESP_GATTC_CFG_MTU_EVT:
      if (param->cfg_mtu.status == ESP_GATT_OK && param->cfg_mtu.mtu > 23) {
        mtu_ready_ = true;
        start_ecg_();
      } else {
        fail_("ATT MTU negotiation failed", param->cfg_mtu.status);
      }
      break;
    case ESP_GATTC_SEARCH_CMPL_EVT:
      if (param->search_cmpl.status == ESP_GATT_OK) {
        discover_();
      } else {
        fail_("GATT service discovery", param->search_cmpl.status);
      }
      break;
    case ESP_GATTC_REG_FOR_NOTIFY_EVT:
      if (param->reg_for_notify.status != ESP_GATT_OK) {
        fail_("Registering for notifications", param->reg_for_notify.status);
      }
      break;
    case ESP_GATTC_WRITE_DESCR_EVT:
      if (subscription_ < channel_.size() && param->write.handle == channel_[subscription_].cccd) {
        if (param->write.status == ESP_GATT_OK) {
          ++subscription_;
          subscribe_();
        } else {
          fail_("Writing CCCD", param->write.status);
        }
      }
      break;
    case ESP_GATTC_WRITE_CHAR_EVT:
      if (param->write.handle == channel_[CONTROL].value && param->write.status != ESP_GATT_OK) {
        fail_("Writing PMD start", param->write.status);
      }
      break;
    case ESP_GATTC_NOTIFY_EVT:
      if (deadline_us_ != 0) {
        notification_(param->notify.handle, param->notify.value, param->notify.value_len);
      }
      break;
    case ESP_GATTC_DISCONNECT_EVT:
    case ESP_GATTC_CLOSE_EVT:
      reset_link_();
      break;
    default:
      break;
  }
}

void ECGMonitor::notification_(uint16_t handle, const uint8_t *value, size_t length) {
  const int64_t now = esp_timer_get_time();
  if (handle == channel_[CONTROL].value && waiting_for_start_ && length >= 4 &&
      value[0] == 0xf0 && value[1] == START && value[2] == ECG) {
    if (value[3] == 0 || value[3] == 6) {
      waiting_for_start_ = false;
      ecg_started_ = true;
      deadline_us_ = now + STREAM_TIMEOUT_US;
    } else {
      fail_("Polar rejected ECG start", value[3]);
    }
  } else if (handle == channel_[DATA].value && ecg_started_) {
    ECGPacket packet;
    if (ecg_parse_frame(value, length, &packet.frame)) {
      on_frame_(packet, now);
    }
  } else if (handle == channel_[HEART_RATE].value && ecg_parse_heart_rate(value, length, &bpm_)) {
    last_bpm_us_ = now;
  }
}

void ECGMonitor::on_frame_(ECGPacket &packet, int64_t now) {
  const uint64_t sensor_ns = packet.frame.timestamp_ns;
  if (time_anchor_ && last_sensor_ns_ == sensor_ns) {
    return;
  }
  if (time_anchor_ && sensor_ns >= first_sensor_ns_) {
    packet.last_boot_us = first_boot_us_ + static_cast<int64_t>((sensor_ns - first_sensor_ns_) / 1000);
  } else {
    packet.last_boot_us = now;
  }
  if (!time_anchor_ || sensor_ns < last_sensor_ns_ || std::llabs(packet.last_boot_us - now) > 2000000) {
    if (time_anchor_) {
      ++connection_;
      ecg_window_reset(&window_);
    }
    first_sensor_ns_ = sensor_ns;
    first_boot_us_ = now;
    packet.last_boot_us = now;
    time_anchor_ = true;
  }
  last_sensor_ns_ = sensor_ns;
  packet.connection = connection_;
  deadline_us_ = now + STREAM_TIMEOUT_US;
  last_ecg_boot_us_ = packet.last_boot_us;
  status_ = PolarStatus::LIVE;
  ecg_window_push(&window_, &packet.frame);
  ++revision_;
  recording_.submit(packet);
  publish_(packet);
}

void ECGMonitor::shelly(const uint8_t *data, size_t length) {
  uint8_t packet_id;
  uint8_t presses;
  if (!ecg_parse_shelly(data, length, &packet_id, &presses) || packet_id_ == packet_id) {
    return;
  }
  packet_id_ = packet_id;
  const Symptom marker{++marker_sequence_, esp_timer_get_time(), utc_ms(), presses};
  marker_times_[(marker.sequence - 1) % marker_times_.size()] = marker.boot_us;
  if (!recording_.submit(marker)) {
    ESP_LOGW(TAG, "Could not queue symptom marker for microSD");
  }
  publish_(marker);
}

void ECGMonitor::publish_(const ECGPacket &packet) {
#ifdef USE_MQTT
  auto *client = mqtt::global_mqtt_client;
  if (client == nullptr || !client->is_connected()) {
    return;
  }
  std::string payload;
  payload.reserve(1100);
  payload += "{\"boot_id\":" + std::to_string(boot_id_) + ",\"connection\":" + std::to_string(packet.connection) +
             ",\"last_boot_us\":" + std::to_string(packet.last_boot_us) +
             ",\"last_polar_ns\":\"" + std::to_string(packet.frame.timestamp_ns) +
             "\",\"sample_rate_hz\":130,\"ecg_uv\":[";
  for (size_t i = 0; i < packet.frame.count; ++i) {
    if (i != 0) {
      payload += ',';
    }
    payload += std::to_string(packet.frame.microvolts[i]);
  }
  payload += "]}";
  client->publish(client->get_topic_prefix() + "/ecg", payload, 0, false);
#endif
}

void ECGMonitor::publish_(const Symptom &symptom) {
#ifdef USE_MQTT
  auto *client = mqtt::global_mqtt_client;
  if (client == nullptr || !client->is_connected()) {
    return;
  }
  std::string payload = "{\"boot_id\":" + std::to_string(boot_id_) +
                        ",\"boot_us\":" + std::to_string(symptom.boot_us) +
                        ",\"utc_ms\":" + (symptom.utc_ms > 0 ? std::to_string(symptom.utc_ms) : "null") +
                        ",\"sequence\":" + std::to_string(symptom.sequence) +
                        ",\"presses\":" + std::to_string(symptom.presses) +
                        ",\"symptom\":\"" + symptom_label(symptom.presses) + "\"}";
  client->publish(client->get_topic_prefix() + "/symptom", payload, 0, false);
#endif
}

}  // namespace esphome::ecg_monitor
