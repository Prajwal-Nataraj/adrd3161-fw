#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/devicetree.h>
#include <zephyr/sys/printk.h>

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>

#include "uart_update.h"

/* UART configuration */
#define UART_DEVICE_NODE DT_CHOSEN(zephyr_console)

/* Application flash region */
#define APP_START_ADDR  0x10008000U
#define APP_END_ADDR    0x1003C000U
#define APP_MAX_SIZE    (APP_END_ADDR - APP_START_ADDR)

/* Command configuration */
#define RX_BUFFER_SIZE      64
#define COMMAND_TIMEOUT_MS  1000

static const struct device *uart_dev =
    DEVICE_DT_GET(UART_DEVICE_NODE);

typedef struct
{
    uint32_t firmware_size;
    uint32_t firmware_crc;
    bool valid;

} firmware_info_t;

static firmware_info_t firmware_info = {0};


/* Send string through UART */
static void uart_send_string(const char *str)
{
    while (*str)
    {
        uart_poll_out(uart_dev, *str++);
    }
}


/* Process firmware START command */
static void process_start_command(const char *command)
{
    uint32_t size = 0;
    uint32_t crc = 0;
    char extra;

    int parsed = sscanf(command,
                        "START %" SCNu32 " %" SCNx32 " %c",
                        &size,
                        &crc,
                        &extra);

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

    firmware_info.firmware_size = size;
    firmware_info.firmware_crc = crc;
    firmware_info.valid = true;

    uart_send_string("START_OK\r\n");

    printk("Firmware Size: %" PRIu32 " bytes\r\n",
           firmware_info.firmware_size);

    printk("Firmware CRC32: 0x%08" PRIX32 "\r\n",
           firmware_info.firmware_crc);
}


/* Process received command */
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
    else
    {
        uart_send_string("UNKNOWN COMMAND\r\n");
    }
}


/* Firmware update mode */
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

    uart_send_string("\r\nFirmware Update Mode\r\n");
    uart_send_string("Send HELLO or START command\r\n");

    while (1)
    {
        unsigned char received;

        /* Drain all available UART characters */
        while (uart_poll_in(uart_dev, &received) == 0)
        {
            last_rx_time = k_uptime_get();

            if ((received == '\r') || (received == '\n'))
            {
                if (rx_index > 0)
                {
                    rx_buffer[rx_index] = '\0';

                    process_command(rx_buffer);

                    rx_index = 0;
                }
            }
            else if (rx_index < sizeof(rx_buffer) - 1)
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

        /* Discard incomplete commands after timeout */
        if ((rx_index > 0) &&
            ((k_uptime_get() - last_rx_time) >
             COMMAND_TIMEOUT_MS))
        {
            rx_index = 0;

            uart_send_string("ERROR COMMAND_TIMEOUT\r\n");
        }

        k_yield();
    }
}