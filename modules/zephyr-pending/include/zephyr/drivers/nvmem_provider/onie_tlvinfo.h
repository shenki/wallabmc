/*
 * SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief Extra API of the ONIE TlvInfo NVMEM device
 *
 * The cells of the device are read with the NVMEM API. These functions
 * are for what cells cannot do: reading the EEPROM again after it has been
 * programmed, and walking every entry of the structure.
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_NVMEM_PROVIDER_ONIE_TLVINFO_H_
#define ZEPHYR_INCLUDE_DRIVERS_NVMEM_PROVIDER_ONIE_TLVINFO_H_

#include <stdint.h>

#include <zephyr/device.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Read the structure from the EEPROM again
 *
 * The provider reads it once when it starts. Call this after the EEPROM has
 * been written. Consumers that read a cell earlier, such as an Ethernet
 * driver, keep what they read.
 *
 * @param dev The provider
 *
 * @retval 0 A valid structure was read
 * @retval -ENODATA No offset of the EEPROM has a valid structure
 * @retval -ENODEV The EEPROM is not ready
 */
int nvmem_onie_tlvinfo_load(const struct device *dev);

/**
 * @brief Get the structure, for use with the functions of onie_tlvinfo.h
 *
 * The structure is locked until nvmem_onie_tlvinfo_release() is called.
 * Do not call it, or use the structure, after a failure.
 *
 * @param dev The provider
 * @param tlvinfo Where to put the address of the structure
 *
 * @retval 0 tlvinfo is a valid structure
 * @retval -ENODATA There is no valid structure
 */
int nvmem_onie_tlvinfo_claim(const struct device *dev, const uint8_t **tlvinfo);

/**
 * @brief Give back the structure got with nvmem_onie_tlvinfo_claim()
 *
 * @param dev The provider
 */
void nvmem_onie_tlvinfo_release(const struct device *dev);

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DRIVERS_NVMEM_PROVIDER_ONIE_TLVINFO_H_ */
