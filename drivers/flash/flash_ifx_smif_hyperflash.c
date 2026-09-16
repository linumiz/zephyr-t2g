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

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_hyperflash)

#define IFX_HF_UNLOCK_ADDR1	0x555U
#define IFX_HF_UNLOCK_ADDR2	0x2AAU
#define IFX_HF_UNLOCK_DATA1	0xAAU
#define IFX_HF_UNLOCK_DATA2	0x55U
#define IFX_HF_CMD_PROGRAM	0xA0U
#define IFX_HF_CMD_ERASE	0x80U
#define IFX_HF_CMD_SECTOR	0x30U
#define IFX_HF_CMD_STATUS	0x70U
#define IFX_HF_CMD_CLEAR	0x71U
#define IFX_HF_CMD_RESET	0xF0U
#define IFX_HF_SR_DRB		BIT(7)
#define IFX_HF_SR_ESB		BIT(5)
#define IFX_HF_SR_PSB		BIT(4)

static void ifx_smif_hb_cmd(const struct ifx_smif_hb_config *cfg, uint32_t waddr, uint16_t data)
{
	const struct ifx_smif_config *ctrl_cfg = cfg->ctrl->config;
	mem_addr_t base = ctrl_cfg->base;
	uint8_t ss = BIT(cfg->cs);

	ifx_smif_hb_ca(base, ss, 0U, waddr);

	ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX_COUNT, 0U, IFX_SMIF_WIDTH_OCTAL,
						  true, 0U, true));

	ifx_smif_fifo_write16(base, data);
}

static int ifx_smif_hb_wait_ready(const struct ifx_smif_hb_config *cfg)
{
	uint16_t sr;

	do {
		ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR1, IFX_HF_CMD_STATUS);
		ifx_smif_hb_read(cfg, 0U, &sr, 1U);

		if ((sr & IFX_HF_SR_DRB) != 0U) {
			if ((sr & (IFX_HF_SR_ESB | IFX_HF_SR_PSB)) != 0U) {
				ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR1, IFX_HF_CMD_CLEAR);
				return -EIO;
			}

			return 0;
		}
	} while (true);
}

static int ifx_smif_hb_program_word(const struct ifx_smif_hb_config *cfg, uint32_t waddr,
				    uint16_t data)
{
	ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR1, IFX_HF_UNLOCK_DATA1);
	ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR2, IFX_HF_UNLOCK_DATA2);
	ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR1, IFX_HF_CMD_PROGRAM);
	ifx_smif_hb_cmd(cfg, waddr, data);

	return ifx_smif_hb_wait_ready(cfg);
}

static int ifx_smif_hb_erase_sector(const struct ifx_smif_hb_config *cfg, uint32_t waddr)
{
	ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR1, IFX_HF_UNLOCK_DATA1);
	ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR2, IFX_HF_UNLOCK_DATA2);
	ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR1, IFX_HF_CMD_ERASE);
	ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR1, IFX_HF_UNLOCK_DATA1);
	ifx_smif_hb_cmd(cfg, IFX_HF_UNLOCK_ADDR2, IFX_HF_UNLOCK_DATA2);
	ifx_smif_hb_cmd(cfg, waddr, IFX_HF_CMD_SECTOR);

	return ifx_smif_hb_wait_ready(cfg);
}

static int ifx_smif_hb_flash_write(const struct device *dev, off_t offset, const void *src,
				   size_t len)
{
	const struct ifx_smif_hb_config *cfg = dev->config;
	struct ifx_smif_data *ctrl = cfg->ctrl->data;
	const uint8_t *in = src;
	uint32_t byte = (uint32_t)offset;
	size_t rem = len;
	int ret;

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
		uint16_t word = (uint16_t)in[0] | ((uint16_t)in[1] << 8);

		ret = ifx_smif_hb_program_word(cfg, byte >> 1, word);
		if (ret != 0) {
			k_sem_give(&ctrl->lock);
			return ret;
		}

		in += 2U;
		byte += 2U;
		rem -= 2U;
	}

	k_sem_give(&ctrl->lock);

	return 0;
}

static int ifx_smif_hb_flash_erase(const struct device *dev, off_t offset, size_t size)
{
	const struct ifx_smif_hb_config *cfg = dev->config;
	struct ifx_smif_data *ctrl = cfg->ctrl->data;
	uint32_t byte = (uint32_t)offset;
	size_t rem = size;
	int ret;

	if (offset < 0 || (size_t)offset + size > cfg->size) {
		return -EINVAL;
	}
	if ((byte % cfg->erase_size) != 0U || (size % cfg->erase_size) != 0U) {
		return -EINVAL;
	}
	if (size == 0U) {
		return 0;
	}

	k_sem_take(&ctrl->lock, K_FOREVER);

	while (rem > 0U) {
		ret = ifx_smif_hb_erase_sector(cfg, byte >> 1);
		if (ret != 0) {
			k_sem_give(&ctrl->lock);
			return ret;
		}

		byte += cfg->erase_size;
		rem -= cfg->erase_size;
	}

	k_sem_give(&ctrl->lock);

	return 0;
}

static int ifx_smif_hb_flash_init(const struct device *dev)
{
	const struct ifx_smif_hb_config *cfg = dev->config;
	int ret;

	ret = ifx_smif_hb_enable(cfg);
	if (ret != 0) {
		return ret;
	}

	ifx_smif_hb_cmd(cfg, 0U, IFX_HF_CMD_RESET);

	return 0;
}

static DEVICE_API(flash, ifx_smif_hb_flash_api) = {
	.read = ifx_smif_hb_read_bytes,
	.write = ifx_smif_hb_flash_write,
	.erase = ifx_smif_hb_flash_erase,
	.get_parameters = ifx_smif_hb_get_parameters,
#if defined(CONFIG_FLASH_PAGE_LAYOUT)
	.page_layout = ifx_smif_hb_page_layout,
#endif
};

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
#define IFX_SMIF_HB_V4_FIELDS(node)								\
		.sdl_tap = DT_PROP(node, sdl_tap),
#else
#define IFX_SMIF_HB_V4_FIELDS(node)
#endif

#define IFX_SMIF_HB_FLASH_DEFINE(node)								\
	static const struct ifx_smif_hb_config ifx_smif_hb_config_##node = {			\
		.ctrl = DEVICE_DT_GET(DT_PARENT(node)),						\
		.cs = DT_REG_ADDR(node),							\
		.data_select = DT_PROP(node, data_select),					\
		.read_latency = DT_PROP(node, read_latency),					\
		IFX_SMIF_HB_V4_FIELDS(node)							\
		.size = DT_PROP(node, size),							\
		.erase_size = DT_PROP(node, erase_block_size),					\
		.params = {									\
			.write_block_size = DT_PROP(node, write_block_size),			\
			.erase_value = 0xFF,							\
		},										\
		IF_ENABLED(CONFIG_FLASH_PAGE_LAYOUT,						\
			   (.layout = {								\
				    .pages_count = DT_PROP(node, size) /			\
						   DT_PROP(node, erase_block_size),		\
				    .pages_size = DT_PROP(node, erase_block_size),		\
			    },))								\
	};											\
	DEVICE_DT_DEFINE(node, ifx_smif_hb_flash_init, NULL, NULL,				\
			 &ifx_smif_hb_config_##node, POST_KERNEL,				\
			 CONFIG_FLASH_INIT_PRIORITY, &ifx_smif_hb_flash_api);

DT_FOREACH_STATUS_OKAY(infineon_smif_hyperflash, IFX_SMIF_HB_FLASH_DEFINE)

#endif /* infineon_smif_hyperflash */
