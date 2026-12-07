/*
 * SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Board identity from the board EEPROM, in ONIE TlvInfo format.
 *
 * The EEPROM is the wallabmc,vpd-eeprom chosen node. It is read once, at
 * boot or on request, into a copy that the rest of the BMC uses.
 */
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(wallabmc_vpd, LOG_LEVEL_INF);

#include <ctype.h>
#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/eeprom.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include <onie_tlvinfo.h>

#include "vpd.h"

/*
 * The IANA enterprise number of Tenstorrent's Vendor Extension entries.
 * Tenstorrent has no number yet, so this is the one RFC 5612 reserves for
 * documentation.
 */
#define ENTERPRISE_EXAMPLE 32473

/* Vendor Extension layout after the enterprise number: record type, version */
#define RECORD_TYPE_OFFSET     4
#define RECORD_VERSION_OFFSET  5
#define RECORD_PAYLOAD_OFFSET  6
#define RECORD_BOARD_IDENTITY  0x01
#define BOARD_IDENTITY_VERSION 0x01
#define BOARD_IDENTITY_SIZE    6

#define STRING_SIZE 64

static const struct device *const eeprom = DEVICE_DT_GET(DT_CHOSEN(wallabmc_vpd_eeprom));

/* The structure as read, and what has been decoded from it */
static uint8_t tlvinfo[ONIE_TLVINFO_MAX_SIZE];
static bool tlvinfo_valid;
static char serial_number[STRING_SIZE];
static char product_name[STRING_SIZE];
static char vendor[STRING_SIZE];

static K_MUTEX_DEFINE(lock);

/* Read and check the structure that starts at an offset of the EEPROM */
static int read_tlvinfo(off_t offset)
{
	int size;
	int ret;

	ret = eeprom_read(eeprom, offset, tlvinfo, ONIE_TLVINFO_HEADER_SIZE);
	if (ret < 0) {
		return ret;
	}

	size = onie_tlvinfo_size(tlvinfo, ONIE_TLVINFO_HEADER_SIZE);
	if (size < 0) {
		return size;
	}

	if (offset + size > eeprom_get_size(eeprom)) {
		return -EINVAL;
	}

	ret = eeprom_read(eeprom, offset + ONIE_TLVINFO_HEADER_SIZE,
			  &tlvinfo[ONIE_TLVINFO_HEADER_SIZE], size - ONIE_TLVINFO_HEADER_SIZE);
	if (ret < 0) {
		return ret;
	}

	return onie_tlvinfo_validate(tlvinfo, size);
}

/*
 * Keep a text entry as a string. The text goes to logs, the shell and
 * Redfish, so anything that is not printable ASCII is replaced.
 */
static void keep_string(uint8_t type, const char *name, char *str)
{
	int len = onie_tlvinfo_get_string(tlvinfo, type, str, STRING_SIZE);

	if (len >= STRING_SIZE) {
		LOG_WRN("Board EEPROM: %s cut short to %d characters", name, STRING_SIZE - 1);
	}

	for (char *c = str; *c != '\0'; c++) {
		if (!isprint((unsigned char)*c)) {
			*c = '?';
		}
	}
}

static void forget(void)
{
	tlvinfo_valid = false;
	serial_number[0] = '\0';
	product_name[0] = '\0';
	vendor[0] = '\0';
}

int vpd_eeprom_read(void)
{
	static const off_t offsets[] = {
		0,
#if CONFIG_APP_VPD_EEPROM_BACKUP_OFFSET > 0
		CONFIG_APP_VPD_EEPROM_BACKUP_OFFSET,
#endif
	};
	int ret = -ENODEV;

	k_mutex_lock(&lock, K_FOREVER);
	forget();

	if (!device_is_ready(eeprom)) {
		LOG_ERR("Board EEPROM %s is not ready", eeprom->name);
		goto out;
	}

	ARRAY_FOR_EACH(offsets, i) {
		ret = read_tlvinfo(offsets[i]);
		if (ret == 0) {
			if (i > 0) {
				LOG_WRN("Board EEPROM: using the backup copy");
			}
			break;
		}
		LOG_WRN("Board EEPROM: no valid TlvInfo at offset 0x%lx (err=%d)",
			(long)offsets[i], ret);
	}

	if (ret < 0) {
		goto out;
	}

	tlvinfo_valid = true;
	keep_string(ONIE_TLVINFO_SERIAL_NUMBER, "serial number", serial_number);
	keep_string(ONIE_TLVINFO_PRODUCT_NAME, "product name", product_name);
	keep_string(ONIE_TLVINFO_VENDOR, "vendor", vendor);
	LOG_INF("Board EEPROM: %s, serial number %s", product_name, serial_number);

out:
	k_mutex_unlock(&lock);

	return ret;
}

static const char *string_or_null(const char *str)
{
	return str[0] != '\0' ? str : NULL;
}

const char *vpd_serial_number(void)
{
	return string_or_null(serial_number);
}

const char *vpd_product_name(void)
{
	return string_or_null(product_name);
}

const char *vpd_vendor(void)
{
	return string_or_null(vendor);
}

int vpd_bmc_mac(uint8_t *mac)
{
	int ret = -ENOENT;

	k_mutex_lock(&lock, K_FOREVER);
	if (tlvinfo_valid) {
		ret = onie_tlvinfo_mac(tlvinfo, CONFIG_APP_VPD_EEPROM_BMC_MAC_INDEX, mac);
	}
	k_mutex_unlock(&lock);

	return ret;
}

#ifdef CONFIG_SHELL
static const struct {
	uint8_t type;
	const char *name;
} text_entries[] = {
	{ONIE_TLVINFO_PRODUCT_NAME, "product name"},
	{ONIE_TLVINFO_PART_NUMBER, "part number"},
	{ONIE_TLVINFO_SERIAL_NUMBER, "serial number"},
	{ONIE_TLVINFO_MANUFACTURE_DATE, "manufacture date"},
	{ONIE_TLVINFO_LABEL_REVISION, "label revision"},
	{ONIE_TLVINFO_PLATFORM_NAME, "platform name"},
	{ONIE_TLVINFO_ONIE_VERSION, "ONIE version"},
	{ONIE_TLVINFO_MANUFACTURER, "manufacturer"},
	{ONIE_TLVINFO_COUNTRY_CODE, "country code"},
	{ONIE_TLVINFO_VENDOR, "vendor"},
	{ONIE_TLVINFO_DIAG_VERSION, "diag version"},
	{ONIE_TLVINFO_SERVICE_TAG, "service tag"},
};

static void show_text(const struct shell *sh, const char *name,
		      const struct onie_tlvinfo_entry *entry)
{
	char text[ONIE_TLVINFO_MAX_VALUE_SIZE + 1];

	for (size_t i = 0; i < entry->len; i++) {
		text[i] = isprint(entry->value[i]) ? entry->value[i] : '?';
	}
	text[entry->len] = '\0';

	shell_print(sh, "Board %s: %s", name, text);
}

static void show_vendor_extension(const struct shell *sh, const struct onie_tlvinfo_entry *entry)
{
	const uint8_t *payload = &entry->value[RECORD_PAYLOAD_OFFSET];

	if (onie_tlvinfo_enterprise(entry) == ENTERPRISE_EXAMPLE &&
	    entry->len == RECORD_PAYLOAD_OFFSET + BOARD_IDENTITY_SIZE &&
	    entry->value[RECORD_TYPE_OFFSET] == RECORD_BOARD_IDENTITY &&
	    entry->value[RECORD_VERSION_OFFSET] == BOARD_IDENTITY_VERSION) {
		shell_print(sh, "Board ID: 0x%04x, PCB revision %u, BOM revision %u, variant %u",
			    sys_get_be16(payload), payload[2], payload[3], payload[4]);
		return;
	}

	shell_print(sh, "Board vendor extension: enterprise %u, %u bytes",
		    onie_tlvinfo_enterprise(entry), entry->len);
}

static void show_entry(const struct shell *sh, const struct onie_tlvinfo_entry *entry)
{
	ARRAY_FOR_EACH(text_entries, i) {
		if (text_entries[i].type == entry->type) {
			show_text(sh, text_entries[i].name, entry);
			return;
		}
	}

	switch (entry->type) {
	case ONIE_TLVINFO_MAC_BASE:
	case ONIE_TLVINFO_NUM_MACS:
	case ONIE_TLVINFO_CRC32:
		/* The MAC addresses are shown together, after the entries */
		break;
	case ONIE_TLVINFO_DEVICE_VERSION:
		if (entry->len == 1) {
			shell_print(sh, "Board device version: %u", entry->value[0]);
		}
		break;
	case ONIE_TLVINFO_VENDOR_EXTENSION:
		show_vendor_extension(sh, entry);
		break;
	default:
		shell_print(sh, "Board entry 0x%02x: %u bytes", entry->type, entry->len);
		break;
	}
}

void vpd_eeprom_show(const struct shell *sh)
{
	struct onie_tlvinfo_entry entry = {0};
	uint8_t mac[ONIE_TLVINFO_MAC_SIZE];
	unsigned int macs;

	k_mutex_lock(&lock, K_FOREVER);

	if (!tlvinfo_valid) {
		shell_print(sh, "Board EEPROM: no valid data");
		goto out;
	}

	while (onie_tlvinfo_next(tlvinfo, &entry) == 0) {
		show_entry(sh, &entry);
	}

	macs = onie_tlvinfo_mac_count(tlvinfo);
	for (unsigned int i = 0; i < macs; i++) {
		if (onie_tlvinfo_mac(tlvinfo, i, mac) < 0) {
			break;
		}
		shell_print(sh, "Board MAC address %u: %02x:%02x:%02x:%02x:%02x:%02x%s", i,
			    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
			    i == CONFIG_APP_VPD_EEPROM_BMC_MAC_INDEX ? " (BMC)" : "");
	}

out:
	k_mutex_unlock(&lock);
}
#endif /* CONFIG_SHELL */
