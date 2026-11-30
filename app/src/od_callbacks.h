/*
 * Copyright (c) 2025 Analog Devices, Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OD_CALLBACKS_H
#define OD_CALLBACKS_H

#include "301/CO_ODinterface.h"

/**
 * @brief Custom write function for x6800_machineType OD entry
 *
 * This function is called whenever data is written to OD index 0x6800.
 * It configures the Lloyd machine controller when a valid machine type is set.
 *
 * @param stream OD stream object
 * @param buf Pointer to buffer containing data to write
 * @param count Size of buffer in bytes
 * @param countWritten Output: number of bytes written
 * @return ODR_OK on success, error code otherwise
 */
ODR_t OD_x6800_machineType_write(OD_stream_t *stream, const void *buf,
                                 OD_size_t count, OD_size_t *countWritten);

/**
 * @brief Initialize OD callbacks for extended OD entries
 *
 * Must be called after CANopen stack initialization to register custom
 * read/write callbacks for specific OD entries.
 */
void OD_callbacks_init(void);

#endif /* OD_CALLBACKS_H */
