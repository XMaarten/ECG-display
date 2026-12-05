#include "ecg_data.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define PERIOD_NS (UINT64_C(1000000000) / ECG_HZ)

static void test_pmd(void)
{
    uint8_t bytes[] = {
        0x00, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00,
        0x01, 0x00, 0x00, 0xff, 0xff, 0xff, 0x00, 0x00, 0x80, 0xff, 0xff, 0x7f,
    };
    ecg_frame_t frame;
    assert(ecg_parse_frame(bytes, sizeof(bytes), &frame));
    assert(frame.timestamp_ns == UINT64_C(0x1122334455667788));
    assert(frame.count == 4);
    assert(frame.microvolts[0] == 1);
    assert(frame.microvolts[1] == -1);
    assert(frame.microvolts[2] == -8388608);
    assert(frame.microvolts[3] == 8388607);

    assert(!ecg_parse_frame(bytes, 10, &frame));
    assert(!ecg_parse_frame(bytes, sizeof(bytes) - 1, &frame));
    bytes[9] = 0x80;
    assert(!ecg_parse_frame(bytes, sizeof(bytes), &frame));
    bytes[9] = 0;
    bytes[0] = 2;
    assert(!ecg_parse_frame(bytes, sizeof(bytes), &frame));

    uint8_t oversized[10 + (ECG_MAX_FRAME_POINTS + 1) * 3] = {0};
    assert(!ecg_parse_frame(oversized, sizeof(oversized), &frame));
    assert(ecg_parse_frame(oversized, sizeof(oversized) - 3, &frame));
    assert(frame.count == ECG_MAX_FRAME_POINTS);
}

static void test_heart_rate(void)
{
    const uint8_t short_hr[] = {0x16, 75, 0xc3, 0x02};
    const uint8_t wide_hr[] = {0x01, 0x02, 0x01};
    uint16_t bpm = 0;
    assert(ecg_parse_heart_rate(short_hr, sizeof(short_hr), &bpm) && bpm == 75);
    assert(ecg_parse_heart_rate(wide_hr, sizeof(wide_hr), &bpm) && bpm == 258);
    assert(!ecg_parse_heart_rate(wide_hr, 2, &bpm));
    assert(!ecg_parse_heart_rate(short_hr, 1, &bpm));
}

static void test_shelly(void)
{
    uint8_t bytes[] = {0x44, 0x00, 0x9a, 0x01, 98, 0x3a, 1};
    uint8_t packet = 0;
    uint8_t presses = 0;
    for (uint8_t expected = 1; expected <= 3; ++expected) {
        bytes[6] = expected;
        assert(ecg_parse_shelly(bytes, sizeof(bytes), &packet, &presses));
        assert(packet == 0x9a && presses == expected);
    }
    bytes[6] = 4;
    assert(!ecg_parse_shelly(bytes, sizeof(bytes), &packet, &presses));
    bytes[6] = 0;
    assert(!ecg_parse_shelly(bytes, sizeof(bytes), &packet, &presses));
    bytes[6] = 1;
    assert(!ecg_parse_shelly(bytes, sizeof(bytes) - 1, &packet, &presses));
    bytes[0] = 0x45;
    assert(!ecg_parse_shelly(bytes, sizeof(bytes), &packet, &presses));
    const uint8_t missing_packet_id[] = {0x44, 0x01, 98, 0x3a, 3};
    assert(!ecg_parse_shelly(missing_packet_id, sizeof(missing_packet_id), &packet, &presses));
}

static void test_window(void)
{
    ecg_window_t window;
    int32_t points[ECG_WINDOW_POINTS];
    const size_t last = ECG_WINDOW_POINTS - 1;
    ecg_window_reset(&window);
    ecg_window_copy(&window, points, 0);
    assert(points[0] == ECG_NO_POINT && points[last] == ECG_NO_POINT);

    ecg_frame_t frame = {.timestamp_ns = 2 * PERIOD_NS, .count = 2, .microvolts = {1, 2}};
    ecg_window_push(&window, &frame);
    ecg_window_push(&window, &frame); // A repeated frame adds no points.
    ecg_window_copy(&window, points, 0);
    assert(points[last - 2] == ECG_NO_POINT && points[last - 1] == 0 && points[last] == 1);

    frame.timestamp_ns += 4 * PERIOD_NS;
    frame.microvolts[0] = 5;
    frame.microvolts[1] = 6;
    ecg_window_push(&window, &frame);
    ecg_window_copy(&window, points, 0);
    assert(points[last - 4] == 1);
    assert(points[last - 3] == ECG_NO_POINT && points[last - 2] == ECG_NO_POINT);
    assert(points[last - 1] == 3 && points[last] == 4);

    int32_t history[ECG_HISTORY_POINTS + 23];
    frame.count = 1;
    for (size_t i = 0; i < sizeof(history) / sizeof(*history); ++i) {
        frame.timestamp_ns += PERIOD_NS;
        frame.microvolts[0] = (i * 197) % 511;
        const size_t index = window.next;
        ecg_window_push(&window, &frame);
        assert(window.next == (index + 1) % ECG_HISTORY_POINTS);
        history[i] = window.microvolts[index];
    }
    const size_t latest_start = (sizeof(history) / sizeof(*history)) - ECG_WINDOW_POINTS;
    ecg_window_copy(&window, points, 0);
    for (size_t i = 0; i < ECG_WINDOW_POINTS; ++i) {
        assert(points[i] == history[latest_start + i]);
    }
    ecg_window_copy(&window, points, -104);
    assert(memcmp(points, history + latest_start - 104, sizeof(points)) == 0);
    ecg_window_copy(&window, points, 5);
    assert(memcmp(points, history + latest_start + 5, (ECG_WINDOW_POINTS - 5) * sizeof(*points)) == 0);
    for (size_t i = ECG_WINDOW_POINTS - 5; i < ECG_WINDOW_POINTS; ++i) {
        assert(points[i] == ECG_NO_POINT);
    }
    ecg_window_copy(&window, points, -ECG_HISTORY_POINTS);
    assert(points[0] == ECG_NO_POINT && points[last] == ECG_NO_POINT);

    frame.timestamp_ns += ECG_HISTORY_POINTS * PERIOD_NS;
    ecg_window_push(&window, &frame);
    ecg_window_copy(&window, points, 0);
    assert(points[last - 1] == ECG_NO_POINT && points[last] == 0);

    frame.timestamp_ns = PERIOD_NS;
    frame.microvolts[0] = 19;
    ecg_window_push(&window, &frame);
    ecg_window_copy(&window, points, 0);
    assert(points[last - 1] == ECG_NO_POINT && points[last] == 0);
}

static void test_batched_playback(void)
{
    ecg_window_t window = {.next = 700, .count = 700, .last_timestamp_ns = 700 * PERIOD_NS};
    for (size_t i = 0; i < window.count; ++i) {
        window.microvolts[i] = (int32_t)i;
    }
    int32_t before[ECG_WINDOW_POINTS];
    int32_t after[ECG_WINDOW_POINTS];
    ecg_window_copy(&window, before, -104);

    // At the same playback time, a newly received Bluetooth batch adds no visible motion.
    ecg_frame_t frame = {.timestamp_ns = 773 * PERIOD_NS, .count = 73};
    ecg_window_push(&window, &frame);
    ecg_window_copy(&window, after, -177);
    assert(memcmp(before, after, sizeof(before)) == 0);

    // Advancing playback by five samples moves the plotted window by only five samples.
    ecg_window_copy(&window, after, -172);
    assert(memcmp(before + 5, after, (ECG_WINDOW_POINTS - 5) * sizeof(*after)) == 0);
    assert(after[ECG_WINDOW_POINTS - 1] == 600);
}

static void test_display_baseline(void)
{
    ecg_window_t window;
    ecg_window_reset(&window);
    ecg_frame_t frame = {.count = 1};
    for (int32_t i = 0; i < 6 * ECG_HZ; ++i) {
        const int32_t drift = i < 3 * ECG_HZ ? i : 6 * ECG_HZ - i;
        const bool peak = i % ECG_HZ == ECG_HZ / 2;
        const int32_t raw_uv = -1800 + 2 * drift + (peak ? 830 : 0);
        frame.timestamp_ns += PERIOD_NS;
        frame.microvolts[0] = raw_uv;
        ecg_window_push(&window, &frame);
        assert(frame.microvolts[0] == raw_uv);
        const int32_t centered = window.microvolts[(window.next + ECG_HISTORY_POINTS - 1) % ECG_HISTORY_POINTS];
        if (peak) {
            assert(centered > 700 && centered < 950);
        } else {
            assert(centered > -120 && centered < 120);
        }
    }
}

int main(void)
{
    test_pmd();
    test_heart_rate();
    test_shelly();
    test_window();
    test_batched_playback();
    test_display_baseline();
    puts("ECG, heart rate, Shelly, graph buffer, playback, and display baseline tests passed");
    return 0;
}
