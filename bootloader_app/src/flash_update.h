#ifndef FLASH_UPDATE_H
#define FLASH_UPDATE_H

#include <stdint.h>
#include <stdbool.h>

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

#endif