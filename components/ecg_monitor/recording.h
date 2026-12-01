#pragma once

#include "ecg_data.h"

#include <atomic>
#include <cstdio>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

namespace esphome::ecg_monitor {

struct ECGPacket {
  ecg_frame_t frame;
  int64_t last_boot_us;
  uint32_t connection;
};

struct Symptom {
  uint32_t sequence;
  int64_t boot_us;
  int64_t utc_ms;
  uint8_t presses;
};

const char *symptom_label(uint8_t presses);

enum class CardStatus : uint8_t { OPENING, RECORDING, MISSING, STOPPING, OFF, ERROR };

class Recording {
 public:
  bool setup();
  void shutdown();
  void set_requested(bool requested);
  bool requested() const { return requested_.load(); }
  CardStatus status() const { return status_.load(); }
  uint32_t saved_marker() const { return saved_marker_.load(); }
  uint32_t dropped_frames() const { return dropped_frames_.load(); }
  bool submit(const ECGPacket &packet);
  bool submit(const Symptom &symptom);

 private:
  struct Item {
    enum Type : uint8_t { ECG, SYMPTOM } type;
    uint32_t generation;
    ECGPacket packet;
    Symptom symptom;
  };

  bool submit_(Item &item);
  void run_();
  static void task_(void *self);

  QueueHandle_t queue_{nullptr};
  SemaphoreHandle_t finished_{nullptr};
  std::atomic<bool> requested_{true};
  std::atomic<bool> shutdown_{false};
  std::atomic<CardStatus> status_{CardStatus::OPENING};
  std::atomic<uint32_t> generation_{0};
  std::atomic<uint32_t> saved_marker_{0};
  std::atomic<uint32_t> dropped_frames_{0};
};

}  // namespace esphome::ecg_monitor
