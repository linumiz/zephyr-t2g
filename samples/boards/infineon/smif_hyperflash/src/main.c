/*
 * Copyright (c) 2026 Linumiz
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <string.h>

#define HF_NODE     DT_NODELABEL(hyperflash)
#define HF_SIZE     DT_PROP(HF_NODE, size)
#define HF_SECTOR   DT_PROP(HF_NODE, erase_block_size)
#define TEST_OFFSET (HF_SIZE - HF_SECTOR)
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
	const struct device *hf = DEVICE_DT_GET(HF_NODE);
	const struct flash_parameters *params;
	uint8_t wbuf[TEST_LEN];
	uint8_t rbuf[TEST_LEN];
	int rc;

	printk("\n=== Infineon SMIF HyperFlash test ===\n");

	if (!device_is_ready(hf)) {
		printk("FAIL: hyperflash not ready\n");
		return 0;
	}

	params = flash_get_parameters(hf);
	printk("device %s: size 0x%x, sector 0x%x, write-block %u\n", hf->name, (uint32_t)HF_SIZE,
	       (uint32_t)HF_SECTOR, params->write_block_size);

	printk("\n[1] erase sector 0x%x @ 0x%x\n", (uint32_t)HF_SECTOR, (uint32_t)TEST_OFFSET);
	rc = flash_erase(hf, TEST_OFFSET, HF_SECTOR);
	if (rc != 0) {
		printk("FAIL: erase (%d)\n", rc);
		return 0;
	}

	memset(rbuf, 0xEE, TEST_LEN);
	rc = flash_read(hf, TEST_OFFSET, rbuf, TEST_LEN);
	if (rc != 0) {
		printk("FAIL: read-after-erase (%d)\n", rc);
		return 0;
	}
	dump("read after erase", rbuf, TEST_LEN);
	for (uint32_t i = 0; i < TEST_LEN; i++) {
		if (rbuf[i] != params->erase_value) {
			printk("FAIL: not blank @%u = 0x%02x (expected 0x%02x)\n", i, rbuf[i],
			       params->erase_value);
			return 0;
		}
	}
	printk("erase-read OK: all bytes 0x%02x\n", params->erase_value);

	for (uint32_t i = 0; i < TEST_LEN; i++) {
		wbuf[i] = (uint8_t)(i ^ 0x5AU);
	}

	printk("\n[2] write %u bytes (pattern i ^ 0x5A) @ 0x%x\n", TEST_LEN, (uint32_t)TEST_OFFSET);
	rc = flash_write(hf, TEST_OFFSET, wbuf, TEST_LEN);
	if (rc != 0) {
		printk("FAIL: write (%d)\n", rc);
		return 0;
	}

	memset(rbuf, 0, TEST_LEN);
	rc = flash_read(hf, TEST_OFFSET, rbuf, TEST_LEN);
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

	printk("\nPASS: HyperFlash erase/write/read verified\n");
	return 0;
}
