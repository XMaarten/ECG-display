#include "buffered_rgb.h"

#include "esphome/core/log.h"

#include <cstring>
#include <esp_attr.h>
#include <esp_lcd_panel_ops.h>
#include <freertos/task.h>
#include <utility>

namespace esphome::buffered_rgb {
namespace {
ESPHOME_LOG_TAG(TAG, "display.buffered_rgb");
constexpr int BOUNCE_LINES = 20;
constexpr size_t DMA_BURST_BYTES = 64;
}  // namespace

void BufferedRgb::setup() {
  this->setup_enables_();

  // Configure the ESP-IDF panel with the timing and pin mapping from ESPHome.
  esp_lcd_rgb_panel_config_t config{};
  config.clk_src = LCD_CLK_SRC_PLL160M;
  config.timings.pclk_hz = this->pclk_frequency_;
  config.timings.h_res = this->width_;
  config.timings.v_res = this->height_;
  config.timings.hsync_pulse_width = this->hsync_pulse_width_;
  config.timings.hsync_back_porch = this->hsync_back_porch_;
  config.timings.hsync_front_porch = this->hsync_front_porch_;
  config.timings.vsync_pulse_width = this->vsync_pulse_width_;
  config.timings.vsync_back_porch = this->vsync_back_porch_;
  config.timings.vsync_front_porch = this->vsync_front_porch_;
  config.timings.flags.pclk_active_neg = this->pclk_inverted_;
  config.data_width = sizeof(this->data_pins_) / sizeof(this->data_pins_[0]);
  config.bits_per_pixel = 16;
  config.num_fbs = 2;
  config.bounce_buffer_size_px = this->width_ * BOUNCE_LINES;
  config.dma_burst_size = DMA_BURST_BYTES;
  config.hsync_gpio_num = this->hsync_pin_ ? this->hsync_pin_->get_pin() : static_cast<int>(GPIO_NUM_NC);
  config.vsync_gpio_num = this->vsync_pin_ ? this->vsync_pin_->get_pin() : static_cast<int>(GPIO_NUM_NC);
  config.de_gpio_num = this->de_pin_ ? this->de_pin_->get_pin() : static_cast<int>(GPIO_NUM_NC);
  config.pclk_gpio_num = this->pclk_pin_->get_pin();
  config.disp_gpio_num = GPIO_NUM_NC;
  for (size_t i = 0; i < config.data_width; ++i) {
    config.data_gpio_nums[i] = this->data_pins_[i]->get_pin();
  }
  config.flags.fb_in_psram = true;

  esp_err_t err = esp_lcd_new_rgb_panel(&config, &this->handle_);
  void *front = nullptr;
  void *back = nullptr;
  if (err == ESP_OK) {
    err = esp_lcd_rgb_panel_get_frame_buffer(this->handle_, 2, &front, &back);
  }
  if (err == ESP_OK) {
    esp_lcd_rgb_panel_event_callbacks_t callbacks{};
    callbacks.on_frame_buf_complete = &BufferedRgb::frame_complete;
    err = esp_lcd_rgb_panel_register_event_callbacks(this->handle_, &callbacks, this);
  }
  if (err == ESP_OK) {
    err = esp_lcd_panel_reset(this->handle_);
  }
  if (err == ESP_OK) {
    err = esp_lcd_panel_init(this->handle_);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "RGB panel setup failed: %s", esp_err_to_name(err));
    if (this->handle_) {
      esp_lcd_panel_del(this->handle_);
      this->handle_ = nullptr;
    }
    this->mark_failed(LOG_STR("RGB panel setup failed"));
    return;
  }
  this->fb_ = static_cast<uint16_t *>(front);
  this->buffer_ = static_cast<uint16_t *>(back);
}

bool IRAM_ATTR BufferedRgb::frame_complete(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t *,
                                          void *context) {
  auto *display = static_cast<BufferedRgb *>(context);
  portENTER_CRITICAL_ISR(&display->frame_lock_);
  ++display->frames_;
  portEXIT_CRITICAL_ISR(&display->frame_lock_);
  return false;
}

uint32_t BufferedRgb::frame_count_() {
  portENTER_CRITICAL(&this->frame_lock_);
  const uint32_t frames = this->frames_;
  portEXIT_CRITICAL(&this->frame_lock_);
  return frames;
}

void BufferedRgb::recycle_buffer_() {
  std::swap(this->fb_, this->buffer_);
  // The writer redraws only changed regions. Catch the released buffer up before drawing into it.
  const size_t row_bytes = (this->x_high_ - this->x_low_ + 1) * sizeof(uint16_t);
  for (size_t y = this->y_low_; y <= this->y_high_; ++y) {
    const size_t offset = y * this->width_ + this->x_low_;
    std::memcpy(this->buffer_ + offset, this->fb_ + offset, row_bytes);
  }
  this->x_low_ = this->width_;
  this->y_low_ = this->height_;
  this->x_high_ = 0;
  this->y_high_ = 0;
  this->pending_ = false;
}

void BufferedRgb::update() {
  if (this->is_failed()) {
    return;
  }
  if (this->pending_) {
    // One callback may already be in flight when the new framebuffer is submitted.
    if (this->frame_count_() - this->submitted_frame_ < 2) {
      return;
    }
    this->recycle_buffer_();
  }

  this->updating_ = true;
  this->do_update_();
  this->updating_ = false;
  if (this->x_low_ > this->x_high_ || this->y_low_ > this->y_high_) {
    return;
  }
  const auto err = esp_lcd_panel_draw_bitmap(this->handle_, 0, 0, this->width_, this->height_, this->buffer_);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "RGB framebuffer submission failed: %s", esp_err_to_name(err));
    return;
  }
  this->submitted_frame_ = this->frame_count_();
  this->pending_ = true;
}

}  // namespace esphome::buffered_rgb
