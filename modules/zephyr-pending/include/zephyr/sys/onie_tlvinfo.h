/*
 * SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file
 * @brief Decoder for the ONIE TlvInfo board EEPROM format
 *
 * The format is defined by the ONIE hardware requirements:
 * https://opencomputeproject.github.io/onie/design-spec/hw_requirements.html
 *
 * A structure is an 11 byte header, then entries of a type byte, a length
 * byte and a value. The last entry is a CRC-32 of everything before its
 * value. Numbers are big-endian.
 *
 * The decoder works on a buffer the caller has filled, and does no I/O.
 * Only onie_tlvinfo_size() and onie_tlvinfo_validate() may be given data
 * that has not been checked. Every other function needs a structure that
 * onie_tlvinfo_validate() has accepted.
 */

#ifndef ZEPHYR_INCLUDE_SYS_ONIE_TLVINFO_H_
#define ZEPHYR_INCLUDE_SYS_ONIE_TLVINFO_H_

#include <stddef.h>
#include <stdint.h>

#include <zephyr/sys/byteorder.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Size of the header */
#define ONIE_TLVINFO_HEADER_SIZE 11

/** Largest size of a structure, with its header */
#define ONIE_TLVINFO_MAX_SIZE 2048

/** Largest size of the value of an entry */
#define ONIE_TLVINFO_MAX_VALUE_SIZE 255

/** Size of a MAC address */
#define ONIE_TLVINFO_MAC_SIZE 6

/** Type codes */
enum onie_tlvinfo_type {
	ONIE_TLVINFO_PRODUCT_NAME = 0x21,
	ONIE_TLVINFO_PART_NUMBER = 0x22,
	ONIE_TLVINFO_SERIAL_NUMBER = 0x23,
	ONIE_TLVINFO_MAC_BASE = 0x24,
	ONIE_TLVINFO_MANUFACTURE_DATE = 0x25,
	ONIE_TLVINFO_DEVICE_VERSION = 0x26,
	ONIE_TLVINFO_LABEL_REVISION = 0x27,
	ONIE_TLVINFO_PLATFORM_NAME = 0x28,
	ONIE_TLVINFO_ONIE_VERSION = 0x29,
	ONIE_TLVINFO_NUM_MACS = 0x2A,
	ONIE_TLVINFO_MANUFACTURER = 0x2B,
	ONIE_TLVINFO_COUNTRY_CODE = 0x2C,
	ONIE_TLVINFO_VENDOR = 0x2D,
	ONIE_TLVINFO_DIAG_VERSION = 0x2E,
	ONIE_TLVINFO_SERVICE_TAG = 0x2F,
	ONIE_TLVINFO_VENDOR_EXTENSION = 0xFD,
	ONIE_TLVINFO_CRC32 = 0xFE,
};

/** An entry of a structure */
struct onie_tlvinfo_entry {
	/** Type code */
	uint8_t type;
	/** Size of the value */
	uint8_t len;
	/** The value, inside the buffer that holds the structure */
	const uint8_t *value;
};

/**
 * @brief Get the size of a structure from its header
 *
 * Read ONIE_TLVINFO_HEADER_SIZE bytes, call this, then read the rest.
 *
 * @param buf Start of the structure
 * @param len Number of bytes at buf, at least ONIE_TLVINFO_HEADER_SIZE
 *
 * @return The size of the structure with its header, at most
 *         ONIE_TLVINFO_MAX_SIZE
 * @retval -EINVAL buf does not start with a TlvInfo header
 */
int onie_tlvinfo_size(const uint8_t *buf, size_t len);

/**
 * @brief Check a structure
 *
 * Checks the header, that the entries fill the structure exactly, that the
 * CRC-32 entry is the last one, and the CRC-32 itself.
 *
 * @param buf Start of the structure
 * @param len Number of bytes at buf. Bytes after the structure are ignored.
 *
 * @retval 0 The structure is good
 * @retval -EINVAL The header or the entries are malformed, or len is less
 *         than the size of the structure
 * @retval -EBADMSG The CRC-32 does not match
 */
int onie_tlvinfo_validate(const uint8_t *buf, size_t len);

/**
 * @brief Step through the entries of a structure
 *
 * Zero the entry before the first call:
 *
 * @code{.c}
 * struct onie_tlvinfo_entry entry = {0};
 *
 * while (onie_tlvinfo_next(buf, &entry) == 0) {
 *         ...
 * }
 * @endcode
 *
 * @param buf A valid structure
 * @param entry The entry found by the last call, replaced with the next one
 *
 * @retval 0 entry holds the next entry
 * @retval -ENOENT There are no more entries
 */
int onie_tlvinfo_next(const uint8_t *buf, struct onie_tlvinfo_entry *entry);

/**
 * @brief Find the first entry of a type
 *
 * @param buf A valid structure
 * @param type Type code
 * @param entry Where to put the entry
 *
 * @retval 0 entry holds the entry
 * @retval -ENOENT There is no entry of this type
 */
int onie_tlvinfo_find(const uint8_t *buf, uint8_t type, struct onie_tlvinfo_entry *entry);

/**
 * @brief Copy a text entry to a string
 *
 * A value that does not fit is cut short. The string is always terminated.
 *
 * @param buf A valid structure
 * @param type Type code
 * @param str Where to put the string
 * @param size Size of str, at least 1
 *
 * @return The size of the value. It was cut short if this is not less than
 *         size.
 * @retval -ENOENT There is no entry of this type. str is made empty.
 */
int onie_tlvinfo_get_string(const uint8_t *buf, uint8_t type, char *str, size_t size);

/**
 * @brief Get the number of MAC addresses
 *
 * @param buf A valid structure
 *
 * @return The count of the Number of MAC Addresses entry, 1 if there is a
 *         base MAC address without a count, or 0 if there is no usable base
 *         MAC address
 */
unsigned int onie_tlvinfo_mac_count(const uint8_t *buf);

/**
 * @brief Get one of the MAC addresses
 *
 * The addresses count up from the base MAC address.
 *
 * @param buf A valid structure
 * @param index Which address, from 0
 * @param mac Where to put the address, ONIE_TLVINFO_MAC_SIZE bytes
 *
 * @retval 0 mac holds the address
 * @retval -ENOENT There is no usable base MAC address
 * @retval -ERANGE The structure does not have this many addresses, or the
 *         address would leave the OUI of the base address
 */
int onie_tlvinfo_mac(const uint8_t *buf, unsigned int index, uint8_t *mac);

/**
 * @brief Get the IANA enterprise number of a Vendor Extension entry
 *
 * @param entry An entry of type ONIE_TLVINFO_VENDOR_EXTENSION
 *
 * @return The enterprise number, or 0 (which IANA reserves) if the entry is
 *         of another type or too short to hold one
 */
static inline uint32_t onie_tlvinfo_enterprise(const struct onie_tlvinfo_entry *entry)
{
	if (entry->type != ONIE_TLVINFO_VENDOR_EXTENSION || entry->len < sizeof(uint32_t)) {
		return 0;
	}

	return sys_get_be32(entry->value);
}

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_SYS_ONIE_TLVINFO_H_ */
