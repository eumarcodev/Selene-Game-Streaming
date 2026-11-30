#include <stdint.h>

#include "unity.h"
#include "stream/video/network_metrics.h"

void setUp(void) {
}

void tearDown(void) {
}

void test_arrival_jitter_tracks_rtp_timing_variation(void) {
    video_network_metrics_t metrics;
    video_network_metrics_reset(&metrics);

    TEST_ASSERT_TRUE(video_network_metrics_update(&metrics, 1000000, 90000) == 0.0);
    TEST_ASSERT_TRUE(video_network_metrics_update(&metrics, 1020000, 91800) == 0.0);
    double jitter_us = video_network_metrics_update(&metrics, 1045000, 93600);
    TEST_ASSERT_TRUE(jitter_us > 312.49 && jitter_us < 312.51);
}

void test_arrival_jitter_handles_rtp_timestamp_wraparound(void) {
    video_network_metrics_t metrics;
    video_network_metrics_reset(&metrics);
    uint32_t first_timestamp = UINT32_MAX - 899;

    video_network_metrics_update(&metrics, 1000000, first_timestamp);
    TEST_ASSERT_TRUE(video_network_metrics_update(&metrics, 1010000, first_timestamp + 900) == 0.0);
}

void test_arrival_jitter_resets_after_long_gap(void) {
    video_network_metrics_t metrics;
    video_network_metrics_reset(&metrics);

    video_network_metrics_update(&metrics, 1000000, 90000);
    video_network_metrics_update(&metrics, 1020000, 91800);
    video_network_metrics_update(&metrics, 1045000, 93600);
    TEST_ASSERT_TRUE(video_network_metrics_update(&metrics, 11045001, 993600) == 0.0);
}

void test_video_bitrate_uses_elapsed_window(void) {
    TEST_ASSERT_EQUAL_UINT32(8000, video_network_bitrate_kbps(1000000, 1000));
    TEST_ASSERT_EQUAL_UINT32(0, video_network_bitrate_kbps(1000000, 0));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, video_network_bitrate_kbps(UINT64_MAX, 1));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_arrival_jitter_tracks_rtp_timing_variation);
    RUN_TEST(test_arrival_jitter_handles_rtp_timestamp_wraparound);
    RUN_TEST(test_arrival_jitter_resets_after_long_gap);
    RUN_TEST(test_video_bitrate_uses_elapsed_window);
    return UNITY_END();
}
