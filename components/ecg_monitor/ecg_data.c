#include "ecg_data.h"

#include <string.h>

#define PMD_HEADER_SIZE 10
#define ECG_SAMPLE_SIZE 3
// At 130 Hz, this one-pole baseline tracker has a cutoff of about 0.5 Hz.
#define BASELINE_ALPHA (1.0f / 42.0f)

bool ecg_parse_frame(const uint8_t *bytes, size_t length, ecg_frame_t *frame)
{
    if (length <= PMD_HEADER_SIZE || bytes[0] != 0x00 || bytes[9] != 0x00) {
        return false;
    }
    const size_t payload_size = length - PMD_HEADER_SIZE;
    const size_t count = payload_size / ECG_SAMPLE_SIZE;
    if (payload_size % ECG_SAMPLE_SIZE != 0 || count > ECG_MAX_FRAME_POINTS) {
        return false;
    }

    uint64_t timestamp = 0;
    for (size_t i = 0; i < 8; ++i) {
        timestamp |= (uint64_t)bytes[1 + i] << (8 * i);
    }
    frame->timestamp_ns = timestamp;
    frame->count = count;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *sample = bytes + PMD_HEADER_SIZE + i * ECG_SAMPLE_SIZE;
        int32_t value = sample[0] | (sample[1] << 8) | (sample[2] << 16);
        if (value & 0x800000) {
            value -= 0x1000000;
        }
        frame->microvolts[i] = value;
    }
    return true;
}

bool ecg_parse_heart_rate(const uint8_t *bytes, size_t length, uint16_t *bpm)
{
    if (length < 2) {
        return false;
    }
    const bool wide = bytes[0] & 0x01;
    if (wide && length < 3) {
        return false;
    }
    *bpm = wide ? bytes[1] | (bytes[2] << 8) : bytes[1];
    return true;
}

bool ecg_parse_shelly(const uint8_t *bytes, size_t length, uint8_t *packet_id, uint8_t *presses)
{
    // Shelly BLU Button1 broadcasts unencrypted BTHome v2 service data.
    if (length == 0 || (bytes[0] & 0xe1) != 0x40) {
        return false;
    }
    bool has_id = false;
    for (size_t i = 1; i + 1 < length; i += 2) {
        switch (bytes[i]) {
        case 0x00:
            *packet_id = bytes[i + 1];
            has_id = true;
            break;
        case 0x01: // Battery percentage.
            break;
        case 0x3a:
            *presses = bytes[i + 1];
            return has_id && *presses >= 1 && *presses <= 3;
        default:
            return false;
        }
    }
    return false;
}

void ecg_window_reset(ecg_window_t *window)
{
    window->next = 0;
    window->count = 0;
    window->last_timestamp_ns = 0;
    window->baseline_uv = 0.0f;
}

static void append(ecg_window_t *window, int32_t point)
{
    window->microvolts[window->next] = point;
    window->next = (window->next + 1) % ECG_HISTORY_POINTS;
    if (window->count < ECG_HISTORY_POINTS) {
        ++window->count;
    }
}

void ecg_window_push(ecg_window_t *window, const ecg_frame_t *frame)
{
    if (window->count != 0 && frame->timestamp_ns < window->last_timestamp_ns) {
        ecg_window_reset(window);
    }
    if (window->count != 0) {
        const uint64_t elapsed = frame->timestamp_ns - window->last_timestamp_ns;
        if (elapsed == 0) {
            return;
        }
        // Timestamps refer to the last sample in each frame.
        uint64_t periods = elapsed / ECG_PERIOD_NS;
        periods += elapsed % ECG_PERIOD_NS >= ECG_PERIOD_NS / 2;
        if (periods >= ECG_HISTORY_POINTS) {
            ecg_window_reset(window);
        } else {
            for (size_t i = frame->count; i < periods; ++i) {
                append(window, ECG_NO_POINT);
            }
        }
    }
    if (window->count == 0 && frame->count != 0) {
        window->baseline_uv = (float)frame->microvolts[0];
    }
    for (size_t i = 0; i < frame->count; ++i) {
        const float centered_uv = (float)frame->microvolts[i] - window->baseline_uv;
        append(window, (int32_t)centered_uv);
        window->baseline_uv += centered_uv * BASELINE_ALPHA;
    }
    window->last_timestamp_ns = frame->timestamp_ns;
}

void ecg_window_copy(const ecg_window_t *window, int32_t *points, int sample_offset)
{
    // Sample indices here are chronological, with zero at the oldest buffered sample.
    const int64_t end = (int64_t)window->count + sample_offset;
    const int64_t start = end - ECG_WINDOW_POINTS;
    const int64_t available_start = start > 0 ? start : 0;
    const int64_t available_end = end < (int64_t)window->count ? end : (int64_t)window->count;
    const size_t count = available_end > available_start ? (size_t)(available_end - available_start) : 0;
    const size_t leading = count ? (size_t)(available_start - start) : ECG_WINDOW_POINTS;
    for (size_t i = 0; i < leading; ++i) {
        points[i] = ECG_NO_POINT;
    }
    if (count) {
        const size_t first_sample = (window->next + ECG_HISTORY_POINTS - window->count + (size_t)available_start)
                                  % ECG_HISTORY_POINTS;
        const size_t remaining = ECG_HISTORY_POINTS - first_sample;
        const size_t first_chunk = count < remaining ? count : remaining;
        memcpy(points + leading, window->microvolts + first_sample, first_chunk * sizeof(*points));
        memcpy(points + leading + first_chunk, window->microvolts, (count - first_chunk) * sizeof(*points));
    }
    for (size_t i = leading + count; i < ECG_WINDOW_POINTS; ++i) {
        points[i] = ECG_NO_POINT;
    }
}
