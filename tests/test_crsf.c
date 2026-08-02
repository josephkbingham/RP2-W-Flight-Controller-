#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "crsf.h"

static void pack_channels(const uint16_t channels[CRSF_CHANNEL_COUNT],
                          uint8_t payload[CRSF_RC_PAYLOAD_SIZE]) {
    memset(payload, 0, CRSF_RC_PAYLOAD_SIZE);
    for (size_t channel = 0u; channel < CRSF_CHANNEL_COUNT; ++channel) {
        const size_t bit_offset = channel * 11u;
        for (unsigned bit = 0u; bit < 11u; ++bit) {
            if ((channels[channel] & (1u << bit)) != 0u) {
                const size_t output_bit = bit_offset + bit;
                payload[output_bit / 8u] |= (uint8_t)(1u << (output_bit % 8u));
            }
        }
    }
}

int main(void) {
    const uint16_t expected[CRSF_CHANNEL_COUNT] = {
        172u, 992u, 1811u, 0u, 1u, 511u, 1023u, 2047u,
        173u, 991u, 1810u, 42u, 512u, 1200u, 1600u, 2000u,
    };

    uint8_t wire_frame[26] = {CRSF_ADDRESS_FLIGHT_CONTROLLER, 24u,
                              CRSF_FRAME_TYPE_RC_CHANNELS_PACKED};
    pack_channels(expected, &wire_frame[3]);
    wire_frame[25] = crsf_crc8(&wire_frame[2], 23u);

    crsf_parser_t parser;
    crsf_frame_t frame;
    crsf_channels_t decoded;
    crsf_parser_init(&parser);

    bool completed = false;
    for (size_t i = 0u; i < sizeof(wire_frame); ++i) {
        completed = crsf_parser_push(&parser, wire_frame[i], &frame);
    }
    assert(completed);
    assert(parser.valid_frames == 1u);
    assert(crsf_decode_channels(&frame, &decoded));

    for (size_t i = 0u; i < CRSF_CHANNEL_COUNT; ++i) {
        assert(decoded.raw[i] == expected[i]);
    }
    assert(decoded.microseconds[0] == 988u);
    assert(decoded.microseconds[1] == 1500u);
    assert(decoded.microseconds[2] == 2012u);

    wire_frame[10] ^= 0x01u;
    for (size_t i = 0u; i < sizeof(wire_frame); ++i) {
        completed = crsf_parser_push(&parser, wire_frame[i], &frame);
    }
    assert(!completed);
    assert(parser.crc_errors == 1u);

    puts("CRSF parser tests passed");
    return 0;
}

