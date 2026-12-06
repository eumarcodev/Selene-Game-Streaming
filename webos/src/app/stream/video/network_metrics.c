#include "network_metrics.h"

#include <string.h>

#define RTP_CLOCK_RATE 90000ULL
#define MAX_SAMPLE_GAP_US 10000000ULL

void video_network_metrics_reset(video_network_metrics_t *metrics) {
    memset(metrics, 0, sizeof(*metrics));
}

double video_network_metrics_update(video_network_metrics_t *metrics, uint64_t receive_time_us,
                                   uint32_t rtp_timestamp) {
    if (!metrics->has_previous_frame || receive_time_us < metrics->previous_receive_time_us) {
        metrics->has_previous_frame = true;
        metrics->previous_receive_time_us = receive_time_us;
        metrics->previous_rtp_timestamp = rtp_timestamp;
        metrics->jitter_us = 0.0;
        return metrics->jitter_us;
    }

    uint64_t arrival_delta_us = receive_time_us - metrics->previous_receive_time_us;
    uint32_t media_delta_ticks = rtp_timestamp - metrics->previous_rtp_timestamp;
    uint64_t media_delta_us = (uint64_t) media_delta_ticks * 1000000ULL / RTP_CLOCK_RATE;
    if (arrival_delta_us > MAX_SAMPLE_GAP_US || media_delta_us > MAX_SAMPLE_GAP_US) {
        metrics->jitter_us = 0.0;
    } else {
        int64_t variation_us = (int64_t) arrival_delta_us - (int64_t) media_delta_us;
        double difference_us = (double) (variation_us < 0 ? -variation_us : variation_us);
        metrics->jitter_us += (difference_us - metrics->jitter_us) / 16.0;
    }

    metrics->previous_receive_time_us = receive_time_us;
    metrics->previous_rtp_timestamp = rtp_timestamp;
    return metrics->jitter_us;
}

uint32_t video_network_bitrate_kbps(uint64_t bytes_received, uint64_t elapsed_ms) {
    if (elapsed_ms == 0) {
        return 0;
    }
    uint64_t bits = bytes_received > UINT64_MAX / 8 ? UINT64_MAX : bytes_received * 8;
    uint64_t bitrate_kbps = bits / elapsed_ms;
    return bitrate_kbps > UINT32_MAX ? UINT32_MAX : (uint32_t) bitrate_kbps;
}
