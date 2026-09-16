/*
 * Copyright (c) 2026 Linumiz
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

#include "ifx_smif.h"
#include "ifx_smif_hyperbus.h"

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_hyperram)

static void ifx_smif_hb_write(const struct ifx_smif_hb_config *cfg, uint32_t waddr,
			      const uint16_t *src, size_t nwords)
{
	const struct ifx_smif_config *ctrl_cfg = cfg->ctrl->config;
	mem_addr_t base = ctrl_cfg->base;
	uint8_t ss = BIT(cfg->cs);

	ifx_smif_hb_ca(base, ss, IFX_SMIF_HB_BURST_LINEAR, waddr);

	ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_DUMMY, 0U, IFX_SMIF_WIDTH_OCTAL, true,
						  cfg->read_latency - 2U, false) |
				IFX_SMIF_CMD_DUMMY_WRITE_RWDS);

	ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX_COUNT, 0U, IFX_SMIF_WIDTH_OCTAL,
						  true, (uint16_t)(nwords - 1U), true));

	for (size_t i = 0U; i < nwords; i++) {
		ifx_smif_fifo_write16(base, src[i]);
	}
}

static int ifx_smif_hb_ram_write(const struct device *dev, off_t offset, const void *src, size_t len)
{
	const struct ifx_smif_hb_config *cfg = dev->config;
	struct ifx_smif_data *ctrl = cfg->ctrl->data;
	const uint8_t *in = src;
	uint32_t byte = (uint32_t)offset;
	size_t rem = len;

	if (offset < 0 || (size_t)offset + len > cfg->size) {
		return -EINVAL;
	}
	if (((byte | len) & 1U) != 0U) {
		return -EINVAL;
	}
	if (len == 0U) {
		return 0;
	}

	k_sem_take(&ctrl->lock, K_FOREVER);

	while (rem >= 2U) {
		uint16_t chunk[IFX_SMIF_HB_CHUNK_WORDS];
		size_t nwords = MIN(rem / 2U, IFX_SMIF_HB_CHUNK_WORDS);

		for (size_t i = 0U; i < nwords; i++) {
			chunk[i] = (uint16_t)in[2U * i] | ((uint16_t)in[2U * i + 1U] << 8);
		}

		ifx_smif_hb_write(cfg, byte >> 1, chunk, nwords);

		in += nwords * 2U;
		byte += nwords * 2U;
		rem -= nwords * 2U;
	}

	k_sem_give(&ctrl->lock);

	return 0;
}

static int ifx_smif_hb_ram_erase(const struct device *dev, off_t offset, size_t size)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(offset);
	ARG_UNUSED(size);

	return -ENOTSUP;
}

static int ifx_smif_hb_ram_init(const struct device *dev)
{
	const struct ifx_smif_hb_config *cfg = dev->config;

	return ifx_smif_hb_enable(cfg);
}

static DEVICE_API(flash, ifx_smif_hb_ram_api) = {
	.read = ifx_smif_hb_read_bytes,
	.write = ifx_smif_hb_ram_write,
	.erase = ifx_smif_hb_ram_erase,
	.get_parameters = ifx_smif_hb_get_parameters,
};

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
#define IFX_SMIF_HB_V4_FIELDS(node)								\
		.sdl_tap = DT_PROP(node, sdl_tap),
#else
#define IFX_SMIF_HB_V4_FIELDS(node)
#endif

#define IFX_SMIF_HB_RAM_DEFINE(node)								\
	static const struct ifx_smif_hb_config ifx_smif_hb_config_##node = {			\
		.ctrl = DEVICE_DT_GET(DT_PARENT(node)),						\
		.cs = DT_REG_ADDR(node),							\
		.data_select = DT_PROP(node, data_select),					\
		.read_latency = DT_PROP(node, read_latency),					\
		IFX_SMIF_HB_V4_FIELDS(node)							\
		.size = DT_PROP(node, size),							\
		.params = {									\
			.write_block_size = DT_PROP(node, write_block_size),			\
			.erase_value = 0xFF,							\
			.caps = {								\
				.no_explicit_erase = true,					\
			},									\
		},										\
	};											\
	DEVICE_DT_DEFINE(node, ifx_smif_hb_ram_init, NULL, NULL,				\
			 &ifx_smif_hb_config_##node, POST_KERNEL,				\
			 CONFIG_FLASH_INIT_PRIORITY, &ifx_smif_hb_ram_api);

DT_FOREACH_STATUS_OKAY(infineon_smif_hyperram, IFX_SMIF_HB_RAM_DEFINE)

#endif /* infineon_smif_hyperram */
