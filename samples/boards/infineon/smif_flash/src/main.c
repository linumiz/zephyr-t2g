/*
 * Copyright (c) 2026 Linumiz
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <string.h>

#define TEST_OFFSET 0x40000U
#define TEST_LEN    256U
#define TEST_SECTOR DT_PROP(DT_NODELABEL(flash0), erase_block_size)

static int test_device(const struct device *flash, const char *tag, uint8_t seed)
{
	const struct flash_parameters *params = flash_get_parameters(flash);
	uint8_t wbuf[TEST_LEN];
	uint8_t rbuf[TEST_LEN];
	int rc;

	printk("\n[%s] %s: erase 0x%x @ 0x%x then write/verify %u bytes (i ^ 0x%02x)\n",
	       tag, flash->name, TEST_SECTOR, TEST_OFFSET, TEST_LEN, seed);

	rc = flash_erase(flash, TEST_OFFSET, TEST_SECTOR);
	if (rc != 0) {
		printk("[%s] FAIL: erase (%d)\n", tag, rc);
		return rc;
	}

	memset(rbuf, 0xEE, TEST_LEN);
	rc = flash_read(flash, TEST_OFFSET, rbuf, TEST_LEN);
	if (rc != 0) {
		printk("[%s] FAIL: read-after-erase (%d)\n", tag, rc);
		return rc;
	}
	printk("[%s] read-after-erase head: %02x %02x %02x %02x %02x %02x %02x %02x\n",
	       tag, rbuf[0], rbuf[1], rbuf[2], rbuf[3], rbuf[4], rbuf[5], rbuf[6], rbuf[7]);
	for (uint32_t i = 0; i < TEST_LEN; i++) {
		if (rbuf[i] != params->erase_value) {
			printk("[%s] FAIL: not blank @%u = 0x%02x\n", tag, i, rbuf[i]);
			return -EIO;
		}
	}

	for (uint32_t i = 0; i < TEST_LEN; i++) {
		wbuf[i] = (uint8_t)(i ^ seed);
	}

	rc = flash_write(flash, TEST_OFFSET, wbuf, TEST_LEN);
	if (rc != 0) {
		printk("[%s] FAIL: write (%d)\n", tag, rc);
		return rc;
	}

	memset(rbuf, 0, TEST_LEN);
	rc = flash_read(flash, TEST_OFFSET, rbuf, TEST_LEN);
	if (rc != 0) {
		printk("[%s] FAIL: read-after-write (%d)\n", tag, rc);
		return rc;
	}
	if (memcmp(wbuf, rbuf, TEST_LEN) != 0) {
		printk("[%s] FAIL: data mismatch, first 16:\n", tag);
		for (uint32_t i = 0; i < 16U; i++) {
			printk("  [%2u] wrote %02x read %02x %s\n", i, wbuf[i], rbuf[i],
			       (wbuf[i] == rbuf[i]) ? "" : "<--");
		}
		return -EIO;
	}

	printk("[%s] OK: verified (head %02x %02x %02x %02x, tail %02x %02x)\n",
	       tag, rbuf[0], rbuf[1], rbuf[2], rbuf[3], rbuf[TEST_LEN - 2], rbuf[TEST_LEN - 1]);
	return 0;
}

int main(void)
{
	const struct device *f0 = DEVICE_DT_GET(DT_NODELABEL(flash0));
	uint8_t b = 0x00;
	int rc;

	printk("\n=== Infineon SMIF flash test ===\n");

	if (!device_is_ready(f0)) {
		printk("FAIL: flash0 not ready\n");
		return 0;
	}

	rc = flash_write(f0, 0, &b, 1U);
	printk("error-detect: program sector 0 -> rc=%d (negative when the sector is protected)\n", rc);

	if (test_device(f0, "flash0", 0x5AU) != 0) {
		return 0;
	}

#if DT_NODE_EXISTS(DT_NODELABEL(flash1))
	const struct device *f1 = DEVICE_DT_GET(DT_NODELABEL(flash1));
	static uint8_t rbuf[TEST_LEN];

	if (!device_is_ready(f1)) {
		printk("FAIL: flash1 not ready\n");
		return 0;
	}
	if (test_device(f1, "flash1", 0xC3U) != 0) {
		return 0;
	}

	rc = flash_read(f0, TEST_OFFSET, rbuf, TEST_LEN);
	if (rc != 0) {
		printk("FAIL: re-read flash0 (%d)\n", rc);
		return 0;
	}
	for (uint32_t i = 0; i < TEST_LEN; i++) {
		if (rbuf[i] != (uint8_t)(i ^ 0x5AU)) {
			printk("FAIL: flash0 @%u = 0x%02x (expected 0x%02x) - corrupted by flash1 write\n",
			       i, rbuf[i], (uint8_t)(i ^ 0x5AU));
			return 0;
		}
	}

	printk("\nPASS: flash0 verified; flash1 verified; independent (no cross-talk)\n");
#else
	printk("\nPASS: flash0 verified (single device)\n");
#endif
	return 0;
}
