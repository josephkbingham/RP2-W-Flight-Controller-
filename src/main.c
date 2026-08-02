#include <inttypes.h>
#include <stdio.h>

#include "hardware/irq.h"
#include "hardware/uart.h"
#include "pico/stdlib.h"

#include "crsf.h"

#define ELRS_UART uart1
#define ELRS_UART_IRQ UART1_IRQ
#define ELRS_BAUD_RATE 420000u
#define ELRS_TX_PIN 4u
#define ELRS_RX_PIN 5u

#define RX_RING_SIZE 1024u
#define RX_RING_MASK (RX_RING_SIZE - 1u)
#define CHANNEL_PRINT_INTERVAL_MS 200u
#define STATUS_PRINT_INTERVAL_MS 1000u
#define SIGNAL_TIMEOUT_MS 250u
#define PARTIAL_FRAME_TIMEOUT_US 3000u

static uint8_t rx_ring[RX_RING_SIZE];
static volatile uint32_t rx_head;
static volatile uint32_t rx_tail;
static volatile uint32_t rx_overflows;

static void elrs_uart_irq(void) {
    while (uart_is_readable(ELRS_UART)) {
        const uint8_t byte = uart_getc(ELRS_UART);
        const uint32_t next = (rx_head + 1u) & RX_RING_MASK;

        if (next == rx_tail) {
            ++rx_overflows;
        } else {
            rx_ring[rx_head] = byte;
            rx_head = next;
        }
    }
}

static bool rx_ring_pop(uint8_t *byte) {
    if (rx_tail == rx_head) {
        return false;
    }

    *byte = rx_ring[rx_tail];
    rx_tail = (rx_tail + 1u) & RX_RING_MASK;
    return true;
}

static void elrs_uart_init(void) {
    // Assign the pins before starting the UART so incoming bytes are not lost.
    gpio_set_function(ELRS_TX_PIN, UART_FUNCSEL_NUM(ELRS_UART, ELRS_TX_PIN));
    gpio_set_function(ELRS_RX_PIN, UART_FUNCSEL_NUM(ELRS_UART, ELRS_RX_PIN));

    uart_init(ELRS_UART, ELRS_BAUD_RATE);
    uart_set_format(ELRS_UART, 8u, 1u, UART_PARITY_NONE);
    uart_set_hw_flow(ELRS_UART, false, false);
    uart_set_fifo_enabled(ELRS_UART, true);

    irq_set_exclusive_handler(ELRS_UART_IRQ, elrs_uart_irq);
    irq_set_enabled(ELRS_UART_IRQ, true);
    uart_set_irq_enables(ELRS_UART, true, false);
}

static void print_channels(const crsf_channels_t *channels) {
    printf("CH(us):");
    for (size_t i = 0u; i < CRSF_CHANNEL_COUNT; ++i) {
        printf(" %u", channels->microseconds[i]);
    }
    putchar('\n');
}

int main(void) {
    stdio_init_all();
    elrs_uart_init();

    crsf_parser_t parser;
    crsf_frame_t frame;
    crsf_channels_t channels = {0};
    crsf_link_statistics_t link = {0};
    crsf_parser_init(&parser);

    bool have_channels = false;
    bool signal_lost_reported = false;
    uint32_t channel_frames_this_second = 0u;
    uint64_t last_rx_byte_us = 0u;
    uint64_t last_channel_us = 0u;
    uint64_t next_channel_print_us = time_us_64();
    uint64_t next_status_print_us = time_us_64() + 1000000u;

    printf("\nPico 2 W ELRS/CRSF reader\n");
    printf("UART0 debug: GP0 TX, GP1 RX, 115200 8N1\n");
    printf("UART1 ELRS:  GP4 TX, GP5 RX, %u 8N1\n", ELRS_BAUD_RATE);
    printf("Waiting for CRSF frames...\n");

    while (true) {
        uint8_t byte;
        while (rx_ring_pop(&byte)) {
            last_rx_byte_us = time_us_64();
            if (!crsf_parser_push(&parser, byte, &frame)) {
                continue;
            }

            if (crsf_decode_channels(&frame, &channels)) {
                have_channels = true;
                signal_lost_reported = false;
                last_channel_us = time_us_64();
                ++channel_frames_this_second;
            } else if (crsf_decode_link_statistics(&frame, &link)) {
                // Saved and reported once per second below.
            }
        }

        const uint64_t now = time_us_64();
        if (parser.received != 0u && last_rx_byte_us != 0u &&
            now - last_rx_byte_us > PARTIAL_FRAME_TIMEOUT_US) {
            crsf_parser_reset(&parser);
        }

        if (have_channels && now >= next_channel_print_us) {
            print_channels(&channels);
            next_channel_print_us = now + (uint64_t)CHANNEL_PRINT_INTERVAL_MS * 1000u;
        }

        if (have_channels && !signal_lost_reported &&
            now - last_channel_us > (uint64_t)SIGNAL_TIMEOUT_MS * 1000u) {
            printf("SIGNAL LOST: no RC channel frame for %u ms\n", SIGNAL_TIMEOUT_MS);
            signal_lost_reported = true;
        }

        if (now >= next_status_print_us) {
            printf("status: rc=%" PRIu32 "/s frames=%" PRIu32
                   " crc_err=%" PRIu32 " len_err=%" PRIu32
                   " ring_overflow=%" PRIu32
                   " LQ=%u RSSI1=-%u dBm RSSI2=-%u dBm SNR=%d dB\n",
                   channel_frames_this_second,
                   parser.valid_frames,
                   parser.crc_errors,
                   parser.length_errors,
                   rx_overflows,
                   link.uplink_link_quality,
                   link.uplink_rssi_1,
                   link.uplink_rssi_2,
                   link.uplink_snr);
            channel_frames_this_second = 0u;
            next_status_print_us = now + (uint64_t)STATUS_PRINT_INTERVAL_MS * 1000u;
        }

        tight_loop_contents();
    }
}

