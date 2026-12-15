#ifndef FLASH_UPDATE_H
#define FLASH_UPDATE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

bool flash_update_init(void);

void flash_update_print_info(void);

bool flash_update_calculate_crc(
    uint32_t firmware_size,
    uint32_t *calculated_crc
);

bool flash_update_verify_crc(
    uint32_t firmware_size,
    uint32_t expected_crc
);

bool flash_update_erase(void);

bool flash_update_write(
    uint32_t offset,
    const uint8_t *data,
    size_t length
);

bool flash_update_write_verify(
    uint32_t offset,
    const uint8_t *data,
    size_t length
);

#endif