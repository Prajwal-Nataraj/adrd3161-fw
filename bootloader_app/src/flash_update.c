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

/*
 * Erase the complete application partition.
 *
 * The flash-map API restricts this operation
 * to the application partition.
 */
bool flash_update_erase(void)
{
    int ret;

    if (!flash_initialized)
    {
        printk("FLASH: Not initialized\r\n");
        return false;
    }

    printk("FLASH: Erasing application partition\r\n");

    ret = flash_area_erase(
        app_area,
        0,
        app_area->fa_size
    );

    if (ret != 0)
    {
        printk("FLASH: Erase failed (%d)\r\n", ret);
        return false;
    }

    printk("FLASH: Application erase complete\r\n");

    return true;
}


/*
 * Program firmware data into application flash.
 *
 * Offset is relative to application partition.
 */
bool flash_update_write(
    uint32_t offset,
    const uint8_t *data,
    size_t length
)
{
    int ret;

    if (!flash_initialized || data == NULL)
    {
        return false;
    }

    if (length == 0U)
    {
        return false;
    }

    /*
     * Prevent writes outside application partition.
     */
    if ((offset > app_area->fa_size) ||
        (length > (app_area->fa_size - offset)))
    {
        printk("FLASH: Write outside application partition\r\n");
        return false;
    }

    /*
     * MAX32662 requires 16-byte write alignment.
     */
    uint32_t alignment = flash_area_align(app_area);

    if ((offset % alignment) != 0U ||
        (length % alignment) != 0U)
    {
        printk("FLASH: Invalid write alignment\r\n");
        return false;
    }

    ret = flash_area_write(
        app_area,
        offset,
        data,
        length
    );

    if (ret != 0)
    {
        printk("FLASH: Write failed (%d)\r\n", ret);
        return false;
    }

    return true;
}

/*
 * Program one firmware block and verify it.
 *
 * offset:
 *   Relative to application partition.
 *
 * data:
 *   Original firmware bytes.
 *
 * length:
 *   1 to 256 bytes.
 *
 * The final block is padded to the flash write
 * alignment using 0xFF.
 */
bool flash_update_write_verify(
    uint32_t offset,
    const uint8_t *data,
    size_t length)
{
    uint32_t write_buffer[64];
    uint8_t read_buffer[256];

    uint32_t alignment;
    size_t padded_length;

    int ret;

    if (!flash_initialized || app_area == NULL)
    {
        printk("FLASH: Not initialized\r\n");
        return false;
    }

    if (data == NULL || length == 0U || length > 256U)
    {
        return false;
    }

    if ((offset > app_area->fa_size) ||
        (length > app_area->fa_size - offset))
    {
        printk("FLASH: Invalid write range\r\n");
        return false;
    }

    alignment = flash_area_align(app_area);

    if (alignment != 16U)
    {
        printk("FLASH: Unexpected write alignment\r\n");
        return false;
    }

    if ((offset % alignment) != 0U)
    {
        printk("FLASH: Unaligned offset\r\n");
        return false;
    }

    padded_length =
        (length + alignment - 1U) &
        ~(alignment - 1U);

    if (padded_length > sizeof(write_buffer) ||
        padded_length > app_area->fa_size - offset)
    {
        printk("FLASH: Padded write exceeds partition\r\n");
        return false;
    }

    /*
     * Prepare an aligned write buffer.
     */
    memset(write_buffer, 0xFF, sizeof(write_buffer));

    memcpy(write_buffer, data, length);

    /*
     * Program the block.
     */
    ret = flash_area_write(
        app_area,
        offset,
        write_buffer,
        padded_length
    );

    if (ret != 0)
    {
        printk("FLASH: Write failed (%d)\r\n", ret);
        return false;
    }

    /*
     * Read the programmed bytes back.
     */
    ret = flash_area_read(
        app_area,
        offset,
        read_buffer,
        padded_length
    );

    if (ret != 0)
    {
        printk("FLASH: Readback failed (%d)\r\n", ret);
        return false;
    }

    /*
     * Verify all programmed bytes,
     * including final-block padding.
     */
    if (memcmp(
            write_buffer,
            read_buffer,
            padded_length) != 0)
    {
        printk("FLASH: Readback mismatch\r\n");
        return false;
    }

    return true;
}