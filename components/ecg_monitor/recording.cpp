#include "recording.h"

#include "esphome/core/log.h"

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_vfs_fat.h>
#include <driver/sdmmc_host.h>
#include <freertos/task.h>
#include <sys/stat.h>
#include <unistd.h>

namespace esphome::ecg_monitor {
namespace {
ESPHOME_LOG_TAG(TAG, "ecg.sd");
constexpr auto MOUNT = "/sd";
constexpr auto SYNC_INTERVAL_US = 2000000;

bool sync_file(FILE *file) {
  return file == nullptr || (fflush(file) == 0 && fsync(fileno(file)) == 0);
}

struct Files {
  sdmmc_card_t *card{nullptr};
  FILE *ecg{nullptr};
  FILE *events{nullptr};
  // Use one filesystem write per ECG frame. The arrays live on the writer task's stack.
  char rows[ECG_MAX_FRAME_POINTS * 78];

  bool open_session() {
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = GPIO_NUM_12;
    slot.cmd = GPIO_NUM_11;
    slot.d0 = GPIO_NUM_13;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    esp_vfs_fat_sdmmc_mount_config_t config{};
    config.max_files = 4;
    config.format_if_mount_failed = false;
    const esp_err_t mount_result = esp_vfs_fat_sdmmc_mount(MOUNT, &host, &slot, &config, &card);
    if (mount_result != ESP_OK) {
      ESP_LOGW(TAG, "microSD mount: %s", esp_err_to_name(mount_result));
      card = nullptr;
      return false;
    }

    char directory[32];
    bool created = false;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
      // An exclusive directory gives each recording a fresh pair of files.
      std::snprintf(directory, sizeof(directory), "%s/R%07" PRIX32, MOUNT, esp_random() & 0x0fffffff);
      if (mkdir(directory, 0777) == 0) {
        created = true;
        break;
      }
      if (errno != EEXIST) {
        break;
      }
    }
    if (!created) {
      ESP_LOGW(TAG, "Could not create recording directory (errno %d)", errno);
      return false;
    }
    char path[48];
    std::snprintf(path, sizeof(path), "%s/ecg.csv", directory);
    ecg = fopen(path, "w");
    std::snprintf(path, sizeof(path), "%s/events.csv", directory);
    events = fopen(path, "w");
    if (!ecg || !events || fputs("boot_us,polar_ns,ecg_uv,connection\n", ecg) < 0 ||
        fputs("boot_us,utc_ms,sequence,presses,symptom\n", events) < 0 || !sync()) {
      ESP_LOGW(TAG, "Could not initialize recording files (errno %d)", errno);
      return false;
    }
    return true;
  }

  bool write(const ECGPacket &packet) {
    size_t written = 0;
    for (size_t i = 0; i < packet.frame.count; ++i) {
      const uint64_t before_last = (packet.frame.count - 1 - i) * ECG_PERIOD_NS;
      const uint64_t strap_ns = packet.frame.timestamp_ns - std::min(before_last, packet.frame.timestamp_ns);
      const int64_t boot_us = packet.last_boot_us - static_cast<int64_t>(before_last / 1000);
      const int n = std::snprintf(rows + written, sizeof(rows) - written,
                                  "%" PRId64 ",%" PRIu64 ",%" PRId32 ",%" PRIu32 "\n", boot_us,
                                  strap_ns, packet.frame.microvolts[i], packet.connection);
      if (n < 0 || static_cast<size_t>(n) >= sizeof(rows) - written) {
        return false;
      }
      written += n;
    }
    return fwrite(rows, 1, written, ecg) == written;
  }

  bool write(const Symptom &event) {
    if (fprintf(events, "%" PRId64 ",", event.boot_us) < 0) {
      return false;
    }
    if (event.utc_ms > 0 && fprintf(events, "%" PRId64, event.utc_ms) < 0) {
      return false;
    }
    return fprintf(events, ",%" PRIu32 ",%u,%s\n", event.sequence, static_cast<unsigned>(event.presses),
                   symptom_label(event.presses)) >= 0 && sync();
  }

  bool sync() { return sync_file(ecg) && sync_file(events); }

  bool close() {
    bool ok = sync();
    if (ecg) {
      ok = fclose(ecg) == 0 && ok;
      ecg = nullptr;
    }
    if (events) {
      ok = fclose(events) == 0 && ok;
      events = nullptr;
    }
    if (card) {
      ok = esp_vfs_fat_sdcard_unmount(MOUNT, card) == ESP_OK && ok;
      card = nullptr;
    }
    return ok;
  }
};
}  // namespace

const char *symptom_label(uint8_t presses) {
  switch (presses) {
    case 1: return "symptoom";
    case 2: return "duizeligheid";
    case 3: return "hartkloppingen";
    default: return "";
  }
}

bool Recording::setup() {
  queue_ = xQueueCreate(24, sizeof(Item));
  finished_ = xSemaphoreCreateBinary();
  if (queue_ && finished_ && xTaskCreate(task_, "ecg_sd", 12288, this, 2, nullptr) == pdPASS) {
    return true;
  }
  requested_ = false;
  status_ = CardStatus::ERROR;
  if (queue_) {
    vQueueDelete(queue_);
    queue_ = nullptr;
  }
  if (finished_) {
    vSemaphoreDelete(finished_);
    finished_ = nullptr;
  }
  return false;
}

void Recording::set_requested(bool requested) {
  if (queue_ && !shutdown_.load()) {
    requested_ = requested;
  }
}

void Recording::shutdown() {
  if (finished_) {
    shutdown_ = true;
    requested_ = false;
    if (xSemaphoreTake(finished_, pdMS_TO_TICKS(1600)) != pdTRUE) {
      ESP_LOGW(TAG, "Timed out waiting for microSD shutdown");
    }
  }
}

bool Recording::submit_(Item &item) {
  if (!queue_ || !requested_.load() || status_.load() != CardStatus::RECORDING) {
    return false;
  }
  item.generation = generation_.load();
  if (xQueueSend(queue_, &item, 0) == pdTRUE) {
    return true;
  }
  if (item.type == Item::ECG) {
    ++dropped_frames_;
  }
  return false;
}

bool Recording::submit(const ECGPacket &packet) {
  Item item{};
  item.type = Item::ECG;
  item.packet = packet;
  return submit_(item);
}

bool Recording::submit(const Symptom &symptom) {
  Item item{};
  item.type = Item::SYMPTOM;
  item.symptom = symptom;
  return submit_(item);
}

void Recording::task_(void *self) {
  auto *recording = static_cast<Recording *>(self);
  recording->run_();
  xSemaphoreGive(recording->finished_);
  vTaskDelete(nullptr);
}

void Recording::run_() {
  Files files;
  Item item;
  int64_t next_mount = 0;
  int64_t next_sync = 0;
  bool dirty = false;
  for (;;) {
    const int64_t now = esp_timer_get_time();
    if (!files.card) {
      if (shutdown_.load()) {
        return;
      }
      if (!requested_.load()) {
        if (status_.load() != CardStatus::ERROR) {
          status_ = CardStatus::OFF;
        }
        next_mount = 0;
      } else if (now >= next_mount) {
        status_ = CardStatus::OPENING;
        if (files.open_session()) {
          ++generation_;
          status_ = CardStatus::RECORDING;
          dirty = false;
          next_sync = now + SYNC_INTERVAL_US;
          continue;
        }
        const bool mounted = files.card != nullptr;
        files.close();
        status_ = mounted ? CardStatus::ERROR : CardStatus::MISSING;
        if (mounted) {
          requested_ = false;
        }
        next_mount = now + 5000000;
      }
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }

    if (!requested_.load()) {
      status_ = CardStatus::STOPPING;
    }
    const bool received = xQueueReceive(queue_, &item, pdMS_TO_TICKS(100)) == pdTRUE;
    bool ok = true;
    if (received && item.generation == generation_.load()) {
      if (item.type == Item::ECG) {
        ok = files.write(item.packet);
        dirty = true;
      } else {
        ok = files.write(item.symptom);
        if (ok) {
          saved_marker_ = item.symptom.sequence;
          dirty = false;
        }
      }
    }
    if (ok && dirty && now >= next_sync) {
      ok = files.sync();
      dirty = false;
      next_sync = now + SYNC_INTERVAL_US;
    }
    if (!ok) {
      status_ = CardStatus::ERROR;
      requested_ = false;
      files.close();
      xQueueReset(queue_);
      ESP_LOGW(TAG, "microSD write failed (errno %d)", errno);
    } else if (!received && !requested_.load() && uxQueueMessagesWaiting(queue_) == 0) {
      status_ = files.close() ? CardStatus::OFF : CardStatus::ERROR;
      next_mount = 0;
    } else if (requested_.load() && status_.load() == CardStatus::STOPPING) {
      status_ = CardStatus::RECORDING;
    }
  }
}

}  // namespace esphome::ecg_monitor
