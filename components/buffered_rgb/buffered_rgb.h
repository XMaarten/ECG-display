#pragma once

#include "esphome/components/mipi_rgb/mipi_rgb.h"

#include <freertos/FreeRTOS.h>

namespace esphome::buffered_rgb {

class BufferedRgb : public mipi_rgb::MipiRgb {
 public:
  using MipiRgb::MipiRgb;

  void setup() override;
  void update() override;
  // ESP-IDF handles missing DMA completions at VSYNC. Do not request a restart every loop.
  void loop() override {}

 private:
  static bool frame_complete(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t *, void *context);
  uint32_t frame_count_();
  void recycle_buffer_();

  portMUX_TYPE frame_lock_ = portMUX_INITIALIZER_UNLOCKED;
  uint32_t frames_{0};
  uint32_t submitted_frame_{0};
  bool pending_{false};
};

}  // namespace esphome::buffered_rgb
