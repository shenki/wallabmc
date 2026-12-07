/*
 * SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/util.h>

#include <zephyr/sys/onie_tlvinfo.h>

#define VERSION        1
#define VERSION_OFFSET 8
#define LENGTH_OFFSET  9

/* Type and length bytes of an entry */
#define ENTRY_HEADER_SIZE 2

#define CRC_SIZE 4

static const uint8_t id_string[VERSION_OFFSET] = {'T', 'l', 'v', 'I', 'n', 'f', 'o', '\0'};

int onie_tlvinfo_size(const uint8_t *buf, size_t len)
{
	size_t entries;

	if (len < ONIE_TLVINFO_HEADER_SIZE) {
		return -EINVAL;
	}

	if (memcmp(buf, id_string, sizeof(id_string)) != 0 || buf[VERSION_OFFSET] != VERSION) {
		return -EINVAL;
	}

	entries = sys_get_be16(&buf[LENGTH_OFFSET]);
	if (entries < ENTRY_HEADER_SIZE + CRC_SIZE ||
	    entries > ONIE_TLVINFO_MAX_SIZE - ONIE_TLVINFO_HEADER_SIZE) {
		return -EINVAL;
	}

	return ONIE_TLVINFO_HEADER_SIZE + entries;
}

int onie_tlvinfo_validate(const uint8_t *buf, size_t len)
{
	size_t offset = ONIE_TLVINFO_HEADER_SIZE;
	size_t size;
	int ret;

	ret = onie_tlvinfo_size(buf, len);
	if (ret < 0) {
		return ret;
	}

	size = ret;
	if (size > len) {
		return -EINVAL;
	}

	while (size - offset >= ENTRY_HEADER_SIZE) {
		uint8_t type = buf[offset];
		size_t value = offset + ENTRY_HEADER_SIZE;
		size_t value_len = buf[offset + 1];

		if (value_len > size - value) {
			return -EINVAL;
		}

		if (type == ONIE_TLVINFO_CRC32) {
			if (value_len != CRC_SIZE || value + CRC_SIZE != size) {
				return -EINVAL;
			}

			if (crc32_ieee(buf, value) != sys_get_be32(&buf[value])) {
				return -EBADMSG;
			}

			return 0;
		}

		offset = value + value_len;
	}

	/* The entries ran out before a CRC-32 entry */
	return -EINVAL;
}

int onie_tlvinfo_next(const uint8_t *buf, struct onie_tlvinfo_entry *entry)
{
	const uint8_t *end = buf + ONIE_TLVINFO_HEADER_SIZE + sys_get_be16(&buf[LENGTH_OFFSET]);
	const uint8_t *next;

	if (entry->value == NULL) {
		next = buf + ONIE_TLVINFO_HEADER_SIZE;
	} else {
		next = entry->value + entry->len;
	}

	if (next >= end) {
		return -ENOENT;
	}

	entry->type = next[0];
	entry->len = next[1];
	entry->value = next + ENTRY_HEADER_SIZE;

	return 0;
}

int onie_tlvinfo_find(const uint8_t *buf, uint8_t type, struct onie_tlvinfo_entry *entry)
{
	struct onie_tlvinfo_entry e = {0};

	while (onie_tlvinfo_next(buf, &e) == 0) {
		if (e.type == type) {
			*entry = e;
			return 0;
		}
	}

	return -ENOENT;
}

int onie_tlvinfo_get_string(const uint8_t *buf, uint8_t type, char *str, size_t size)
{
	struct onie_tlvinfo_entry entry;
	size_t len;

	if (onie_tlvinfo_find(buf, type, &entry) < 0) {
		str[0] = '\0';
		return -ENOENT;
	}

	len = MIN(entry.len, size - 1);
	memcpy(str, entry.value, len);
	str[len] = '\0';

	return entry.len;
}

/* Get the base MAC address, if it is one a device can use */
static int mac_base(const uint8_t *buf, const uint8_t **base)
{
	static const uint8_t zero[ONIE_TLVINFO_MAC_SIZE];
	struct onie_tlvinfo_entry entry;

	if (onie_tlvinfo_find(buf, ONIE_TLVINFO_MAC_BASE, &entry) < 0 ||
	    entry.len != ONIE_TLVINFO_MAC_SIZE) {
		return -ENOENT;
	}

	/* Not a group address, and not all zeroes */
	if ((entry.value[0] & 0x01) != 0 || memcmp(entry.value, zero, sizeof(zero)) == 0) {
		return -ENOENT;
	}

	*base = entry.value;

	return 0;
}

unsigned int onie_tlvinfo_mac_count(const uint8_t *buf)
{
	struct onie_tlvinfo_entry entry;
	const uint8_t *base;

	if (mac_base(buf, &base) < 0) {
		return 0;
	}

	if (onie_tlvinfo_find(buf, ONIE_TLVINFO_NUM_MACS, &entry) < 0 ||
	    entry.len != sizeof(uint16_t)) {
		return 1;
	}

	return sys_get_be16(entry.value);
}

int onie_tlvinfo_mac(const uint8_t *buf, unsigned int index, uint8_t *mac)
{
	const uint8_t *base;
	uint32_t nic;

	if (mac_base(buf, &base) < 0) {
		return -ENOENT;
	}

	if (index >= onie_tlvinfo_mac_count(buf)) {
		return -ERANGE;
	}

	/* The upper three bytes are the OUI, the lower three count up */
	nic = sys_get_be24(&base[3]) + index;
	if (nic > 0xffffff) {
		return -ERANGE;
	}

	memcpy(mac, base, 3);
	sys_put_be24(nic, &mac[3]);

	return 0;
}
