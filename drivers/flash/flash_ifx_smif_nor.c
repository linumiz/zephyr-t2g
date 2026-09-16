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

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_nor_flash)

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
#define IFX_SMIF_OPI		true
#define IFX_SMIF_CMD_WIDTH	IFX_SMIF_WIDTH_OCTAL
#else
#define IFX_SMIF_OPI		false
#define IFX_SMIF_CMD_WIDTH	IFX_SMIF_WIDTH_SINGLE
#endif

struct ifx_smif_op {
	uint8_t opcode;
	uint8_t opcode_width;
	uint8_t addr_width;
	uint8_t mode;
	uint8_t mode_width;
	uint8_t data_width;
	uint8_t addr_len;
	uint8_t mode_len;
	uint8_t dummy_cycles;
	bool ddr;
	bool opi;
	uint32_t addr;
	const uint8_t *tx;
	uint8_t *rx;
	size_t len;
};

struct ifx_smif_flash_config {
	const struct device *ctrl;
	uint8_t cs;
	uint8_t data_select;
	uint8_t addr_bytes;
	uint8_t read_opcode;
	uint8_t read_addr_width;
	uint8_t read_mode;
	uint8_t read_mode_width;
	uint8_t read_mode_len;
	uint8_t read_data_width;
	uint8_t read_dummy_cycles;
	uint8_t wren_opcode;
	uint8_t program_opcode;
	uint8_t program_addr_width;
	uint8_t program_data_width;
	uint8_t erase_opcode;
	uint8_t status_opcode;
	uint8_t status_dummy_cycles;
	uint8_t busy_mask;
	uint8_t error_mask;
	uint8_t clear_status_opcode;
	uint8_t qe_read_opcode;
	uint8_t qe_write_opcode;
	uint8_t qe_bit;
	uint8_t qe_write_size;
#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
	uint8_t octal_enable_opcode;
	uint32_t octal_enable_addr;
	uint8_t octal_enable_value;
	uint8_t sdl_tap;
	bool ddr_swap_bytes;
#endif
	uint32_t size;
	uint32_t erase_size;
	struct flash_parameters params;
#if defined(CONFIG_FLASH_PAGE_LAYOUT)
	struct flash_pages_layout layout;
#endif
};

static void ifx_smif_transfer(const struct device *ctrl, uint8_t cs, const struct ifx_smif_op *op)
{
	const struct ifx_smif_config *cfg = ctrl->config;
	mem_addr_t base = cfg->base;
	uint8_t ss = BIT(cs);
	bool have_data = (op->len > 0U);
	uint16_t opcode = op->opi ? (((uint16_t)op->opcode << 8) | op->opcode) : op->opcode;
	bool last;

	last = (op->addr_len == 0U) && !have_data;
	ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX, ss, op->opcode_width, op->ddr,
						  opcode, last));

	if (op->opi) {
		for (uint8_t i = 0U; i < op->addr_len; i += 2U) {
			uint16_t pair = ((uint16_t)(op->addr >> (8U * (op->addr_len - 1U - i))) << 8) |
					(uint8_t)(op->addr >> (8U * (op->addr_len - 2U - i)));

			last = ((i + 2U) >= op->addr_len) && !have_data;
			ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX, ss, op->addr_width,
								  op->ddr, pair, last));
		}
	} else {
		for (uint8_t i = 0U; i < op->addr_len; i++) {
			uint8_t byte = (uint8_t)(op->addr >> (8U * (op->addr_len - 1U - i)));

			last = ((i + 1U) == op->addr_len) && !have_data;
			ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX, ss, op->addr_width,
								  op->ddr, byte, last));
		}
	}

	if (op->mode_len > 0U) {
		ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX, ss, op->mode_width, op->ddr,
							  op->mode, false));
	}

	if (op->dummy_cycles > 0U) {
		uint32_t dummy = ifx_smif_cmd_word(IFX_SMIF_MODE_DUMMY, 0U, op->data_width, op->ddr,
						   op->dummy_cycles - 1U, false);

		if (op->opi && op->rx != NULL) {
			dummy |= IFX_SMIF_CMD_DUMMY_RWDS;
		}

		ifx_smif_push_cmd(base, dummy);
	}

	if (!have_data) {
		return;
	}

	if (op->opi) {
		size_t nwords = (op->len + 1U) / 2U;

		if (op->tx != NULL) {
			ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX_COUNT, 0U,
								  op->data_width, op->ddr,
								  (uint16_t)(nwords - 1U), true));

			for (size_t i = 0U; i < nwords; i++) {
				uint16_t word = op->tx[2U * i] | 0xFF00U;

				if ((2U * i + 1U) < op->len) {
					word = op->tx[2U * i] | ((uint16_t)op->tx[2U * i + 1U] << 8);
				}
				ifx_smif_fifo_write16(base, word);
			}
		} else {
			ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_RX_COUNT, 0U,
								  op->data_width, op->ddr,
								  (uint16_t)(nwords - 1U), true));

			for (size_t i = 0U; i < nwords; i++) {
				uint16_t word = ifx_smif_fifo_read16(base);

				op->rx[2U * i] = (uint8_t)word;
				if ((2U * i + 1U) < op->len) {
					op->rx[2U * i + 1U] = (uint8_t)(word >> 8);
				}
			}
		}
	} else if (op->tx != NULL) {
		ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_TX_COUNT, 0U, op->data_width,
							  op->ddr, (uint16_t)(op->len - 1U), true));

		for (size_t i = 0U; i < op->len; i++) {
			ifx_smif_wait_space(base, IFX_SMIF_TX_DATA_FIFO_STATUS);
			sys_write32(op->tx[i], base + IFX_SMIF_TX_DATA_FIFO_WR1);
		}
	} else {
		ifx_smif_push_cmd(base, ifx_smif_cmd_word(IFX_SMIF_MODE_RX_COUNT, 0U, op->data_width,
							  op->ddr, (uint16_t)(op->len - 1U), true));

		for (size_t i = 0U; i < op->len; i++) {
			ifx_smif_wait_rx(base);
			op->rx[i] = (uint8_t)sys_read32(base + IFX_SMIF_RX_DATA_FIFO_RD1);
		}
	}
}

static int ifx_smif_flash_read(const struct device *dev, off_t offset, void *dst, size_t len)
{
	const struct ifx_smif_flash_config *cfg = dev->config;
	struct ifx_smif_data *ctrl = cfg->ctrl->data;
	uint8_t *data = dst;
	uint32_t addr = (uint32_t)offset;
	size_t rem = len;

	if (offset < 0 || (size_t)offset + len > cfg->size) {
		return -EINVAL;
	}
	if (len == 0U) {
		return 0;
	}

	k_sem_take(&ctrl->lock, K_FOREVER);

	while (rem > 0U) {
		size_t chunk = MIN(rem, IFX_SMIF_MAX_XFER);
		struct ifx_smif_op op = {
			.opcode = cfg->read_opcode,
			.opcode_width = IFX_SMIF_CMD_WIDTH,
			.addr_width = cfg->read_addr_width,
			.mode = cfg->read_mode,
			.mode_width = cfg->read_mode_width,
			.mode_len = cfg->read_mode_len,
			.data_width = cfg->read_data_width,
			.addr_len = cfg->addr_bytes,
			.dummy_cycles = cfg->read_dummy_cycles,
			.ddr = IFX_SMIF_OPI,
			.opi = IFX_SMIF_OPI,
			.addr = addr,
			.rx = data,
			.len = chunk,
		};

		ifx_smif_transfer(cfg->ctrl, cfg->cs, &op);

		addr += chunk;
		data += chunk;
		rem -= chunk;
	}

	k_sem_give(&ctrl->lock);

	return 0;
}

static int ifx_smif_flash_wait_ready(const struct ifx_smif_flash_config *cfg)
{
	uint8_t status;
	struct ifx_smif_op op = {
		.opcode = cfg->status_opcode,
		.opcode_width = IFX_SMIF_CMD_WIDTH,
		.addr_width = IFX_SMIF_CMD_WIDTH,
		.data_width = IFX_SMIF_CMD_WIDTH,
		.addr_len = IFX_SMIF_OPI ? cfg->addr_bytes : 0U,
		.dummy_cycles = cfg->status_dummy_cycles,
		.ddr = IFX_SMIF_OPI,
		.opi = IFX_SMIF_OPI,
		.addr = 0U,
		.rx = &status,
		.len = 1U,
	};

	do {
		ifx_smif_transfer(cfg->ctrl, cfg->cs, &op);

		if (cfg->error_mask != 0U && (status & cfg->error_mask) != 0U) {
			if (cfg->clear_status_opcode != 0U) {
				struct ifx_smif_op clr = {
					.opcode = cfg->clear_status_opcode,
					.opcode_width = IFX_SMIF_CMD_WIDTH,
					.ddr = IFX_SMIF_OPI,
					.opi = IFX_SMIF_OPI,
				};

				ifx_smif_transfer(cfg->ctrl, cfg->cs, &clr);
			}

			return -EIO;
		}
	} while ((status & cfg->busy_mask) != 0U);

	return 0;
}

static int ifx_smif_flash_write(const struct device *dev, off_t offset, const void *src, size_t len)
{
	const struct ifx_smif_flash_config *cfg = dev->config;
	struct ifx_smif_data *ctrl = cfg->ctrl->data;
	const uint8_t *data = src;
	uint32_t addr = (uint32_t)offset;
	size_t rem = len;
	int ret;

	if (offset < 0 || (size_t)offset + len > cfg->size) {
		return -EINVAL;
	}
	if (len == 0U) {
		return 0;
	}

	k_sem_take(&ctrl->lock, K_FOREVER);

	while (rem > 0U) {
		uint32_t page = cfg->params.write_block_size;
		size_t chunk = page - (addr % page);
		struct ifx_smif_op wren = {
			.opcode = cfg->wren_opcode,
			.opcode_width = IFX_SMIF_CMD_WIDTH,
			.ddr = IFX_SMIF_OPI,
			.opi = IFX_SMIF_OPI,
		};
		struct ifx_smif_op prog = {
			.opcode = cfg->program_opcode,
			.opcode_width = IFX_SMIF_CMD_WIDTH,
			.addr_width = cfg->program_addr_width,
			.data_width = cfg->program_data_width,
			.addr_len = cfg->addr_bytes,
			.ddr = IFX_SMIF_OPI,
			.opi = IFX_SMIF_OPI,
			.addr = addr,
			.tx = data,
		};

		if (chunk > rem) {
			chunk = rem;
		}
		prog.len = chunk;

		ifx_smif_transfer(cfg->ctrl, cfg->cs, &wren);
		ifx_smif_transfer(cfg->ctrl, cfg->cs, &prog);
		ret = ifx_smif_flash_wait_ready(cfg);
		if (ret != 0) {
			k_sem_give(&ctrl->lock);
			return ret;
		}

		addr += chunk;
		data += chunk;
		rem -= chunk;
	}

	k_sem_give(&ctrl->lock);

	return 0;
}

static int ifx_smif_flash_erase(const struct device *dev, off_t offset, size_t size)
{
	const struct ifx_smif_flash_config *cfg = dev->config;
	struct ifx_smif_data *ctrl = cfg->ctrl->data;
	uint32_t addr = (uint32_t)offset;
	size_t rem = size;
	int ret;

	if (offset < 0 || (size_t)offset + size > cfg->size) {
		return -EINVAL;
	}
	if ((addr % cfg->erase_size) != 0U || (size % cfg->erase_size) != 0U) {
		return -EINVAL;
	}
	if (size == 0U) {
		return 0;
	}

	k_sem_take(&ctrl->lock, K_FOREVER);

	while (rem > 0U) {
		struct ifx_smif_op wren = {
			.opcode = cfg->wren_opcode,
			.opcode_width = IFX_SMIF_CMD_WIDTH,
			.ddr = IFX_SMIF_OPI,
			.opi = IFX_SMIF_OPI,
		};
		struct ifx_smif_op er = {
			.opcode = cfg->erase_opcode,
			.opcode_width = IFX_SMIF_CMD_WIDTH,
			.addr_width = IFX_SMIF_CMD_WIDTH,
			.addr_len = cfg->addr_bytes,
			.ddr = IFX_SMIF_OPI,
			.opi = IFX_SMIF_OPI,
			.addr = addr,
		};

		ifx_smif_transfer(cfg->ctrl, cfg->cs, &wren);
		ifx_smif_transfer(cfg->ctrl, cfg->cs, &er);
		ret = ifx_smif_flash_wait_ready(cfg);
		if (ret != 0) {
			k_sem_give(&ctrl->lock);
			return ret;
		}

		addr += cfg->erase_size;
		rem -= cfg->erase_size;
	}

	k_sem_give(&ctrl->lock);

	return 0;
}

static const struct flash_parameters *ifx_smif_flash_get_parameters(const struct device *dev)
{
	const struct ifx_smif_flash_config *cfg = dev->config;

	return &cfg->params;
}

#if defined(CONFIG_FLASH_PAGE_LAYOUT)
static void ifx_smif_flash_page_layout(const struct device *dev,
				       const struct flash_pages_layout **layout,
				       size_t *layout_size)
{
	const struct ifx_smif_flash_config *cfg = dev->config;

	*layout = &cfg->layout;
	*layout_size = 1U;
}
#endif

#define IFX_SMIF_RESET_ENABLE	   0x66U
#define IFX_SMIF_RESET		   0x99U
#define IFX_SMIF_RESET_RECOVERY_US 500U

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
static void ifx_smif_flash_reset(const struct ifx_smif_flash_config *cfg, uint8_t opcode_width,
				 bool opi)
{
	struct ifx_smif_op rsten = {
		.opcode = IFX_SMIF_RESET_ENABLE,
		.opcode_width = opcode_width,
		.ddr = opi,
		.opi = opi,
	};
	struct ifx_smif_op reset = {
		.opcode = IFX_SMIF_RESET,
		.opcode_width = opcode_width,
		.ddr = opi,
		.opi = opi,
	};

	ifx_smif_transfer(cfg->ctrl, cfg->cs, &rsten);
	ifx_smif_transfer(cfg->ctrl, cfg->cs, &reset);
}

static void ifx_smif_flash_octal_enable(const struct ifx_smif_flash_config *cfg)
{
	uint8_t value = cfg->octal_enable_value;
	struct ifx_smif_op wren = {
		.opcode = cfg->wren_opcode,
		.opcode_width = IFX_SMIF_WIDTH_SINGLE,
	};
	struct ifx_smif_op wrar = {
		.opcode = cfg->octal_enable_opcode,
		.opcode_width = IFX_SMIF_WIDTH_SINGLE,
		.addr_width = IFX_SMIF_WIDTH_SINGLE,
		.data_width = IFX_SMIF_WIDTH_SINGLE,
		.addr_len = 3U,
		.addr = cfg->octal_enable_addr,
		.tx = &value,
		.len = 1U,
	};

	ifx_smif_flash_reset(cfg, IFX_SMIF_WIDTH_OCTAL, true);
	ifx_smif_flash_reset(cfg, IFX_SMIF_WIDTH_SINGLE, false);
	k_busy_wait(IFX_SMIF_RESET_RECOVERY_US);

	ifx_smif_transfer(cfg->ctrl, cfg->cs, &wren);
	ifx_smif_transfer(cfg->ctrl, cfg->cs, &wrar);
}
#else
static bool ifx_smif_flash_needs_quad(const struct ifx_smif_flash_config *cfg)
{
	return (cfg->program_addr_width >= IFX_SMIF_WIDTH_QUAD) ||
	       (cfg->program_data_width >= IFX_SMIF_WIDTH_QUAD) ||
	       (cfg->read_addr_width >= IFX_SMIF_WIDTH_QUAD) ||
	       (cfg->read_mode_width >= IFX_SMIF_WIDTH_QUAD) ||
	       (cfg->read_data_width >= IFX_SMIF_WIDTH_QUAD);
}

static void ifx_smif_flash_quad_enable(const struct ifx_smif_flash_config *cfg)
{
	uint8_t sr[2] = {0};
	uint8_t qe = cfg->qe_write_size - 1U;
	struct ifx_smif_op rd = {
		.opcode_width = IFX_SMIF_WIDTH_SINGLE,
		.data_width = IFX_SMIF_WIDTH_SINGLE,
		.len = 1U,
	};
	struct ifx_smif_op wren = {
		.opcode = cfg->wren_opcode,
		.opcode_width = IFX_SMIF_WIDTH_SINGLE,
	};
	struct ifx_smif_op wr = {
		.opcode = cfg->qe_write_opcode,
		.opcode_width = IFX_SMIF_WIDTH_SINGLE,
		.data_width = IFX_SMIF_WIDTH_SINGLE,
		.tx = sr,
		.len = cfg->qe_write_size,
	};

	if (cfg->qe_write_size == 2U) {
		rd.opcode = cfg->status_opcode;
		rd.rx = &sr[0];
		ifx_smif_transfer(cfg->ctrl, cfg->cs, &rd);
	}

	rd.opcode = cfg->qe_read_opcode;
	rd.rx = &sr[qe];
	ifx_smif_transfer(cfg->ctrl, cfg->cs, &rd);

	if ((sr[qe] & cfg->qe_bit) != 0U) {
		return;
	}

	sr[qe] |= cfg->qe_bit;
	ifx_smif_transfer(cfg->ctrl, cfg->cs, &wren);
	ifx_smif_transfer(cfg->ctrl, cfg->cs, &wr);
	(void)ifx_smif_flash_wait_ready(cfg);
}
#endif

static int ifx_smif_flash_init(const struct device *dev)
{
	const struct ifx_smif_flash_config *cfg = dev->config;
	const struct ifx_smif_config *ctrl_cfg;
	mem_addr_t dev_ctl;

	if (!device_is_ready(cfg->ctrl)) {
		return -ENODEV;
	}

	ctrl_cfg = cfg->ctrl->config;
	dev_ctl = ctrl_cfg->base + IFX_SMIF_DEVICE_BASE + (cfg->cs * IFX_SMIF_DEVICE_STRIDE);

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
	uint32_t rxcap = IFX_SMIF_RX_CAP_DDR_PIPELINE |
			 FIELD_PREP(IFX_SMIF_RX_CAP_NEG_SDL_MSK, cfg->sdl_tap) |
			 FIELD_PREP(IFX_SMIF_RX_CAP_POS_SDL_MSK, cfg->sdl_tap);

	if (cfg->ddr_swap_bytes) {
		rxcap |= IFX_SMIF_RX_CAP_DDR_SWAP_BYTES;
	}
	sys_write32(rxcap, dev_ctl + IFX_SMIF_DEVICE_RX_CAPTURE_CFG);

	sys_write32(IFX_SMIF_DEVICE_CTL_WR_EN |
		    FIELD_PREP(IFX_SMIF_DEVICE_CTL_DATA_SEL_MSK, cfg->data_select) |
		    IFX_SMIF_DEVICE_CTL_ENABLED, dev_ctl);

	ifx_smif_flash_octal_enable(cfg);
#else
	uint32_t val = sys_read32(dev_ctl) & ~IFX_SMIF_DEVICE_CTL_DATA_SEL_MSK;

	val |= FIELD_PREP(IFX_SMIF_DEVICE_CTL_DATA_SEL_MSK, cfg->data_select);
	sys_write32(val, dev_ctl);

	if (cfg->clear_status_opcode != 0U) {
		struct ifx_smif_op clr = {
			.opcode = cfg->clear_status_opcode,
			.opcode_width = IFX_SMIF_WIDTH_SINGLE,
		};

		ifx_smif_transfer(cfg->ctrl, cfg->cs, &clr);
	}

	if (ifx_smif_flash_needs_quad(cfg)) {
		ifx_smif_flash_quad_enable(cfg);
	}
#endif

	return 0;
}

static DEVICE_API(flash, ifx_smif_flash_api) = {
	.read = ifx_smif_flash_read,
	.write = ifx_smif_flash_write,
	.erase = ifx_smif_flash_erase,
	.get_parameters = ifx_smif_flash_get_parameters,
#if defined(CONFIG_FLASH_PAGE_LAYOUT)
	.page_layout = ifx_smif_flash_page_layout,
#endif
};

#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
#define IFX_SMIF_FLASH_V4_FIELDS(node)							\
		.octal_enable_opcode = DT_PROP(node, octal_enable_opcode),		\
		.octal_enable_addr = DT_PROP(node, octal_enable_address),		\
		.octal_enable_value = DT_PROP(node, octal_enable_value),			\
		.sdl_tap = DT_PROP(node, sdl_tap),					\
		.ddr_swap_bytes = DT_PROP(node, ddr_swap_bytes),
#else
#define IFX_SMIF_FLASH_V4_FIELDS(node)
#endif

#define IFX_SMIF_FLASH_DEFINE(node)								\
	static const struct ifx_smif_flash_config ifx_smif_flash_config_##node = {		\
		.ctrl = DEVICE_DT_GET(DT_PARENT(node)),						\
		.cs = DT_REG_ADDR(node),							\
		.data_select = DT_PROP(node, data_select),					\
		.addr_bytes = DT_PROP(node, address_bytes),					\
		.read_opcode = DT_PROP(node, read_opcode),					\
		.read_addr_width = DT_ENUM_IDX(node, read_address_width),			\
		.read_mode = DT_PROP_OR(node, read_mode_byte, 0),				\
		.read_mode_width = DT_ENUM_IDX(node, read_mode_width),				\
		.read_mode_len = DT_NODE_HAS_PROP(node, read_mode_byte),				\
		.read_data_width = DT_ENUM_IDX(node, read_data_width),				\
		.read_dummy_cycles = DT_PROP(node, read_dummy_cycles),				\
		.wren_opcode = DT_PROP(node, write_enable_opcode),				\
		.program_opcode = DT_PROP(node, page_program_opcode),				\
		.program_addr_width = DT_ENUM_IDX(node, write_address_width),			\
		.program_data_width = DT_ENUM_IDX(node, write_data_width),			\
		.erase_opcode = DT_PROP(node, erase_opcode),					\
		.status_opcode = DT_PROP(node, status_read_opcode),				\
		.status_dummy_cycles = DT_PROP(node, status_dummy_cycles),			\
		.busy_mask = DT_PROP(node, status_busy_mask),					\
		.error_mask = DT_PROP(node, status_error_mask),					\
		.clear_status_opcode = DT_PROP(node, clear_status_opcode),			\
		.qe_read_opcode = DT_PROP(node, quad_enable_read_opcode),			\
		.qe_write_opcode = DT_PROP(node, quad_enable_write_opcode),			\
		.qe_bit = DT_PROP(node, quad_enable_bit),					\
		.qe_write_size = DT_PROP(node, quad_enable_write_size),				\
		IFX_SMIF_FLASH_V4_FIELDS(node)							\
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
	DEVICE_DT_DEFINE(node, ifx_smif_flash_init, NULL, NULL,					\
			 &ifx_smif_flash_config_##node, POST_KERNEL,				\
			 CONFIG_FLASH_INIT_PRIORITY, &ifx_smif_flash_api);

DT_FOREACH_STATUS_OKAY(infineon_smif_nor_flash, IFX_SMIF_FLASH_DEFINE)

#endif /* infineon_smif_nor_flash */
