/*
 * SPDX-FileCopyrightText: © 2025-2026 Tenstorrent USA, Inc.
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef __VPD_H__
#define __VPD_H__

#include <errno.h>
#include <stdint.h>

#include <zephyr/version.h>

struct shell;

/* Taken from zephyr/kernel/banner.c */
#if defined(BUILD_VERSION) && !IS_EMPTY(BUILD_VERSION)
#define BANNER_VERSION STRINGIFY(BUILD_VERSION)
#else
#define BANNER_VERSION KERNEL_VERSION_STRING
#endif /* BUILD_VERSION */

int get_bmc_uuid_string(const char **str);
int vpd_init(void);

#ifdef CONFIG_APP_VPD_EEPROM
/*
 * Read the board EEPROM, replacing what was read before. Returns a
 * negative errno if it holds no valid data.
 */
int vpd_eeprom_read(void);

/* Text from the board EEPROM, or NULL if it has none */
const char *vpd_serial_number(void);
const char *vpd_product_name(void);
const char *vpd_vendor(void);

/* Get the MAC address the board EEPROM gives the BMC, 6 bytes */
int vpd_bmc_mac(uint8_t *mac);

void vpd_eeprom_show(const struct shell *sh);
#else
static inline const char *vpd_serial_number(void)
{
	return NULL;
}

static inline const char *vpd_product_name(void)
{
	return NULL;
}

static inline const char *vpd_vendor(void)
{
	return NULL;
}

static inline int vpd_bmc_mac(uint8_t *mac)
{
	return -ENOTSUP;
}
#endif /* CONFIG_APP_VPD_EEPROM */

#endif
