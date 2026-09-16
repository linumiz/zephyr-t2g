/*
 * Copyright (c) 2026 Linumiz
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

#include "ifx_smif.h"

static int ifx_smif_init(const struct device *dev)
{
	const struct ifx_smif_config *cfg = dev->config;
	struct ifx_smif_data *data = dev->data;
	uint32_t ctl;
	int ret;

	ret = pinctrl_apply_state(cfg->pcfg, PINCTRL_STATE_DEFAULT);
	if (ret < 0) {
		return ret;
	}

	k_sem_init(&data->lock, 1, 1);

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
	uint32_t ctl2 = FIELD_PREP(IFX_SMIF_CTL2_DLL_SPEED_MSK, cfg->dll_speed) |
			FIELD_PREP(IFX_SMIF_CTL2_MDL_TAP_SEL_MSK, cfg->mdl_tap) |
			FIELD_PREP(IFX_SMIF_CTL2_RX_CAPTURE_MODE_MSK, IFX_SMIF_RX_CAPTURE_MODE_DQS) |
			FIELD_PREP(IFX_SMIF_CTL2_RX_CHASE_MARGIN_MSK, IFX_SMIF_RX_CHASE_MARGIN) |
			IFX_SMIF_CTL2_TX_SDR_EXTRA_SETUP;

	ctl = FIELD_PREP(IFX_SMIF_CTL_DESELECT_DELAY_MSK, cfg->deselect_delay) |
	      FIELD_PREP(IFX_SMIF_CTL_SELECT_SETUP_MSK, IFX_SMIF_SELECT_DELAY) |
	      FIELD_PREP(IFX_SMIF_CTL_SELECT_HOLD_MSK, IFX_SMIF_SELECT_DELAY);

	sys_write32(0U, cfg->base + IFX_SMIF_CTL);
	sys_write32(ctl2, cfg->base + IFX_SMIF_CTL2);
	sys_write32(ctl | IFX_SMIF_CTL_ENABLED, cfg->base + IFX_SMIF_CTL);

	while ((sys_read32(cfg->base + IFX_SMIF_STATUS) & IFX_SMIF_STATUS_DLL_LOCKED) == 0U) {
	}
#else
	ctl = FIELD_PREP(IFX_SMIF_CTL_CLOCK_IF_RX_SEL_MSK, cfg->rx_clock_select) |
	      FIELD_PREP(IFX_SMIF_CTL_DESELECT_DELAY_MSK, cfg->deselect_delay) |
	      IFX_SMIF_CTL_ENABLED;

	if (cfg->rx_clock_select >= IFX_SMIF_RX_SEL_RWDS) {
		ctl |= IFX_SMIF_CTL_DELAY_TAP_ENABLED | IFX_SMIF_CTL_CLOCK_IF_TX_SEL;
	}

	sys_write32(ctl, cfg->base + IFX_SMIF_CTL);
#endif

	return 0;
}

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
#define IFX_SMIF_CTRL_CFG_FIELDS(node)								\
		.mdl_tap = DT_PROP(node, mdl_tap),						\
		.dll_speed = DT_PROP(node, dll_speed_mode),
#else
#define IFX_SMIF_CTRL_CFG_FIELDS(node)								\
		.rx_clock_select = DT_ENUM_IDX(node, rx_clock_select),
#endif

#define IFX_SMIF_CTRL_DEFINE(node)								\
	PINCTRL_DT_DEFINE(node);								\
	static const struct ifx_smif_config ifx_smif_config_##node = {				\
		.base = DT_REG_ADDR(node),							\
		.pcfg = PINCTRL_DT_DEV_CONFIG_GET(node),					\
		.deselect_delay = DT_PROP(node, deselect_delay),				\
		IFX_SMIF_CTRL_CFG_FIELDS(node)							\
	};											\
	static struct ifx_smif_data ifx_smif_data_##node;					\
	DEVICE_DT_DEFINE(node, ifx_smif_init, NULL, &ifx_smif_data_##node,			\
			 &ifx_smif_config_##node, POST_KERNEL,					\
			 CONFIG_FLASH_INIT_PRIORITY, NULL);

DT_FOREACH_STATUS_OKAY(infineon_smif_v2, IFX_SMIF_CTRL_DEFINE)
DT_FOREACH_STATUS_OKAY(infineon_smif_v4, IFX_SMIF_CTRL_DEFINE)
