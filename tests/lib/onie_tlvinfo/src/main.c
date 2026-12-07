/*
 * SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/crc.h>
#include <zephyr/ztest.h>

#include <zephyr/sys/onie_tlvinfo.h>

#include "images.h"

/* Sizes of the type and length bytes of an entry, and of the CRC-32 entry */
#define ENTRY_HEADER_SIZE 2
#define CRC_ENTRY_SIZE    6

static uint8_t scratch[ONIE_TLVINFO_MAX_SIZE + 16];
static size_t scratch_len;

/* Build a structure in scratch, one entry at a time */
static void build_start(void)
{
	memcpy(scratch, "TlvInfo", 8);
	scratch[8] = 1;
	scratch_len = ONIE_TLVINFO_HEADER_SIZE;
}

static void build_add(uint8_t type, const void *value, uint8_t len)
{
	scratch[scratch_len++] = type;
	scratch[scratch_len++] = len;
	if (len > 0) {
		memcpy(&scratch[scratch_len], value, len);
	}
	scratch_len += len;
}

static void build_end(void)
{
	size_t crc_at = scratch_len + ENTRY_HEADER_SIZE;

	scratch[scratch_len] = ONIE_TLVINFO_CRC32;
	scratch[scratch_len + 1] = 4;
	scratch_len += CRC_ENTRY_SIZE;
	sys_put_be16(scratch_len - ONIE_TLVINFO_HEADER_SIZE, &scratch[9]);
	sys_put_be32(crc32_ieee(scratch, crc_at), &scratch[crc_at]);
}

static void build_macs(const uint8_t *base, int count)
{
	uint8_t num[2];

	build_start();
	build_add(ONIE_TLVINFO_MAC_BASE, base, ONIE_TLVINFO_MAC_SIZE);
	if (count >= 0) {
		sys_put_be16(count, num);
		build_add(ONIE_TLVINFO_NUM_MACS, num, sizeof(num));
	}
	build_end();
	zassert_ok(onie_tlvinfo_validate(scratch, scratch_len));
}

ZTEST(onie_tlvinfo, test_size)
{
	uint8_t header[ONIE_TLVINFO_HEADER_SIZE];

	zassert_equal(onie_tlvinfo_size(image_slt, sizeof(image_slt)), sizeof(image_slt));
	zassert_equal(onie_tlvinfo_size(image_slt, ONIE_TLVINFO_HEADER_SIZE), sizeof(image_slt));
	zassert_equal(onie_tlvinfo_size(image_slt, ONIE_TLVINFO_HEADER_SIZE - 1), -EINVAL);

	/* A blank EEPROM */
	memset(header, 0xff, sizeof(header));
	zassert_equal(onie_tlvinfo_size(header, sizeof(header)), -EINVAL);

	memcpy(header, image_slt, sizeof(header));
	header[0] = 't';
	zassert_equal(onie_tlvinfo_size(header, sizeof(header)), -EINVAL);

	memcpy(header, image_slt, sizeof(header));
	header[8] = 2;
	zassert_equal(onie_tlvinfo_size(header, sizeof(header)), -EINVAL);

	/* Too short to hold the CRC-32 entry */
	memcpy(header, image_slt, sizeof(header));
	sys_put_be16(CRC_ENTRY_SIZE - 1, &header[9]);
	zassert_equal(onie_tlvinfo_size(header, sizeof(header)), -EINVAL);

	sys_put_be16(ONIE_TLVINFO_MAX_SIZE - ONIE_TLVINFO_HEADER_SIZE, &header[9]);
	zassert_equal(onie_tlvinfo_size(header, sizeof(header)), ONIE_TLVINFO_MAX_SIZE);

	sys_put_be16(ONIE_TLVINFO_MAX_SIZE - ONIE_TLVINFO_HEADER_SIZE + 1, &header[9]);
	zassert_equal(onie_tlvinfo_size(header, sizeof(header)), -EINVAL);
}

ZTEST(onie_tlvinfo, test_validate)
{
	zassert_ok(onie_tlvinfo_validate(image_slt, sizeof(image_slt)));
	zassert_ok(onie_tlvinfo_validate(image_evb_carry, sizeof(image_evb_carry)));

	/* Bytes after the structure are ignored, as in an EEPROM */
	memset(scratch, 0xff, sizeof(scratch));
	memcpy(scratch, image_slt, sizeof(image_slt));
	zassert_ok(onie_tlvinfo_validate(scratch, sizeof(scratch)));

	zassert_equal(onie_tlvinfo_validate(image_slt, sizeof(image_slt) - 1), -EINVAL);
	zassert_equal(onie_tlvinfo_validate(image_slt, 0), -EINVAL);

	/* Every single bit error in the entries is caught */
	for (size_t i = ONIE_TLVINFO_HEADER_SIZE; i < sizeof(image_slt); i++) {
		scratch[i] ^= 0x10;
		zassert_true(onie_tlvinfo_validate(scratch, sizeof(scratch)) < 0, "byte %zu", i);
		scratch[i] ^= 0x10;
	}

	/* A wrong value with the layout intact is a CRC error */
	scratch[30] ^= 0x01;
	zassert_equal(onie_tlvinfo_validate(scratch, sizeof(scratch)), -EBADMSG);
}

ZTEST(onie_tlvinfo, test_validate_layout)
{
	/* The smallest structure: only the CRC-32 entry */
	build_start();
	build_end();
	zassert_equal(scratch_len, ONIE_TLVINFO_HEADER_SIZE + CRC_ENTRY_SIZE);
	zassert_ok(onie_tlvinfo_validate(scratch, scratch_len));

	/* An entry that runs past the end */
	build_start();
	build_add(ONIE_TLVINFO_SERIAL_NUMBER, "ABC", 3);
	build_end();
	zassert_ok(onie_tlvinfo_validate(scratch, scratch_len));
	scratch[ONIE_TLVINFO_HEADER_SIZE + 1] = 200;
	zassert_equal(onie_tlvinfo_validate(scratch, scratch_len), -EINVAL);

	/* No CRC-32 entry */
	build_start();
	build_add(ONIE_TLVINFO_SERIAL_NUMBER, "ABCDEF", 6);
	sys_put_be16(scratch_len - ONIE_TLVINFO_HEADER_SIZE, &scratch[9]);
	zassert_equal(onie_tlvinfo_validate(scratch, scratch_len), -EINVAL);

	/* One byte left over, too few for an entry */
	build_start();
	build_add(ONIE_TLVINFO_SERIAL_NUMBER, "ABCDE", 5);
	scratch[scratch_len++] = ONIE_TLVINFO_CRC32;
	sys_put_be16(scratch_len - ONIE_TLVINFO_HEADER_SIZE, &scratch[9]);
	zassert_equal(onie_tlvinfo_validate(scratch, scratch_len), -EINVAL);

	/* A CRC-32 entry that is not the last one */
	build_start();
	build_end();
	build_add(ONIE_TLVINFO_SERIAL_NUMBER, "ABC", 3);
	sys_put_be16(scratch_len - ONIE_TLVINFO_HEADER_SIZE, &scratch[9]);
	zassert_equal(onie_tlvinfo_validate(scratch, scratch_len), -EINVAL);

	/* A CRC-32 entry of the wrong size */
	build_start();
	build_add(ONIE_TLVINFO_CRC32, "ABCDE", 5);
	sys_put_be16(scratch_len - ONIE_TLVINFO_HEADER_SIZE, &scratch[9]);
	zassert_equal(onie_tlvinfo_validate(scratch, scratch_len), -EINVAL);

	/* The largest structure */
	build_start();
	while (scratch_len + ENTRY_HEADER_SIZE + ONIE_TLVINFO_MAX_VALUE_SIZE + CRC_ENTRY_SIZE <=
	       ONIE_TLVINFO_MAX_SIZE) {
		build_add(ONIE_TLVINFO_VENDOR_EXTENSION, scratch, ONIE_TLVINFO_MAX_VALUE_SIZE);
	}
	build_add(ONIE_TLVINFO_VENDOR_EXTENSION, scratch,
		  ONIE_TLVINFO_MAX_SIZE - CRC_ENTRY_SIZE - ENTRY_HEADER_SIZE - scratch_len);
	build_end();
	zassert_equal(scratch_len, ONIE_TLVINFO_MAX_SIZE);
	zassert_ok(onie_tlvinfo_validate(scratch, scratch_len));
}

ZTEST(onie_tlvinfo, test_next)
{
	static const uint8_t types[] = {
		ONIE_TLVINFO_PRODUCT_NAME,     ONIE_TLVINFO_SERIAL_NUMBER,
		ONIE_TLVINFO_MAC_BASE,         ONIE_TLVINFO_MANUFACTURE_DATE,
		ONIE_TLVINFO_LABEL_REVISION,   ONIE_TLVINFO_PLATFORM_NAME,
		ONIE_TLVINFO_NUM_MACS,         ONIE_TLVINFO_VENDOR,
		ONIE_TLVINFO_VENDOR_EXTENSION, ONIE_TLVINFO_CRC32,
	};
	struct onie_tlvinfo_entry entry = {0};
	size_t count = 0;

	while (onie_tlvinfo_next(image_slt, &entry) == 0) {
		zassert_true(count < ARRAY_SIZE(types));
		zassert_equal(entry.type, types[count]);
		count++;
	}

	zassert_equal(count, ARRAY_SIZE(types));
	zassert_equal(entry.value + entry.len, image_slt + sizeof(image_slt));
	zassert_equal(onie_tlvinfo_next(image_slt, &entry), -ENOENT);
}

ZTEST(onie_tlvinfo, test_find)
{
	struct onie_tlvinfo_entry entry;

	zassert_ok(onie_tlvinfo_find(image_slt, ONIE_TLVINFO_SERIAL_NUMBER, &entry));
	zassert_equal(entry.type, ONIE_TLVINFO_SERIAL_NUMBER);
	zassert_equal(entry.len, 7);
	zassert_mem_equal(entry.value, "ATL0001", 7);

	zassert_ok(onie_tlvinfo_find(image_slt, ONIE_TLVINFO_VENDOR_EXTENSION, &entry));
	zassert_equal(onie_tlvinfo_enterprise(&entry), 32473);

	zassert_ok(onie_tlvinfo_find(image_slt, ONIE_TLVINFO_SERIAL_NUMBER, &entry));
	zassert_equal(onie_tlvinfo_enterprise(&entry), 0);

	zassert_equal(onie_tlvinfo_find(image_slt, ONIE_TLVINFO_PART_NUMBER, &entry), -ENOENT);

	/* A Vendor Extension entry too short for an enterprise number */
	build_start();
	build_add(ONIE_TLVINFO_VENDOR_EXTENSION, "\x00\x00\x7e", 3);
	build_end();
	zassert_ok(onie_tlvinfo_find(scratch, ONIE_TLVINFO_VENDOR_EXTENSION, &entry));
	zassert_equal(onie_tlvinfo_enterprise(&entry), 0);
}

ZTEST(onie_tlvinfo, test_get_string)
{
	char str[16];

	zassert_equal(onie_tlvinfo_get_string(image_slt, ONIE_TLVINFO_SERIAL_NUMBER, str,
					      sizeof(str)), 7);
	zassert_str_equal(str, "ATL0001");

	zassert_equal(onie_tlvinfo_get_string(image_slt, ONIE_TLVINFO_PRODUCT_NAME, str,
					      sizeof(str)), 12);
	zassert_str_equal(str, "Atlantis SLT");

	/* Exactly fits */
	zassert_equal(onie_tlvinfo_get_string(image_slt, ONIE_TLVINFO_SERIAL_NUMBER, str, 8), 7);
	zassert_str_equal(str, "ATL0001");

	/* Cut short, and the bytes after the string are left alone */
	memset(str, 'x', sizeof(str));
	zassert_equal(onie_tlvinfo_get_string(image_slt, ONIE_TLVINFO_SERIAL_NUMBER, str, 4), 7);
	zassert_str_equal(str, "ATL");
	zassert_equal(str[4], 'x');

	zassert_equal(onie_tlvinfo_get_string(image_slt, ONIE_TLVINFO_SERIAL_NUMBER, str, 1), 7);
	zassert_str_equal(str, "");

	strcpy(str, "old");
	zassert_equal(onie_tlvinfo_get_string(image_slt, ONIE_TLVINFO_PART_NUMBER, str,
					      sizeof(str)), -ENOENT);
	zassert_str_equal(str, "");
}

ZTEST(onie_tlvinfo, test_mac)
{
	static const uint8_t first[] = {0x20, 0x8c, 0x47, 0x00, 0x01, 0x00};
	static const uint8_t third[] = {0x20, 0x8c, 0x47, 0x00, 0x01, 0x02};
	static const uint8_t carry[] = {0x20, 0x8c, 0x47, 0x00, 0x02, 0x01};
	uint8_t mac[ONIE_TLVINFO_MAC_SIZE + 1];

	zassert_equal(onie_tlvinfo_mac_count(image_slt), 3);

	mac[ONIE_TLVINFO_MAC_SIZE] = 0xa5;
	zassert_ok(onie_tlvinfo_mac(image_slt, 0, mac));
	zassert_mem_equal(mac, first, sizeof(first));
	zassert_ok(onie_tlvinfo_mac(image_slt, 2, mac));
	zassert_mem_equal(mac, third, sizeof(third));
	zassert_equal(mac[ONIE_TLVINFO_MAC_SIZE], 0xa5);

	memset(mac, 0, sizeof(mac));
	zassert_equal(onie_tlvinfo_mac(image_slt, 3, mac), -ERANGE);
	zassert_equal(mac[0], 0, "mac was written on failure");

	/* The base ends in 01:FF, so the count carries into the next byte */
	zassert_ok(onie_tlvinfo_mac(image_evb_carry, 2, mac));
	zassert_mem_equal(mac, carry, sizeof(carry));
}

ZTEST(onie_tlvinfo, test_mac_odd)
{
	static const uint8_t base[] = {0x20, 0x8c, 0x47, 0xff, 0xff, 0xfe};
	static const uint8_t last[] = {0x20, 0x8c, 0x47, 0xff, 0xff, 0xff};
	static const uint8_t group[] = {0x21, 0x8c, 0x47, 0x00, 0x01, 0x00};
	static const uint8_t zero[ONIE_TLVINFO_MAC_SIZE];
	uint8_t mac[ONIE_TLVINFO_MAC_SIZE];

	/* No count entry: there is one address */
	build_macs(base, -1);
	zassert_equal(onie_tlvinfo_mac_count(scratch), 1);
	zassert_ok(onie_tlvinfo_mac(scratch, 0, mac));
	zassert_mem_equal(mac, base, sizeof(base));
	zassert_equal(onie_tlvinfo_mac(scratch, 1, mac), -ERANGE);

	build_macs(base, 0);
	zassert_equal(onie_tlvinfo_mac_count(scratch), 0);
	zassert_equal(onie_tlvinfo_mac(scratch, 0, mac), -ERANGE);

	/* The third address would leave the OUI */
	build_macs(base, 3);
	zassert_equal(onie_tlvinfo_mac_count(scratch), 3);
	zassert_ok(onie_tlvinfo_mac(scratch, 1, mac));
	zassert_mem_equal(mac, last, sizeof(last));
	zassert_equal(onie_tlvinfo_mac(scratch, 2, mac), -ERANGE);

	build_macs(base, 65535);
	zassert_equal(onie_tlvinfo_mac_count(scratch), 65535);

	/* Base addresses no device can use */
	build_macs(group, 3);
	zassert_equal(onie_tlvinfo_mac_count(scratch), 0);
	zassert_equal(onie_tlvinfo_mac(scratch, 0, mac), -ENOENT);

	build_macs(zero, 3);
	zassert_equal(onie_tlvinfo_mac_count(scratch), 0);
	zassert_equal(onie_tlvinfo_mac(scratch, 0, mac), -ENOENT);

	/* A base address entry of the wrong size */
	build_start();
	build_add(ONIE_TLVINFO_MAC_BASE, base, ONIE_TLVINFO_MAC_SIZE - 1);
	build_end();
	zassert_ok(onie_tlvinfo_validate(scratch, scratch_len));
	zassert_equal(onie_tlvinfo_mac_count(scratch), 0);
	zassert_equal(onie_tlvinfo_mac(scratch, 0, mac), -ENOENT);

	/* No base address entry */
	build_start();
	build_end();
	zassert_equal(onie_tlvinfo_mac_count(scratch), 0);
	zassert_equal(onie_tlvinfo_mac(scratch, 0, mac), -ENOENT);
}

ZTEST_SUITE(onie_tlvinfo, NULL, NULL, NULL, NULL, NULL);
