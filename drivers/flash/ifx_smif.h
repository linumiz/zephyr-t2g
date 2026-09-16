/*
 * Copyright (c) 2026 Linumiz
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_DRIVERS_FLASH_IFX_SMIF_H_
#define ZEPHYR_DRIVERS_FLASH_IFX_SMIF_H_

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

#define IFX_SMIF_CTL			  0x000U
#define IFX_SMIF_CTL_CLOCK_IF_TX_SEL	  BIT(4)
#define IFX_SMIF_CTL_DELAY_TAP_ENABLED	  BIT(8)
#define IFX_SMIF_CTL_CLOCK_IF_RX_SEL_MSK  GENMASK(14, 12)
#define IFX_SMIF_CTL_DESELECT_DELAY_MSK	  GENMASK(18, 16)
#define IFX_SMIF_CTL_SELECT_SETUP_MSK	  GENMASK(21, 20)
#define IFX_SMIF_CTL_SELECT_HOLD_MSK	  GENMASK(23, 22)
#define IFX_SMIF_CTL_ENABLED		  BIT(31)

#define IFX_SMIF_STATUS			  0x004U
#define IFX_SMIF_STATUS_DLL_LOCKED	  BIT(0)

#define IFX_SMIF_CTL2			  0x008U
#define IFX_SMIF_CTL2_DLL_SPEED_MSK	  GENMASK(1, 0)
#define IFX_SMIF_CTL2_MDL_TAP_SEL_MSK	  GENMASK(11, 8)
#define IFX_SMIF_CTL2_RX_CAPTURE_MODE_MSK GENMASK(21, 20)
#define IFX_SMIF_CTL2_RX_CHASE_MARGIN_MSK GENMASK(23, 22)
#define IFX_SMIF_CTL2_TX_SDR_EXTRA_SETUP  BIT(31)

#define IFX_SMIF_RX_SEL_RWDS		  6U
#define IFX_SMIF_RX_CAPTURE_MODE_DQS	  2U
#define IFX_SMIF_RX_CHASE_MARGIN	  2U
#define IFX_SMIF_SELECT_DELAY		  2U

#define IFX_SMIF_DEVICE_BASE		  0x800U
#define IFX_SMIF_DEVICE_STRIDE		  0x80U
#define IFX_SMIF_DEVICE_CTL_WR_EN	  BIT(0)
#define IFX_SMIF_DEVICE_CTL_DATA_SEL_MSK  GENMASK(9, 8)
#define IFX_SMIF_DEVICE_CTL_ENABLED	  BIT(31)

#define IFX_SMIF_DEVICE_RX_CAPTURE_CFG	  0x028U
#define IFX_SMIF_RX_CAP_NEG_SDL_MSK	  GENMASK(3, 0)
#define IFX_SMIF_RX_CAP_POS_SDL_MSK	  GENMASK(7, 4)
#define IFX_SMIF_RX_CAP_DDR_PIPELINE	  BIT(24)
#define IFX_SMIF_RX_CAP_DDR_SWAP_BYTES	  BIT(25)

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
#define IFX_SMIF_TX_CMD_FIFO_STATUS	  0x048U
#define IFX_SMIF_TX_DATA_FIFO_STATUS	  0x088U
#else
#define IFX_SMIF_TX_CMD_FIFO_STATUS	  0x044U
#define IFX_SMIF_TX_DATA_FIFO_STATUS	  0x084U
#endif
#define IFX_SMIF_TX_CMD_FIFO_WR		  0x050U
#define IFX_SMIF_TX_DATA_FIFO_WR1	  0x090U
#define IFX_SMIF_TX_DATA_FIFO_WR2	  0x094U
#define IFX_SMIF_RX_DATA_FIFO_STATUS	  0x0C4U
#define IFX_SMIF_RX_DATA_FIFO_RD1	  0x0D0U
#define IFX_SMIF_RX_DATA_FIFO_RD2	  0x0D4U

#define IFX_SMIF_FIFO_USED_MSK		 GENMASK(3, 0)
#define IFX_SMIF_FIFO_DEPTH		 8U

#define IFX_SMIF_CMD_MODE_MSK		 GENMASK(26, 24)
#define IFX_SMIF_CMD_DUMMY_RWDS		 BIT(23)
#define IFX_SMIF_CMD_DUMMY_WRITE_RWDS	 BIT(21)
#define IFX_SMIF_CMD_SS_MSK		 GENMASK(23, 20)
#define IFX_SMIF_CMD_LAST		 BIT(19)
#define IFX_SMIF_CMD_DATA_RATE		 BIT(18)
#define IFX_SMIF_CMD_WIDTH_MSK		 GENMASK(17, 16)
#define IFX_SMIF_CMD_PAYLOAD_MSK	 GENMASK(15, 0)

#define IFX_SMIF_MODE_TX		 0U
#define IFX_SMIF_MODE_TX_COUNT		 1U
#define IFX_SMIF_MODE_RX_COUNT		 2U
#define IFX_SMIF_MODE_DUMMY		 3U

#define IFX_SMIF_WIDTH_SINGLE		 0U
#define IFX_SMIF_WIDTH_DUAL		 1U
#define IFX_SMIF_WIDTH_QUAD		 2U
#define IFX_SMIF_WIDTH_OCTAL		 3U

#define IFX_SMIF_MAX_XFER		 0x10000U

struct ifx_smif_config {
	mem_addr_t base;
	const struct pinctrl_dev_config *pcfg;
	uint8_t deselect_delay;
#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
	uint8_t mdl_tap;
	uint8_t dll_speed;
#else
	uint8_t rx_clock_select;
#endif
};

struct ifx_smif_data {
	struct k_sem lock;
};

static inline uint32_t ifx_smif_cmd_word(uint8_t mode, uint8_t ss, uint8_t width, bool ddr,
					 uint16_t payload, bool last)
{
	uint32_t word = FIELD_PREP(IFX_SMIF_CMD_MODE_MSK, mode) |
			FIELD_PREP(IFX_SMIF_CMD_SS_MSK, ss) |
			FIELD_PREP(IFX_SMIF_CMD_WIDTH_MSK, width) |
			FIELD_PREP(IFX_SMIF_CMD_PAYLOAD_MSK, payload);

	if (ddr) {
		word |= IFX_SMIF_CMD_DATA_RATE;
	}
	if (last) {
		word |= IFX_SMIF_CMD_LAST;
	}

	return word;
}

static inline void ifx_smif_wait_space(mem_addr_t base, uint32_t status)
{
	while ((sys_read32(base + status) & IFX_SMIF_FIFO_USED_MSK) >= IFX_SMIF_FIFO_DEPTH) {
	}
}

static inline void ifx_smif_wait_rx(mem_addr_t base)
{
	while ((sys_read32(base + IFX_SMIF_RX_DATA_FIFO_STATUS) & IFX_SMIF_FIFO_USED_MSK) == 0U) {
	}
}

static inline void ifx_smif_push_cmd(mem_addr_t base, uint32_t word)
{
	ifx_smif_wait_space(base, IFX_SMIF_TX_CMD_FIFO_STATUS);
	sys_write32(word, base + IFX_SMIF_TX_CMD_FIFO_WR);
}

static inline void ifx_smif_fifo_write16(mem_addr_t base, uint16_t word)
{
	ifx_smif_wait_space(base, IFX_SMIF_TX_DATA_FIFO_STATUS);
	sys_write32(word, base + IFX_SMIF_TX_DATA_FIFO_WR2);
}

static inline uint16_t ifx_smif_fifo_read16(mem_addr_t base)
{
	while ((sys_read32(base + IFX_SMIF_RX_DATA_FIFO_STATUS) & IFX_SMIF_FIFO_USED_MSK) < 2U) {
	}

	return (uint16_t)sys_read32(base + IFX_SMIF_RX_DATA_FIFO_RD2);
}

#endif /* ZEPHYR_DRIVERS_FLASH_IFX_SMIF_H_ */
