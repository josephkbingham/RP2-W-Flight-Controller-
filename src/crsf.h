#ifndef CRSF_H
#define CRSF_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CRSF_MAX_FRAME_SIZE 64u
#define CRSF_CHANNEL_COUNT 16u
#define CRSF_RC_PAYLOAD_SIZE 22u

#define CRSF_ADDRESS_FLIGHT_CONTROLLER 0xC8u
#define CRSF_FRAME_TYPE_LINK_STATISTICS 0x14u
#define CRSF_FRAME_TYPE_RC_CHANNELS_PACKED 0x16u

typedef struct {
    uint8_t address;
    uint8_t type;
    uint8_t payload[CRSF_MAX_FRAME_SIZE - 4u];
    size_t payload_length;
} crsf_frame_t;

typedef struct {
    uint8_t bytes[CRSF_MAX_FRAME_SIZE];
    size_t received;
    size_t expected;
    uint32_t valid_frames;
    uint32_t crc_errors;
    uint32_t length_errors;
} crsf_parser_t;

typedef struct {
    uint16_t raw[CRSF_CHANNEL_COUNT];
    uint16_t microseconds[CRSF_CHANNEL_COUNT];
} crsf_channels_t;

typedef struct {
    uint8_t uplink_rssi_1;
    uint8_t uplink_rssi_2;
    uint8_t uplink_link_quality;
    int8_t uplink_snr;
    uint8_t active_antenna;
    uint8_t rf_mode;
    uint8_t uplink_tx_power;
    uint8_t downlink_rssi;
    uint8_t downlink_link_quality;
    int8_t downlink_snr;
} crsf_link_statistics_t;

void crsf_parser_init(crsf_parser_t *parser);
void crsf_parser_reset(crsf_parser_t *parser);

// Feed one byte. Returns true only when a complete, CRC-valid frame is copied
// to out_frame.
bool crsf_parser_push(crsf_parser_t *parser, uint8_t byte, crsf_frame_t *out_frame);

bool crsf_decode_channels(const crsf_frame_t *frame, crsf_channels_t *channels);
bool crsf_decode_link_statistics(const crsf_frame_t *frame,
                                 crsf_link_statistics_t *statistics);

uint8_t crsf_crc8(const uint8_t *data, size_t length);
uint16_t crsf_channel_raw_to_us(uint16_t raw);

#endif

