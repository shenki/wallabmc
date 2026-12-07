/*
 * SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_INCLUDE_DT_BINDINGS_NVMEM_ONIE_TLVINFO_H_
#define ZEPHYR_INCLUDE_DT_BINDINGS_NVMEM_ONIE_TLVINFO_H_

/*
 * Cell addresses of the zephyr,nvmem-onie-tlvinfo device.
 *
 * The address of a cell holds the type code of the TlvInfo entry it reads,
 * above 8 bits that are left for the offset into the value. The cell of a
 * MAC address also carries, above the type code, the number to add to the
 * base MAC address. A cell is at most 256 bytes.
 */

#define ONIE_TLVINFO_CELL_PRODUCT_NAME     0x2100
#define ONIE_TLVINFO_CELL_PART_NUMBER      0x2200
#define ONIE_TLVINFO_CELL_SERIAL_NUMBER    0x2300
#define ONIE_TLVINFO_CELL_MANUFACTURE_DATE 0x2500
#define ONIE_TLVINFO_CELL_DEVICE_VERSION   0x2600
#define ONIE_TLVINFO_CELL_LABEL_REVISION   0x2700
#define ONIE_TLVINFO_CELL_PLATFORM_NAME    0x2800
#define ONIE_TLVINFO_CELL_ONIE_VERSION     0x2900
#define ONIE_TLVINFO_CELL_NUM_MACS         0x2a00
#define ONIE_TLVINFO_CELL_MANUFACTURER     0x2b00
#define ONIE_TLVINFO_CELL_COUNTRY_CODE     0x2c00
#define ONIE_TLVINFO_CELL_VENDOR           0x2d00
#define ONIE_TLVINFO_CELL_DIAG_VERSION     0x2e00
#define ONIE_TLVINFO_CELL_SERVICE_TAG      0x2f00

/* The MAC address that is index above the base MAC address, 6 bytes */
#define ONIE_TLVINFO_CELL_MAC(index) (0x2400 | ((index) << 16))

#endif /* ZEPHYR_INCLUDE_DT_BINDINGS_NVMEM_ONIE_TLVINFO_H_ */
