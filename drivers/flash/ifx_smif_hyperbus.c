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
#include <string.h>

#include "ifx_smif.h"
#include "ifx_smif_hyperbus.h"

static void ifx_smif_hb_recover(mem_addr_t base)
{
	uint32_t ctl = sys_read32(base + IFX_SMIF_CTL);

	sys_write32(ctl & ~IFX_SMIF_CTL_ENABLED, base + IFX_SMIF_CTL);
	sys_write32(ctl | IFX_SMIF_CTL_ENABLED, base + IFX_SMIF_CTL);
}

void ifx_smif_hb_ca(mem_addr_t base, uint8_t ss, uint8_t head, uint32_t waddr)
{
	uint8_t ca[IFX_SMIF_HB_CA_BYTES];

	ifx_smif_hb_recover(base);

	ca[0] = head | (uint8_t)((waddr >> 27) & 0x1FU);
	ca[1] = (uint8_t)(waddr >> 19);
	ca[2] = (uint8_t)(waddr >> 11);
	ca[3] = (uint8_t)(waddr >> 3);
	ca[4] = 0U;
	ca[5] = (uint8_t)(waddr & 0x7U);

	for (uint8_t i = 0U; i < IFX_SMIF_HB_CA_BYTES; i += 2U) {
		ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX, ss, IFX_SMIF_WIDTH_OCTAL,
							  true, ((uint16_t)ca[i] << 8) | ca[i + 1U],
							  false));
	}
}

void ifx_smif_hb_read(const struct ifx_smif_hb_config *cfg, uint32_t waddr, uint16_t *dst,
		      size_t nwords)
{
	const struct ifx_smif_config *ctrl_cfg = cfg->ctrl->config;
	mem_addr_t base = ctrl_cfg->base;
	uint8_t ss = BIT(cfg->cs);

	ifx_smif_hb_ca(base, ss, IFX_SMIF_HB_READ | IFX_SMIF_HB_BURST_LINEAR, waddr);

	ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_DUMMY, 0U, IFX_SMIF_WIDTH_OCTAL, true,
						  cfg->read_latency - 2U, false) |
				IFX_SMIF_CMD_DUMMY_RWDS);

	ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_RX_COUNT, 0U, IFX_SMIF_WIDTH_OCTAL,
						  true, (uint16_t)(nwords - 1U), true));

	for (size_t i = 0U; i < nwords; i++) {
		dst[i] = ifx_smif_fifo_read16(base);
	}
}

int ifx_smif_hb_read_bytes(const struct device *dev, off_t offset, void *dst, size_t len)
{
	const struct ifx_smif_hb_config *cfg = dev->config;
	struct ifx_smif_data *ctrl = cfg->ctrl->data;
	uint8_t *out = dst;
	uint32_t byte = (uint32_t)offset;
	size_t rem = len;
	uint16_t word;

	if (offset < 0 || (size_t)offset + len > cfg->size) {
		return -EINVAL;
	}
	if (len == 0U) {
		return 0;
	}

	k_sem_take(&ctrl->lock, K_FOREVER);

	if ((byte & 1U) != 0U) {
		ifx_smif_hb_read(cfg, byte >> 1, &word, 1U);
		*out++ = (uint8_t)(word >> 8);
		byte++;
		rem--;
	}

	while (rem >= 2U) {
		uint16_t chunk[IFX_SMIF_HB_CHUNK_WORDS];
		size_t nwords = MIN(rem / 2U, IFX_SMIF_HB_CHUNK_WORDS);

		ifx_smif_hb_read(cfg, byte >> 1, chunk, nwords);
		memcpy(out, chunk, nwords * 2U);

		out += nwords * 2U;
		byte += nwords * 2U;
		rem -= nwords * 2U;
	}

	if (rem != 0U) {
		ifx_smif_hb_read(cfg, byte >> 1, &word, 1U);
		*out = (uint8_t)(word & 0xFFU);
	}

	k_sem_give(&ctrl->lock);

	return 0;
}

const struct flash_parameters *ifx_smif_hb_get_parameters(const struct device *dev)
{
	const struct ifx_smif_hb_config *cfg = dev->config;

	return &cfg->params;
}

#if defined(CONFIG_FLASH_PAGE_LAYOUT) && DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_hyperflash)
void ifx_smif_hb_page_layout(const struct device *dev,
			     const struct flash_pages_layout **layout, size_t *layout_size)
{
	const struct ifx_smif_hb_config *cfg = dev->config;

	*layout = &cfg->layout;
	*layout_size = 1U;
}
#endif

int ifx_smif_hb_enable(const struct ifx_smif_hb_config *cfg)
{
	const struct ifx_smif_config *ctrl_cfg;
	mem_addr_t dev_ctl;

	if (!device_is_ready(cfg->ctrl)) {
		return -ENODEV;
	}

	ctrl_cfg = cfg->ctrl->config;
	dev_ctl = ctrl_cfg->base + IFX_SMIF_DEVICE_BASE + (cfg->cs * IFX_SMIF_DEVICE_STRIDE);

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
	sys_write32(IFX_SMIF_RX_CAP_DDR_PIPELINE |
		    FIELD_PREP(IFX_SMIF_RX_CAP_NEG_SDL_MSK, cfg->sdl_tap) |
		    FIELD_PREP(IFX_SMIF_RX_CAP_POS_SDL_MSK, cfg->sdl_tap),
		    dev_ctl + IFX_SMIF_DEVICE_RX_CAPTURE_CFG);
#endif

	sys_write32(IFX_SMIF_DEVICE_CTL_WR_EN |
		    FIELD_PREP(IFX_SMIF_DEVICE_CTL_DATA_SEL_MSK, cfg->data_select) |
		    IFX_SMIF_DEVICE_CTL_ENABLED, dev_ctl);

	return 0;
}


