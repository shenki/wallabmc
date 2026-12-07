/*
 * SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

#define DT_DRV_COMPAT zephyr_nvmem_onie_tlvinfo

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/eeprom.h>
#include <zephyr/drivers/nvmem_provider/onie_tlvinfo.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/onie_tlvinfo.h>
#include <zephyr/sys/util.h>

LOG_MODULE_REGISTER(nvmem_onie_tlvinfo, CONFIG_NVMEM_PROVIDER_ONIE_TLVINFO_LOG_LEVEL);

/*
 * This device has the EEPROM API, which is how the NVMEM subsystem reads
 * its cells. An offset is not a place in the real EEPROM. It names an entry,
 * and a byte of its value:
 *
 *   bits 0 to 7    the offset into the value
 *   bits 8 to 15   the type code
 *   bits 16 to 23  the index of a MAC address
 */
#define CELL_OFFSET(addr) ((addr) & 0xff)
#define CELL_TYPE(addr)   (((addr) >> 8) & 0xff)
#define CELL_INDEX(addr)  (((addr) >> 16) & 0xff)
#define CELL_MAX_SIZE     0x100
#define ADDRESS_SPACE     0x1000000

struct nvmem_onie_tlvinfo_config {
	const struct device *eeprom;
	const off_t *offsets;
	size_t num_offsets;
};

struct nvmem_onie_tlvinfo_data {
	struct k_mutex lock;
	bool valid;
	uint8_t tlvinfo[ONIE_TLVINFO_MAX_SIZE];
};

/* Read and check the structure that starts at an offset of the EEPROM */
static int read_tlvinfo(const struct device *dev, off_t offset)
{
	const struct nvmem_onie_tlvinfo_config *config = dev->config;
	struct nvmem_onie_tlvinfo_data *data = dev->data;
	size_t eeprom_size = eeprom_get_size(config->eeprom);
	int size;
	int ret;

	if (offset < 0 || (size_t)offset > eeprom_size ||
	    eeprom_size - offset < ONIE_TLVINFO_HEADER_SIZE) {
		return -EINVAL;
	}

	ret = eeprom_read(config->eeprom, offset, data->tlvinfo, ONIE_TLVINFO_HEADER_SIZE);
	if (ret < 0) {
		return ret;
	}

	size = onie_tlvinfo_size(data->tlvinfo, ONIE_TLVINFO_HEADER_SIZE);
	if (size < 0) {
		return size;
	}

	if ((size_t)size > eeprom_size - offset) {
		return -EINVAL;
	}

	ret = eeprom_read(config->eeprom, offset + ONIE_TLVINFO_HEADER_SIZE,
			  &data->tlvinfo[ONIE_TLVINFO_HEADER_SIZE],
			  size - ONIE_TLVINFO_HEADER_SIZE);
	if (ret < 0) {
		return ret;
	}

	return onie_tlvinfo_validate(data->tlvinfo, size);
}

int nvmem_onie_tlvinfo_load(const struct device *dev)
{
	const struct nvmem_onie_tlvinfo_config *config = dev->config;
	struct nvmem_onie_tlvinfo_data *data = dev->data;
	int ret = -ENODATA;

	k_mutex_lock(&data->lock, K_FOREVER);
	data->valid = false;

	if (!device_is_ready(config->eeprom)) {
		LOG_ERR("%s: EEPROM %s is not ready", dev->name, config->eeprom->name);
		ret = -ENODEV;
		goto out;
	}

	for (size_t i = 0; i < config->num_offsets; i++) {
		int err = read_tlvinfo(dev, config->offsets[i]);

		if (err == 0) {
			if (i > 0) {
				LOG_WRN("%s: using the copy at offset 0x%lx", dev->name,
					(long)config->offsets[i]);
			}
			data->valid = true;
			ret = 0;
			break;
		}

		LOG_WRN("%s: no valid TlvInfo at offset 0x%lx (%d)", dev->name,
			(long)config->offsets[i], err);
	}

out:
	k_mutex_unlock(&data->lock);

	return ret;
}

int nvmem_onie_tlvinfo_claim(const struct device *dev, const uint8_t **tlvinfo)
{
	struct nvmem_onie_tlvinfo_data *data = dev->data;

	k_mutex_lock(&data->lock, K_FOREVER);
	if (!data->valid) {
		k_mutex_unlock(&data->lock);
		return -ENODATA;
	}

	*tlvinfo = data->tlvinfo;

	return 0;
}

void nvmem_onie_tlvinfo_release(const struct device *dev)
{
	struct nvmem_onie_tlvinfo_data *data = dev->data;

	k_mutex_unlock(&data->lock);
}

/* Copy part of a value. What the value does not cover reads as zero. */
static void read_value(const uint8_t *value, size_t value_len, size_t off, uint8_t *buf,
		       size_t len)
{
	memset(buf, 0, len);
	if (off < value_len) {
		memcpy(buf, &value[off], MIN(len, value_len - off));
	}
}

static int nvmem_onie_tlvinfo_read(const struct device *dev, off_t addr, void *buf, size_t len)
{
	const uint8_t *tlvinfo;
	uint32_t index;
	uint8_t type;
	size_t off;
	int ret;

	if (addr < 0 || addr >= ADDRESS_SPACE) {
		return -EINVAL;
	}

	off = CELL_OFFSET(addr);
	type = CELL_TYPE(addr);
	index = CELL_INDEX(addr);

	/* A read stays within one entry */
	if (len > CELL_MAX_SIZE - off) {
		return -EINVAL;
	}

	ret = nvmem_onie_tlvinfo_claim(dev, &tlvinfo);
	if (ret < 0) {
		return ret;
	}

	if (type == ONIE_TLVINFO_MAC_BASE) {
		uint8_t mac[ONIE_TLVINFO_MAC_SIZE];

		if (onie_tlvinfo_mac(tlvinfo, index, mac) < 0) {
			ret = -ENODATA;
		} else {
			read_value(mac, sizeof(mac), off, buf, len);
		}
	} else {
		struct onie_tlvinfo_entry entry;

		if (index != 0) {
			ret = -EINVAL;
		} else if (onie_tlvinfo_find(tlvinfo, type, &entry) < 0) {
			ret = -ENODATA;
		} else {
			read_value(entry.value, entry.len, off, buf, len);
		}
	}

	nvmem_onie_tlvinfo_release(dev);

	return ret;
}

static int nvmem_onie_tlvinfo_write(const struct device *dev, off_t addr, const void *buf,
				    size_t len)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(addr);
	ARG_UNUSED(buf);
	ARG_UNUSED(len);

	return -EROFS;
}

static size_t nvmem_onie_tlvinfo_size(const struct device *dev)
{
	ARG_UNUSED(dev);

	return ADDRESS_SPACE;
}

static DEVICE_API(eeprom, nvmem_onie_tlvinfo_api) = {
	.read = nvmem_onie_tlvinfo_read,
	.write = nvmem_onie_tlvinfo_write,
	.size = nvmem_onie_tlvinfo_size,
};

static int nvmem_onie_tlvinfo_init(const struct device *dev)
{
	struct nvmem_onie_tlvinfo_data *data = dev->data;

	k_mutex_init(&data->lock);

	/*
	 * A blank EEPROM is not a failure of this device: its cells then read
	 * as -ENODATA, which lets consumers fall back to a default.
	 */
	(void)nvmem_onie_tlvinfo_load(dev);

	return 0;
}

#define NVMEM_ONIE_TLVINFO_DEFINE(inst)                                                            \
	static const off_t nvmem_onie_tlvinfo_offsets_##inst[] = DT_INST_PROP(inst, offsets);      \
	static const struct nvmem_onie_tlvinfo_config nvmem_onie_tlvinfo_config_##inst = {         \
		.eeprom = DEVICE_DT_GET(DT_INST_PHANDLE(inst, eeprom)),                            \
		.offsets = nvmem_onie_tlvinfo_offsets_##inst,                                      \
		.num_offsets = ARRAY_SIZE(nvmem_onie_tlvinfo_offsets_##inst),                      \
	};                                                                                         \
	static struct nvmem_onie_tlvinfo_data nvmem_onie_tlvinfo_data_##inst;                      \
	DEVICE_DT_INST_DEFINE(inst, nvmem_onie_tlvinfo_init, NULL,                                 \
			      &nvmem_onie_tlvinfo_data_##inst, &nvmem_onie_tlvinfo_config_##inst,  \
			      POST_KERNEL, CONFIG_NVMEM_PROVIDER_ONIE_TLVINFO_INIT_PRIORITY,       \
			      &nvmem_onie_tlvinfo_api);

DT_INST_FOREACH_STATUS_OKAY(NVMEM_ONIE_TLVINFO_DEFINE)
