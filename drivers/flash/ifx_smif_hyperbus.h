/*
 * Copyright (c) 2026 Linumiz
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_DRIVERS_FLASH_IFX_SMIF_HYPERBUS_H_
#define ZEPHYR_DRIVERS_FLASH_IFX_SMIF_HYPERBUS_H_

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/sys/sys_io.h>
#include <zephyr/sys/util.h>

#include "ifx_smif.h"

#define IFX_SMIF_HB_CA_BYTES	6U
#define IFX_SMIF_HB_READ	BIT(7)
#define IFX_SMIF_HB_TARGET_REG	BIT(6)
#define IFX_SMIF_HB_BURST_LINEAR BIT(5)
#define IFX_SMIF_HB_CHUNK_WORDS	16U

struct ifx_smif_hb_config {
	const struct device *ctrl;
	uint8_t cs;
	uint8_t data_select;
	uint8_t read_latency;
#if DT_HAS_COMPAT_STATUS_OKAY(infineon_smif_v4)
	uint8_t sdl_tap;
#endif
	uint32_t size;
	uint32_t erase_size;
	struct flash_parameters params;
#if defined(CONFIG_FLASH_PAGE_LAYOUT)
	struct flash_pages_layout layout;
#endif
};

void ifx_smif_hb_ca(mem_addr_t base, uint8_t ss, uint8_t head, uint32_t waddr);
void ifx_smif_hb_read(const struct ifx_smif_hb_config *cfg, uint32_t waddr, uint16_t *dst,
		      size_t nwords);
int ifx_smif_hb_read_bytes(const struct device *dev, off_t offset, void *dst, size_t len);
const struct flash_parameters *ifx_smif_hb_get_parameters(const struct device *dev);
int ifx_smif_hb_enable(const struct ifx_smif_hb_config *cfg);
#if defined(CONFIG_FLASH_PAGE_LAYOUT)
void ifx_smif_hb_page_layout(const struct device *dev, const struct flash_pages_layout **layout,
			     size_t *layout_size);
#endif

#endif /* ZEPHYR_DRIVERS_FLASH_IFX_SMIF_HYPERBUS_H_ */
