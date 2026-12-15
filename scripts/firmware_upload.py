import argparse
import struct
import time
import zlib
from pathlib import Path

import serial


BLOCK_SIZE = 256
APP_MAX_SIZE = 0x32000
MAX_RETRIES = 1


def read_response(ser, timeout=30.0):
    deadline = time.monotonic() + timeout

    protocol_responses = {
        "READY",
        "START_OK",
        "DATA_READY",
        "DATA_OK",
        "TRANSFER_SUCCESS",
        "ABORT_OK",
    }

    while time.monotonic() < deadline:

        response = ser.readline().decode(
            "ascii",
            errors="replace"
        ).strip()

        if not response:
            continue

        print("MCU:", response)

        # Bootloader error responses must be handled.
        if response.startswith("ERROR ") or response.startswith("ABORTED"):
            return response

        # Return only recognized protocol responses.
        if response in protocol_responses:
            return response

        # Everything else is diagnostic output.
        # Keep reading until a protocol response arrives.

    raise TimeoutError(
        "Timeout waiting for bootloader response"
    )


def send_command(ser, command, expected, timeout=30.0):

    # CR-only termination is important.
    # CR-LF previously caused binary packet misalignment.
    ser.write((command + "\r").encode("ascii"))
    ser.flush()

    response = read_response(ser, timeout=timeout)

    if response != expected:
        raise RuntimeError(
            f"Expected {expected!r}, received {response!r}"
        )


def upload_firmware(port, baudrate, firmware_path):
    firmware = Path(firmware_path).read_bytes()

    firmware_size = len(firmware)
    firmware_crc = zlib.crc32(firmware) & 0xFFFFFFFF

    if not 0 < firmware_size <= APP_MAX_SIZE:
        raise ValueError(
            f"Invalid firmware size: {firmware_size}"
        )

    print(f"Firmware size : {firmware_size} bytes")
    print(f"Firmware CRC32: 0x{firmware_crc:08X}")

    with serial.Serial(
        port,
        baudrate,
        timeout=0.2,
        write_timeout=3
    ) as ser:

        # Allow the connection to settle.
        time.sleep(0.5)

        # Discard startup messages.
        ser.reset_input_buffer()

        send_command(ser, "HELLO", "READY")

        send_command(
            ser,
            f"START {firmware_size} {firmware_crc:08X}",
            "START_OK"
        )

        sequence = 0
        offset = 0

        while offset < firmware_size:
            payload = firmware[
                offset:offset + BLOCK_SIZE
            ]

            header = struct.pack(
                "<HH",
                sequence,
                len(payload)
            )

            packet_without_crc = header + payload

            block_crc = zlib.crc32(
                packet_without_crc
            ) & 0xFFFFFFFF

            packet = (
                packet_without_crc +
                struct.pack("<I", block_crc)
            )

            for attempt in range(MAX_RETRIES):
                try:
                    send_command(
                        ser,
                        "DATA",
                        "DATA_READY"
                    )

                    # Debug Start
                    time.sleep(0.05)
                    # Debug End

                    ser.write(packet)
                    ser.flush()

                    response = read_response(ser)

                    if response == "DATA_OK":
                        break

                    raise RuntimeError(response)

                except (TimeoutError, RuntimeError):
                    if attempt == MAX_RETRIES - 1:
                        raise

                    print(
                        f"Retrying block {sequence}, "
                        f"attempt {attempt + 2}"
                    )

                    time.sleep(0.2)

            offset += len(payload)
            sequence += 1

            progress = offset * 100 / firmware_size

            print(f"\rTransferred: {offset}/{firmware_size} " f"({progress:.1f}%)",
                end="", flush=True
            )

        print()

        send_command(
            ser,
            "FINISH",
            "TRANSFER_SUCCESS",
            timeout=60.0
        )

        print("Firmware transfer verified successfully.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="ADRD3161 UART firmware transfer test"
    )

    parser.add_argument(
        "--port",
        required=True,
        help="COM port, e.g. COM5"
    )

    parser.add_argument(
        "--baud",
        type=int,
        default=115200
    )

    parser.add_argument(
        "--file",
        required=True,
        help="Application zephyr.bin file"
    )

    args = parser.parse_args()

    upload_firmware(
        args.port,
        args.baud,
        args.file
    )