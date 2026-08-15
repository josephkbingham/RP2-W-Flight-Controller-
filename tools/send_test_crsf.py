#!/usr/bin/env python3
"""Generate bounded CRSF test frames for a 3.3 V USB-to-UART adapter.

Disconnect the RP3 receiver TX wire before driving GP1 from an adapter. Connect
adapter TX to Pico GP1 and common ground only; never connect a 5 V UART signal.
The propeller, ESC, servos, and actuator power must remain disconnected.
"""

from __future__ import annotations

import argparse
import time
from collections.abc import Sequence


FC_ADDRESS = 0xC8
CHANNELS_PACKED = 0x16
LINK_STATISTICS = 0x14
CHANNEL_COUNT = 16


def crc8_dvb_s2(data: bytes) -> int:
    crc = 0
    for value in data:
        crc ^= value
        for _ in range(8):
            crc = ((crc << 1) ^ 0xD5) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def frame(frame_type: int, payload: bytes, corrupt: bool = False) -> bytes:
    body = bytes((frame_type,)) + payload
    checksum = crc8_dvb_s2(body) ^ (0x01 if corrupt else 0x00)
    return bytes((FC_ADDRESS, len(body) + 1)) + body + bytes((checksum,))


def pack_channels(channels: Sequence[int]) -> bytes:
    if len(channels) != CHANNEL_COUNT:
        raise ValueError("exactly 16 channel values are required")
    packed = bytearray(22)
    for channel_index, value in enumerate(channels):
        if not 0 <= value <= 0x7FF:
            raise ValueError(f"channel {channel_index + 1} is outside 0..2047")
        first_bit = channel_index * 11
        for bit in range(11):
            if value & (1 << bit):
                packed_bit = first_bit + bit
                packed[packed_bit // 8] |= 1 << (packed_bit % 8)
    return bytes(packed)


def parse_channels(text: str) -> list[int]:
    values = [int(value.strip(), 0) for value in text.split(",")]
    if len(values) != CHANNEL_COUNT:
        raise argparse.ArgumentTypeError("provide exactly 16 comma-separated CRSF ticks")
    return values


def main() -> int:
    parser = argparse.ArgumentParser(description="Send synthetic CRSF frames at 420000 8N1")
    parser.add_argument("--port", help="USB-UART port, for example COM7 or /dev/ttyUSB0")
    parser.add_argument("--kind", choices=("channels", "link"), default="channels")
    parser.add_argument(
        "--channels",
        type=parse_channels,
        default=[992] * CHANNEL_COUNT,
        help="16 comma-separated 11-bit CRSF ticks (default: all centered)",
    )
    parser.add_argument("--rate-hz", type=float, default=50.0)
    parser.add_argument("--count", type=int, default=100)
    parser.add_argument("--corrupt", action="store_true", help="flip one CRC bit")
    parser.add_argument("--dry-run", action="store_true", help="print one frame without serial I/O")
    args = parser.parse_args()

    if args.kind == "channels":
        output = frame(CHANNELS_PACKED, pack_channels(args.channels), args.corrupt)
    else:
        output = frame(
            LINK_STATISTICS,
            bytes((70, 72, 98, 0xF9, 1, 3, 4, 80, 90, 5)),
            args.corrupt,
        )

    print(output.hex(" "))
    if args.dry_run:
        return 0
    if not args.port:
        parser.error("--port is required unless --dry-run is used")
    if args.rate_hz <= 0.0 or args.rate_hz > 500.0:
        parser.error("--rate-hz must be within 0..500")
    if args.count <= 0:
        parser.error("--count must be positive")

    try:
        import serial  # type: ignore[import-not-found]
    except ImportError as error:
        raise SystemExit("pyserial is required: python -m pip install pyserial") from error

    period_s = 1.0 / args.rate_hz
    with serial.Serial(args.port, 420_000, bytesize=8, parity="N", stopbits=1, timeout=0) as uart:
        deadline = time.monotonic()
        for _ in range(args.count):
            uart.write(output)
            deadline += period_s
            remaining = deadline - time.monotonic()
            if remaining > 0.0:
                time.sleep(remaining)
    print(f"sent {args.count} frame(s) on {args.port}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
