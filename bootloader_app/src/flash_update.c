#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/crc.h>

#include <stdint.h>
#include <stdbool.h>

#include "flash_update.h"

/*
 * Application partition defined in:
 * bootloader_app/app.overlay
 */
#define APP_PARTITION_ID FIXED_PARTITION_ID(program_partition)

/*
 * Expected flash layout.
 */
#define FLASH_BASE_ADDR       0x10000000U
#define APP_START_ADDR        0x10008000U
#define APP_END_ADDR          0x1003A000U
#define APP_PARTITION_OFFSET  (APP_START_ADDR - FLASH_BASE_ADDR)
#define APP_PARTITION_SIZE    (APP_END_ADDR - APP_START_ADDR)

static const struct flash_area *app_area = NULL;

static bool flash_initialized = false;


/*
 * Initialize application flash partition.
 *
 * No flash erase or write operations.
 */
bool flash_update_init(void)
{
    int ret;

    if (flash_initialized)
    {
        return true;
    }

    ret = flash_area_open(APP_PARTITION_ID, &app_area);

    if (ret != 0)
    {
        printk("FLASH: Failed to open application partition (%d)\r\n",
               ret);
        return false;
    }

    if (!flash_area_device_is_ready(app_area))
    {
        printk("FLASH: Device not ready\r\n");

        flash_area_close(app_area);
        app_area = NULL;

        return false;
    }

    /*
     * Ensure the partition matches our memory map.
     */
    if ((app_area->fa_off != APP_PARTITION_OFFSET) ||
        (app_area->fa_size != APP_PARTITION_SIZE))
    {
        printk("FLASH: Partition mismatch!\r\n");

        printk("FLASH: Offset = 0x%08X\r\n",
               (unsigned int)app_area->fa_off);

        printk("FLASH: Size = %u\r\n",
               (unsigned int)app_area->fa_size);

        flash_area_close(app_area);
        app_area = NULL;

        return false;
    }

    flash_initialized = true;

    printk("FLASH: Application partition initialized\r\n");

    return true;
}


/*
 * Display application flash information.
 *
 * Reads only the first 16 bytes.
 */
void flash_update_print_info(void)
{
    uint8_t buffer[16];

    int ret;

    if (!flash_initialized)
    {
        printk("FLASH: Not initialized\r\n");
        return;
    }

    printk("\r\n=== Application Flash Information ===\r\n");

    printk("Flash Base     : 0x%08X\r\n",
           FLASH_BASE_ADDR);

    printk("Partition Start: 0x%08X\r\n",
           APP_START_ADDR);

    printk("Partition End  : 0x%08X\r\n",
           APP_END_ADDR);

    printk("Partition Size : %u bytes\r\n",
           (unsigned int)app_area->fa_size);

    printk("Write Alignment: %u bytes\r\n",
           (unsigned int)flash_area_align(app_area));

    /*
     * Read first 16 bytes of application flash.
     *
     * Offset 0 means the beginning of the
     * application partition, not flash base.
     */
    ret = flash_area_read(app_area, 0, buffer, sizeof(buffer));

    if (ret != 0)
    {
        printk("FLASH: Read failed (%d)\r\n", ret);
        return;
    }

    printk("First 16 bytes:\r\n");

    for (int i = 0; i < sizeof(buffer); i++)
    {
        printk("%02X ", buffer[i]);
    }

    printk("\r\n");
}

/*
 * Calculate CRC32 of application firmware stored in flash.
 *
 * Reads flash in 256-byte chunks.
 *
 * No flash erase or write operations.
 */
bool flash_update_calculate_crc(
    uint32_t firmware_size,
    uint32_t *calculated_crc)
{
    uint8_t buffer[256];

    uint32_t remaining;
    uint32_t offset;
    uint32_t crc;

    int ret;

    if (!flash_initialized)
    {
        printk("FLASH: Not initialized\r\n");
        return false;
    }

    if (calculated_crc == NULL)
    {
        printk("FLASH: Invalid CRC output pointer\r\n");
        return false;
    }

    if ((firmware_size == 0U) ||
        (firmware_size > app_area->fa_size))
    {
        printk("FLASH: Invalid firmware size\r\n");
        return false;
    }

    remaining = firmware_size;
    offset = 0U;
    crc = 0U;

    while (remaining > 0U)
    {
        size_t chunk_size =
            (remaining > sizeof(buffer))
                ? sizeof(buffer)
                : remaining;

        ret = flash_area_read(
            app_area,
            offset,
            buffer,
            chunk_size
        );

        if (ret != 0)
        {
            printk("FLASH: Read failed at offset 0x%08X (%d)\r\n",
                   offset,
                   ret);

            return false;
        }

        /*
         * Update CRC32 using the current flash chunk.
         */
        crc = crc32_ieee_update(
            crc,
            buffer,
            chunk_size
        );

        offset += chunk_size;
        remaining -= chunk_size;
    }

    *calculated_crc = crc;

    return true;
}


/*
 * Verify application firmware CRC32.
 */
bool flash_update_verify_crc(
    uint32_t firmware_size,
    uint32_t expected_crc)
{
    uint32_t calculated_crc;

    printk("\r\n=== Application CRC Verification ===\r\n");

    printk("Firmware Size: %u bytes\r\n",
           (unsigned int)firmware_size);

    printk("Expected CRC32: 0x%08X\r\n",
           (unsigned int)expected_crc);

    if (!flash_update_calculate_crc(
            firmware_size,
            &calculated_crc))
    {
        printk("FLASH: CRC calculation failed\r\n");
        return false;
    }

    printk("Calculated CRC32: 0x%08X\r\n",
           (unsigned int)calculated_crc);

    if (calculated_crc != expected_crc)
    {
        printk("FLASH: CRC verification FAILED\r\n");
        return false;
    }

    printk("FLASH: CRC verification PASSED\r\n");

    return true;
}