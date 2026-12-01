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

class Recording {
 public:
  bool setup();
  void shutdown();
  bool submit(const ECGPacket &packet);
  bool submit(const Symptom &symptom);

 private:
  struct Item {
    enum Type : uint8_t { ECG, SYMPTOM } type;
    ECGPacket packet;
    Symptom symptom;
  };

  bool submit_(Item &item);
  void run_();
  static void task_(void *self);

  QueueHandle_t queue_{nullptr};
  SemaphoreHandle_t finished_{nullptr};
  std::atomic<bool> shutdown_{false};
  std::atomic<bool> ready_{false};
  bool reported_overflow_{false};
};

}  // namespace esphome::ecg_monitor
