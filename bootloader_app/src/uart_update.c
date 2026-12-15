#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/crc.h>

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>

#include "flash_update.h"
#include "firmware_metadata.h"
#include "uart_update.h"

#define UART_DEVICE_NODE DT_CHOSEN(zephyr_console)

#define APP_START_ADDR  0x10008000U
#define APP_END_ADDR    0x1003A000U
#define APP_MAX_SIZE    (APP_END_ADDR - APP_START_ADDR)

#define RX_BUFFER_SIZE       64U
#define BLOCK_SIZE           256U
#define COMMAND_TIMEOUT_MS   1000U
#define PACKET_TIMEOUT_MS    2000U

#define PACKET_HEADER_SIZE   4U
#define PACKET_CRC_SIZE      4U
#define MAX_PACKET_SIZE      (PACKET_HEADER_SIZE + BLOCK_SIZE + PACKET_CRC_SIZE)

static const struct device *uart_dev =
    DEVICE_DT_GET(UART_DEVICE_NODE);

typedef enum
{
    UPDATE_IDLE,
    UPDATE_RECEIVING,
    UPDATE_COMPLETE,
    UPDATE_ERROR

} update_state_t;

typedef struct
{
    uint32_t firmware_size;
    uint32_t firmware_crc;

    uint32_t received_size;
    uint32_t running_crc;

    uint16_t expected_sequence;

    update_state_t state;

} firmware_info_t;

static firmware_info_t firmware_info;

static uint8_t packet_buffer[MAX_PACKET_SIZE];


/* ---------------------------------------------------------
 * UART transmission
 * --------------------------------------------------------- */

static void uart_send_string(const char *str)
{
    while (*str)
    {
        uart_poll_out(uart_dev, *str++);
    }
}


/* ---------------------------------------------------------
 * UART receive with timeout
 * --------------------------------------------------------- */

static bool uart_receive_exact(uint8_t *buffer,
                               size_t length,
                               uint32_t timeout_ms)
{
    size_t received = 0;

    int64_t last_rx_time = k_uptime_get();

    while (received < length)
    {
        unsigned char byte;

        if (uart_poll_in(uart_dev, &byte) == 0)
        {
            buffer[received++] = byte;

            last_rx_time = k_uptime_get();
        }

        if ((k_uptime_get() - last_rx_time) > timeout_ms)
        {
            return false;
        }
    }

    return true;
}


/* ---------------------------------------------------------
 * Read little-endian values
 * --------------------------------------------------------- */

static uint16_t read_u16_le(const uint8_t *data)
{
    return (uint16_t)data[0] |
           ((uint16_t)data[1] << 8);
}

static uint32_t read_u32_le(const uint8_t *data)
{
    return (uint32_t)data[0] |
           ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) |
           ((uint32_t)data[3] << 24);
}


/* ---------------------------------------------------------
 * Reset update state
 * --------------------------------------------------------- */

static void reset_update_state(void)
{
    memset(&firmware_info, 0, sizeof(firmware_info));

    firmware_info.state = UPDATE_IDLE;
}


/* ---------------------------------------------------------
 * START command
 * --------------------------------------------------------- */

static void process_start_command(const char *command)
{
    uint32_t size = 0;
    uint32_t crc = 0;
    char extra;

    int parsed = sscanf(
        command,
        "START %" SCNu32 " %" SCNx32 " %c",
        &size,
        &crc,
        &extra
    );

    if (parsed != 2)
    {
        uart_send_string("ERROR INVALID_HEADER\r\n");
        return;
    }

    if ((size == 0U) || (size > APP_MAX_SIZE))
    {
        uart_send_string("ERROR INVALID_SIZE\r\n");
        return;
    }

    /*
     * Only accept START when idle.
     *
     * After a failed or interrupted transfer,
     * reset the MCU before starting again.
     */
    if (firmware_info.state != UPDATE_IDLE)
    {
        uart_send_string("ERROR RESET_REQUIRED\r\n");
        return;
    }

    if (!flash_update_init() ||
        !firmware_metadata_init())
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR FLASH_INIT\r\n");
        return;
    }

    /*
     * Invalidate the previous firmware BEFORE
     * erasing the application.
     */
    if (!firmware_metadata_invalidate())
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR METADATA_INVALIDATE\r\n");
        return;
    }

    /*
     * Erase application flash.
     *
     * The bootloader and storage partitions
     * must remain untouched.
     */
    if (!flash_update_erase())
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR FLASH_ERASE\r\n");
        return;
    }

    reset_update_state();

    firmware_info.firmware_size = size;
    firmware_info.firmware_crc = crc;

    firmware_info.received_size = 0U;
    firmware_info.running_crc = 0U;
    firmware_info.expected_sequence = 0U;

    firmware_info.state = UPDATE_RECEIVING;

    uart_send_string("START_OK\r\n");
}


/* ---------------------------------------------------------
 * DATA command
 *
 * Packet:
 *   Sequence       2 bytes
 *   Length         2 bytes
 *   Payload        N bytes
 *   CRC32          4 bytes
 * --------------------------------------------------------- */

static void process_data_command(void)
{
    uint16_t sequence;
    uint16_t payload_length;

    uint32_t received_crc;
    uint32_t calculated_crc;

    if (firmware_info.state != UPDATE_RECEIVING)
    {
        uart_send_string("ERROR NOT_READY\r\n");
        return;
    }

    uart_send_string("DATA_READY\r\n");

    /*
     * Receive packet header.
     */
    if (!uart_receive_exact(
            packet_buffer,
            PACKET_HEADER_SIZE,
            PACKET_TIMEOUT_MS))
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR PACKET_TIMEOUT\r\n");
        return;
    }

    sequence = read_u16_le(&packet_buffer[0]);

    payload_length = read_u16_le(&packet_buffer[2]);

    if ((payload_length == 0U) ||
        (payload_length > BLOCK_SIZE))
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR BLOCK_SIZE\r\n");
        return;
    }

    /*
     * Receive payload and packet CRC.
     */
    if (!uart_receive_exact(
            &packet_buffer[PACKET_HEADER_SIZE],
            payload_length + PACKET_CRC_SIZE,
            PACKET_TIMEOUT_MS))
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR PACKET_TIMEOUT\r\n");
        return;
    }

    received_crc = read_u32_le(
        &packet_buffer[
            PACKET_HEADER_SIZE + payload_length
        ]
    );

    calculated_crc = crc32_ieee(
        packet_buffer,
        PACKET_HEADER_SIZE + payload_length
    );

    if (received_crc != calculated_crc)
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR BLOCK_CRC\r\n");
        return;
    }

    /*
     * Strict sequential transfer.
     *
     * No retries during this first
     * flash-programming implementation.
     */
    if (sequence != firmware_info.expected_sequence)
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR SEQUENCE\r\n");
        return;
    }

    if (payload_length >
        firmware_info.firmware_size -
        firmware_info.received_size)
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR SIZE_OVERFLOW\r\n");
        return;
    }

    /*
     * Every non-final block must contain
     * exactly 256 bytes.
     */
    if ((firmware_info.received_size + payload_length <
         firmware_info.firmware_size) &&
        (payload_length != BLOCK_SIZE))
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR BLOCK_LENGTH\r\n");
        return;
    }

    /*
     * Program the block into application flash.
     *
     * The function verifies the written bytes
     * before returning success.
     */
    if (!flash_update_write_verify(
            firmware_info.received_size,
            &packet_buffer[PACKET_HEADER_SIZE],
            payload_length))
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR FLASH_WRITE\r\n");
        return;
    }

    /*
     * Update the running CRC only after
     * successful flash programming.
     */
    firmware_info.running_crc =
        crc32_ieee_update(
            firmware_info.running_crc,
            &packet_buffer[PACKET_HEADER_SIZE],
            payload_length
        );

    firmware_info.received_size += payload_length;

    firmware_info.expected_sequence++;

    /*
     * DATA_OK now means:
     *
     * Packet CRC passed.
     * Flash write succeeded.
     * Flash readback matched.
     */
    uart_send_string("DATA_OK\r\n");
}


/* ---------------------------------------------------------
 * FINISH command
 * --------------------------------------------------------- */

static void process_finish_command(void)
{
    if (firmware_info.state != UPDATE_RECEIVING)
    {
        uart_send_string("ERROR NOT_READY\r\n");
        return;
    }

    if (firmware_info.received_size !=
        firmware_info.firmware_size)
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR INCOMPLETE\r\n");
        return;
    }

    /*
     * Verify the CRC calculated during UART
     * reception.
     */
    if (firmware_info.running_crc !=
        firmware_info.firmware_crc)
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR TRANSFER_CRC\r\n");
        return;
    }

    /*
     * Independently verify the actual
     * application bytes stored in flash.
     */
    if (!flash_update_verify_crc(
            firmware_info.firmware_size,
            firmware_info.firmware_crc))
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR FLASH_CRC\r\n");
        return;
    }

    /*
     * Check the newly programmed vector table.
     *
     * These are basic plausibility checks.
     */
    uint32_t app_sp =
        *(volatile uint32_t *)APP_START_ADDR;

    uint32_t app_reset =
        *(volatile uint32_t *)(APP_START_ADDR + 4U);

    bool stack_valid =
        (app_sp >= 0x20000000U) &&
        (app_sp <= 0x20014000U) &&
        ((app_sp & 0x7U) == 0U);

    bool reset_valid =
        ((app_reset & 1U) != 0U) &&
        ((app_reset & ~1U) >= APP_START_ADDR) &&
        ((app_reset & ~1U) <
         APP_START_ADDR + firmware_info.firmware_size);

    if (!stack_valid || !reset_valid)
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR APP_VECTOR\r\n");
        return;
    }

    /*
     * Commit valid metadata only after
     * every verification has passed.
     */
    if (!firmware_metadata_commit(
            firmware_info.firmware_size,
            firmware_info.firmware_crc))
    {
        firmware_info.state = UPDATE_ERROR;
        uart_send_string("ERROR METADATA_COMMIT\r\n");
        return;
    }

    firmware_info.state = UPDATE_COMPLETE;

    uart_send_string("TRANSFER_SUCCESS\r\n");
}


/* ---------------------------------------------------------
 * Command processing
 * --------------------------------------------------------- */

static void process_command(const char *command)
{
    if (strcmp(command, "HELLO") == 0)
    {
        uart_send_string("READY\r\n");
    }
    else if (strncmp(command, "START", 5) == 0 &&
             (command[5] == '\0' || command[5] == ' '))
    {
        process_start_command(command);
    }
    else if (strcmp(command, "DATA") == 0)
    {
        process_data_command();
    }
    else if (strcmp(command, "FINISH") == 0)
    {
        process_finish_command();
    }
    else if (strcmp(command, "ABORT") == 0)
    {
        if (firmware_info.state == UPDATE_IDLE)
        {
            uart_send_string("ABORT_OK\r\n");
        }
        else
        {
            firmware_info.state = UPDATE_ERROR;
            uart_send_string("ABORTED RESET_REQUIRED\r\n");
        }
    }
    else
    {
        uart_send_string("UNKNOWN COMMAND\r\n");
    }
}


/* ---------------------------------------------------------
 * Firmware update mode
 * --------------------------------------------------------- */

void uart_update_mode(void)
{
    char rx_buffer[RX_BUFFER_SIZE];

    size_t rx_index = 0;

    int64_t last_rx_time = 0;

    if (!device_is_ready(uart_dev))
    {
        printk("UART device not ready\r\n");
        return;
    }

    reset_update_state();

    uart_send_string("\r\nFirmware Update Mode\r\n");
    uart_send_string("Send HELLO or START command\r\n");

    while (1)
    {
        unsigned char received;

        while (uart_poll_in(uart_dev, &received) == 0)
        {
            last_rx_time = k_uptime_get();

            if ((received == '\r') ||
                (received == '\n'))
            {
                if (rx_index > 0)
                {
                    rx_buffer[rx_index] = '\0';

                    process_command(rx_buffer);

                    rx_index = 0;
                }
            }
            else if (rx_index <
                     sizeof(rx_buffer) - 1U)
            {
                rx_buffer[rx_index++] = received;
            }
            else
            {
                rx_index = 0;

                uart_send_string(
                    "ERROR COMMAND_TOO_LONG\r\n");
            }
        }

        if ((rx_index > 0U) &&
            ((k_uptime_get() - last_rx_time) >
             COMMAND_TIMEOUT_MS))
        {
            rx_index = 0;

            uart_send_string(
                "ERROR COMMAND_TIMEOUT\r\n");
        }

        k_yield();
    }
}