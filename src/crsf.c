#include "crsf.h"

#include <string.h>

#define CRSF_MIN_LENGTH_FIELD 2u
#define CRSF_MAX_LENGTH_FIELD (CRSF_MAX_FRAME_SIZE - 2u)

uint8_t crsf_crc8(const uint8_t *data, size_t length) {
    uint8_t crc = 0u;

    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8u; ++bit) {
            crc = (crc & 0x80u) != 0u ? (uint8_t)((crc << 1u) ^ 0xD5u)
                                      : (uint8_t)(crc << 1u);
        }
    }
    return crc;
}

void crsf_parser_init(crsf_parser_t *parser) {
    memset(parser, 0, sizeof(*parser));
}

void crsf_parser_reset(crsf_parser_t *parser) {
    parser->received = 0u;
    parser->expected = 0u;
}

bool crsf_parser_push(crsf_parser_t *parser, uint8_t byte, crsf_frame_t *out_frame) {
    if (parser->received == 0u) {
        // Receiver-to-flight-controller frames use the FC destination address.
        if (byte != CRSF_ADDRESS_FLIGHT_CONTROLLER) {
            return false;
        }
        parser->bytes[parser->received++] = byte;
        return false;
    }

    if (parser->received == 1u) {
        if (byte < CRSF_MIN_LENGTH_FIELD || byte > CRSF_MAX_LENGTH_FIELD) {
            ++parser->length_errors;
            // This byte might itself be the start of the next frame.
            if (byte == CRSF_ADDRESS_FLIGHT_CONTROLLER) {
                parser->bytes[0] = byte;
                parser->received = 1u;
            } else {
                crsf_parser_reset(parser);
            }
            return false;
        }

        parser->bytes[parser->received++] = byte;
        parser->expected = (size_t)byte + 2u;
        return false;
    }

    if (parser->received >= CRSF_MAX_FRAME_SIZE) {
        ++parser->length_errors;
        crsf_parser_reset(parser);
        return false;
    }

    parser->bytes[parser->received++] = byte;
    if (parser->received < parser->expected) {
        return false;
    }

    const uint8_t length_field = parser->bytes[1];
    const uint8_t received_crc = parser->bytes[parser->expected - 1u];
    const uint8_t calculated_crc = crsf_crc8(&parser->bytes[2],
                                             (size_t)length_field - 1u);

    if (received_crc != calculated_crc) {
        ++parser->crc_errors;
        crsf_parser_reset(parser);
        return false;
    }

    out_frame->address = parser->bytes[0];
    out_frame->type = parser->bytes[2];
    out_frame->payload_length = (size_t)length_field - 2u;
    if (out_frame->payload_length > 0u) {
        memcpy(out_frame->payload, &parser->bytes[3], out_frame->payload_length);
    }

    ++parser->valid_frames;
    crsf_parser_reset(parser);
    return true;
}

uint16_t crsf_channel_raw_to_us(uint16_t raw) {
    // CRSF nominal endpoints are 172=988 us, 992=1500 us, 1811=2012 us.
    return (uint16_t)(880u + (((uint32_t)raw * 5u + 4u) / 8u));
}

bool crsf_decode_channels(const crsf_frame_t *frame, crsf_channels_t *channels) {
    if (frame->type != CRSF_FRAME_TYPE_RC_CHANNELS_PACKED ||
        frame->payload_length != CRSF_RC_PAYLOAD_SIZE) {
        return false;
    }

    for (size_t channel = 0u; channel < CRSF_CHANNEL_COUNT; ++channel) {
        const size_t bit_offset = channel * 11u;
        const size_t byte_offset = bit_offset / 8u;
        const unsigned shift = (unsigned)(bit_offset % 8u);

        uint32_t packed = frame->payload[byte_offset];
        if (byte_offset + 1u < frame->payload_length) {
            packed |= (uint32_t)frame->payload[byte_offset + 1u] << 8u;
        }
        if (byte_offset + 2u < frame->payload_length) {
            packed |= (uint32_t)frame->payload[byte_offset + 2u] << 16u;
        }

        channels->raw[channel] = (uint16_t)((packed >> shift) & 0x07FFu);
        channels->microseconds[channel] = crsf_channel_raw_to_us(channels->raw[channel]);
    }
    return true;
}

bool crsf_decode_link_statistics(const crsf_frame_t *frame,
                                 crsf_link_statistics_t *statistics) {
    if (frame->type != CRSF_FRAME_TYPE_LINK_STATISTICS ||
        frame->payload_length != 10u) {
        return false;
    }

    statistics->uplink_rssi_1 = frame->payload[0];
    statistics->uplink_rssi_2 = frame->payload[1];
    statistics->uplink_link_quality = frame->payload[2];
    statistics->uplink_snr = (int8_t)frame->payload[3];
    statistics->active_antenna = frame->payload[4];
    statistics->rf_mode = frame->payload[5];
    statistics->uplink_tx_power = frame->payload[6];
    statistics->downlink_rssi = frame->payload[7];
    statistics->downlink_link_quality = frame->payload[8];
    statistics->downlink_snr = (int8_t)frame->payload[9];
    return true;
}

