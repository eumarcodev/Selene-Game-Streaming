#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct video_network_metrics_t {
    uint64_t previous_receive_time_us;
    uint32_t previous_rtp_timestamp;
    double jitter_us;
    bool has_previous_frame;
} video_network_metrics_t;

void video_network_metrics_reset(video_network_metrics_t *metrics);

double video_network_metrics_update(video_network_metrics_t *metrics, uint64_t receive_time_us,
                                   uint32_t rtp_timestamp);

uint32_t video_network_bitrate_kbps(uint64_t bytes_received, uint64_t elapsed_ms);
