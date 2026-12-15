#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/printk.h>

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "flash_update.h"
#include "firmware_metadata.h"

#define METADATA_PARTITION_ID \
    FIXED_PARTITION_ID(metadata_partition)

#define METADATA_EXPECTED_OFFSET  0x3A000U
#define METADATA_EXPECTED_SIZE    0x2000U

#define MAX_FIRMWARE_SIZE         0x32000U

static const struct flash_area *metadata_area = NULL;

static bool metadata_initialized = false;


/*
 * Initialize metadata partition access.
 */
bool firmware_metadata_init(void)
{
    int ret;

    if (metadata_initialized)
    {
        return true;
    }

    ret = flash_area_open(
        METADATA_PARTITION_ID,
        &metadata_area
    );

    if (ret != 0)
    {
        printk("METADATA: Failed to open partition (%d)\r\n",
               ret);
        return false;
    }

    if (!flash_area_device_is_ready(metadata_area))
    {
        printk("METADATA: Flash device not ready\r\n");

        flash_area_close(metadata_area);
        metadata_area = NULL;

        return false;
    }

    /*
     * Verify metadata partition boundaries.
     */
    if ((metadata_area->fa_off != METADATA_EXPECTED_OFFSET) ||
        (metadata_area->fa_size != METADATA_EXPECTED_SIZE))
    {
        printk("METADATA: Partition mismatch\r\n");

        flash_area_close(metadata_area);
        metadata_area = NULL;

        return false;
    }

    /*
     * Verify write alignment.
     */
    if (flash_area_align(metadata_area) !=
        sizeof(firmware_metadata_t))
    {
        printk("METADATA: Unexpected write alignment\r\n");

        flash_area_close(metadata_area);
        metadata_area = NULL;

        return false;
    }

    metadata_initialized = true;

    printk("METADATA: Partition initialized\r\n");

    return true;
}


/*
 * Read metadata from flash.
 */
bool firmware_metadata_read(firmware_metadata_t *metadata)
{
    int ret;

    if (!metadata_initialized || metadata == NULL)
    {
        return false;
    }

    ret = flash_area_read(
        metadata_area,
        0,
        metadata,
        sizeof(firmware_metadata_t)
    );

    if (ret != 0)
    {
        printk("METADATA: Read failed (%d)\r\n", ret);
        return false;
    }

    return true;
}


/*
 * Validate metadata fields.
 */
bool firmware_metadata_is_valid(
    const firmware_metadata_t *metadata)
{
    if (metadata == NULL)
    {
        return false;
    }

    if (metadata->magic != FW_METADATA_MAGIC)
    {
        return false;
    }

    if (metadata->status != FW_STATUS_VALID)
    {
        return false;
    }

    if ((metadata->firmware_size == 0U) ||
        (metadata->firmware_size > MAX_FIRMWARE_SIZE))
    {
        return false;
    }

    return true;
}


/*
 * Test metadata erase, write, and readback.
 *
 * WARNING:
 * This erases the metadata partition.
 * It does NOT erase application or storage flash.
 *
 * The test record is deliberately INVALID.
 */
bool firmware_metadata_write_test(void)
{
    firmware_metadata_t test_metadata = {
        .magic = FW_METADATA_MAGIC,
        .firmware_size = 118368U,
        .firmware_crc = 0xE721D618U,
        .status = FW_STATUS_TEST
    };

    firmware_metadata_t readback;

    int ret;

    if (!metadata_initialized)
    {
        printk("METADATA: Not initialized\r\n");
        return false;
    }

    printk("METADATA: Erasing test sector\r\n");

    ret = flash_area_erase(
        metadata_area,
        0,
        METADATA_EXPECTED_SIZE
    );

    if (ret != 0)
    {
        printk("METADATA: Erase failed (%d)\r\n", ret);
        return false;
    }

    printk("METADATA: Erase successful\r\n");

    /*
     * Program the 16-byte test record.
     */
    ret = flash_area_write(
        metadata_area,
        0,
        &test_metadata,
        sizeof(test_metadata)
    );

    if (ret != 0)
    {
        printk("METADATA: Write failed (%d)\r\n", ret);
        return false;
    }

    printk("METADATA: Write successful\r\n");

    /*
     * Read the programmed metadata.
     */
    if (!firmware_metadata_read(&readback))
    {
        return false;
    }

    /*
     * Verify all fields match.
     */
    if (memcmp(
            &test_metadata,
            &readback,
            sizeof(firmware_metadata_t)) != 0)
    {
        printk("METADATA: Readback mismatch\r\n");
        return false;
    }

    /*
     * Ensure the test record is NOT considered valid.
     */
    if (firmware_metadata_is_valid(&readback))
    {
        printk("METADATA: ERROR - Test record accepted as valid\r\n");
        return false;
    }

    printk("METADATA: Readback verification PASSED\r\n");

    printk("METADATA: Test record correctly rejected\r\n");

    return true;
}

/*
 * Commit metadata for an already programmed
 * and verified application.
 *
 * This function does not modify application flash.
 */
bool firmware_metadata_commit(
    uint32_t firmware_size,
    uint32_t expected_crc)
{
    firmware_metadata_t metadata;
    firmware_metadata_t readback;
    int ret;

    if (!metadata_initialized)
    {
        printk("METADATA: Not initialized\r\n");
        return false;
    }

    if ((firmware_size == 0U) ||
        (firmware_size > MAX_FIRMWARE_SIZE))
    {
        printk("METADATA: Invalid firmware size\r\n");
        return false;
    }

    /*
     * Verify actual application contents BEFORE
     * writing valid metadata.
     */
    if (!flash_update_verify_crc(
            firmware_size,
            expected_crc))
    {
        printk("METADATA: Application CRC failed\r\n");
        return false;
    }

    metadata.magic = FW_METADATA_MAGIC;
    metadata.firmware_size = firmware_size;
    metadata.firmware_crc = expected_crc;
    metadata.status = FW_STATUS_VALID;

    /*
     * Erase only the metadata partition.
     */
    ret = flash_area_erase(
        metadata_area,
        0,
        METADATA_EXPECTED_SIZE
    );

    if (ret != 0)
    {
        printk("METADATA: Erase failed (%d)\r\n", ret);
        return false;
    }

    /*
     * Program the 16-byte metadata record.
     */
    ret = flash_area_write(
        metadata_area,
        0,
        &metadata,
        sizeof(metadata)
    );

    if (ret != 0)
    {
        printk("METADATA: Write failed (%d)\r\n", ret);
        return false;
    }

    /*
     * Verify programmed metadata.
     */
    if (!firmware_metadata_read(&readback))
    {
        return false;
    }

    if (memcmp(&metadata, &readback, sizeof(metadata)) != 0)
    {
        printk("METADATA: Readback mismatch\r\n");
        return false;
    }

    printk("METADATA: Valid firmware committed\r\n");

    return true;
}

/*
 * Validate installed application using persistent
 * metadata and complete flash CRC32.
 */
bool firmware_image_is_valid(void)
{
    firmware_metadata_t metadata;

    if (!metadata_initialized)
    {
        printk("METADATA: Not initialized\r\n");
        return false;
    }

    if (!firmware_metadata_read(&metadata))
    {
        printk("METADATA: Read failed\r\n");
        return false;
    }

    if (!firmware_metadata_is_valid(&metadata))
    {
        printk("METADATA: Invalid firmware record\r\n");
        return false;
    }

    if (!flash_update_verify_crc(
            metadata.firmware_size,
            metadata.firmware_crc))
    {
        printk("METADATA: Firmware integrity failed\r\n");
        return false;
    }

    printk("METADATA: Firmware integrity verified\r\n");

    return true;
}

/*
 * Invalidate the currently installed firmware metadata.
 *
 * This function erases ONLY the metadata partition.
 *
 * It does not erase:
 * - Bootloader
 * - Application
 * - Application storage
 *
 * After successful invalidation, the bootloader
 * must refuse to boot the application until new
 * valid metadata has been committed.
 */
bool firmware_metadata_invalidate(void)
{
    firmware_metadata_t metadata;
    int ret;

    if (!metadata_initialized || metadata_area == NULL)
    {
        printk("METADATA: Not initialized\r\n");
        return false;
    }

    /*
     * Verify partition boundaries before erasing.
     */
    if ((metadata_area->fa_off != METADATA_EXPECTED_OFFSET) ||
        (metadata_area->fa_size != METADATA_EXPECTED_SIZE))
    {
        printk("METADATA: Invalid partition boundaries\r\n");
        return false;
    }

    printk("METADATA: Invalidating firmware\r\n");

    /*
     * Erase the complete metadata sector.
     *
     * Offset 0 is relative to metadata partition.
     */
    ret = flash_area_erase(
        metadata_area,
        0,
        METADATA_EXPECTED_SIZE
    );

    if (ret != 0)
    {
        printk("METADATA: Erase failed (%d)\r\n", ret);
        return false;
    }

    /*
     * Read metadata back from flash.
     */
    if (!firmware_metadata_read(&metadata))
    {
        printk("METADATA: Readback failed\r\n");
        return false;
    }

    /*
     * Confirm that the erased metadata cannot
     * be interpreted as a valid firmware record.
     */
    if (firmware_metadata_is_valid(&metadata))
    {
        printk("METADATA: Invalidation verification failed\r\n");
        return false;
    }

    printk("METADATA: Firmware invalidated successfully\r\n");

    return true;
}