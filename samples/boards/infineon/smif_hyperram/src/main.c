/*
 * Copyright (c) 2026 Linumiz
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <string.h>

#define HR_NODE     DT_NODELABEL(hyperram)
#define HR_SIZE     DT_PROP(HR_NODE, size)
#define TEST_OFFSET 0x1000U
#define TEST_LEN    64U

static void dump(const char *tag, const uint8_t *buf, size_t len)
{
	printk("%s:\n", tag);
	for (size_t i = 0; i < len; i += 16U) {
		printk("  %04x:", (unsigned int)i);
		for (size_t j = 0; j < 16U && (i + j) < len; j++) {
			printk(" %02x", buf[i + j]);
		}
		printk("\n");
	}
}

int main(void)
{
	const struct device *hr = DEVICE_DT_GET(HR_NODE);
	const struct flash_parameters *params;
	uint8_t wbuf[TEST_LEN];
	uint8_t rbuf[TEST_LEN];
	int rc;

	printk("\n=== Infineon SMIF HyperRAM test ===\n");

	if (!device_is_ready(hr)) {
		printk("FAIL: hyperram not ready\n");
		return 0;
	}

	params = flash_get_parameters(hr);
	printk("device %s: size 0x%x, write-block %u\n", hr->name, (uint32_t)HR_SIZE,
	       params->write_block_size);

	for (uint32_t i = 0; i < TEST_LEN; i++) {
		wbuf[i] = (uint8_t)(i ^ 0x5AU);
	}

	printk("\n[1] write %u bytes (pattern i ^ 0x5A) @ 0x%x\n", TEST_LEN, (uint32_t)TEST_OFFSET);
	rc = flash_write(hr, TEST_OFFSET, wbuf, TEST_LEN);
	if (rc != 0) {
		printk("FAIL: write (%d)\n", rc);
		return 0;
	}

	memset(rbuf, 0, TEST_LEN);
	rc = flash_read(hr, TEST_OFFSET, rbuf, TEST_LEN);
	if (rc != 0) {
		printk("FAIL: read-after-write (%d)\n", rc);
		return 0;
	}
	dump("read after write", rbuf, TEST_LEN);
	if (memcmp(wbuf, rbuf, TEST_LEN) != 0) {
		printk("FAIL: data mismatch\n");
		for (uint32_t i = 0; i < TEST_LEN; i++) {
			if (wbuf[i] != rbuf[i]) {
				printk("  @%u wrote 0x%02x read 0x%02x\n", i, wbuf[i], rbuf[i]);
			}
		}
		return 0;
	}
	printk("write-read OK: readback matches written pattern\n");

	printk("\n[2] erase must be rejected (HyperRAM cannot be erased)\n");
	rc = flash_erase(hr, TEST_OFFSET, TEST_LEN);
	if (rc != -ENOTSUP) {
		printk("FAIL: erase returned %d, expected -ENOTSUP\n", rc);
		return 0;
	}
	printk("erase -> -ENOTSUP as expected\n");

	printk("\nPASS: HyperRAM write/read verified; erase not supported\n");
	return 0;
}
