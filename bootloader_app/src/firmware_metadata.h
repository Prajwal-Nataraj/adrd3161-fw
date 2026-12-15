#ifndef FIRMWARE_METADATA_H
#define FIRMWARE_METADATA_H

#include <stdint.h>
#include <stdbool.h>

#define FW_METADATA_MAGIC  0xB00710ADU
#define FW_STATUS_VALID    0xA5A55A5AU
#define FW_STATUS_TEST     0xFFFFFFFFU

typedef struct
{
    uint32_t magic;
    uint32_t firmware_size;
    uint32_t firmware_crc;
    uint32_t status;
} firmware_metadata_t;

bool firmware_metadata_init(void);

bool firmware_metadata_read(firmware_metadata_t *metadata);

bool firmware_metadata_is_valid(
    const firmware_metadata_t *metadata
);

bool firmware_metadata_write_test(void);

bool firmware_metadata_commit(
    uint32_t firmware_size,
    uint32_t expected_crc
);

bool firmware_image_is_valid(void);
bool firmware_metadata_invalidate(void);

#endif // FIRMWARE_METADATA_H