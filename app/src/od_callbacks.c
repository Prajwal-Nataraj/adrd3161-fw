/*
 * Copyright (c) 2025 Analog Devices, Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/logging/log.h>
#include "od_callbacks.h"
#include "lloyd_machine.h"
#include "OD.h"

LOG_MODULE_REGISTER(od_callbacks, LOG_LEVEL_INF);

static bool machineConfigured = false;

/**
 * Custom write handler for x6800_machineType.
 * Calls original write function, then triggers machine configuration if needed.
 */
ODR_t OD_x6800_machineType_write(OD_stream_t *stream, const void *buf,
                                 OD_size_t count, OD_size_t *countWritten)
{
    /* Call original write function to actually write the value */
    ODR_t result = OD_writeOriginal(stream, buf, count, countWritten);

    if (result == ODR_OK) {
        uint8_t machineType = OD_RAM.x6800_machineType;

        if (machineType != 0x00 && !machineConfigured) {
            LOG_INF("x6800_machineType write detected: 0x%02X, configuring Lloyd machine", machineType);
            conf_LloydMachine(machineType);
            machineConfigured = true;
        }
    }

    return result;
}

/**
 * Initialize custom OD callbacks.
 * Must be called after CANopen stack initialization.
 */
void OD_callbacks_init(void)
{
    /* Create extension structure for x6800_machineType write override */
    static OD_extension_t machineType_ext = {
        .read = OD_readOriginal,
        .write = OD_x6800_machineType_write,
        .object = NULL
    };

    /* Register the custom write handler for 0x6800 */
    OD_extension_init(OD_ENTRY_H6800_machineType, &machineType_ext);

    LOG_INF("OD callbacks initialized: custom write handler registered for 0x6800");
}


