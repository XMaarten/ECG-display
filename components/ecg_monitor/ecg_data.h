#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ECG_HZ 130
#define ECG_PERIOD_NS (UINT64_C(1000000000) / ECG_HZ)
#define ECG_WINDOW_SECONDS 5
#define ECG_WINDOW_POINTS (ECG_HZ * ECG_WINDOW_SECONDS + 1)
// Store extra history for delayed playback and differences between the two clocks.
#define ECG_HISTORY_POINTS (ECG_WINDOW_POINTS + 3 * ECG_HZ)
#define ECG_ATT_MTU 247
#define ECG_MAX_FRAME_POINTS ((ECG_ATT_MTU - 3 - 10) / 3)
#define ECG_NO_POINT INT32_MIN

typedef struct {
    uint64_t timestamp_ns;
    size_t count;
    int32_t microvolts[ECG_MAX_FRAME_POINTS];
} ecg_frame_t;

typedef struct {
    int32_t microvolts[ECG_HISTORY_POINTS];
    size_t next;
    size_t count;
    uint64_t last_timestamp_ns;
    float baseline_uv;
} ecg_window_t;

#ifdef __cplusplus
extern "C" {
#endif
bool ecg_parse_frame(const uint8_t *bytes, size_t length, ecg_frame_t *frame);
bool ecg_parse_heart_rate(const uint8_t *bytes, size_t length, uint16_t *bpm);
bool ecg_parse_shelly(const uint8_t *bytes, size_t length, uint8_t *packet_id, uint8_t *presses);
void ecg_window_reset(ecg_window_t *window);
// Store baseline-corrected samples for display without modifying the source frame.
void ecg_window_push(ecg_window_t *window, const ecg_frame_t *frame);
// Copy five seconds ending at sample_offset relative to the newest received sample.
void ecg_window_copy(const ecg_window_t *window, int32_t *points, int sample_offset);
#ifdef __cplusplus
}
#endif
