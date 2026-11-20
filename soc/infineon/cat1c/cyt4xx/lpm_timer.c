/*
 * SPDX-FileCopyrightText: Copyright (c) 2026 Linumiz
 * SPDX-FileCopyrightText: Copyright (c) 2026 Infineon Technologies AG,
 * SPDX-FileCopyrightText: or an affiliate of Infineon Technologies AG. All rights reserved.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/drivers/timer/system_timer_lpm.h>

#include <soc.h>
#include <cy_sysclk.h>

#define DT_DRV_COMPAT infineon_lp_timer

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1,
	     "exactly one MCWDT must be enabled for this core");

#define LPM_MCWDT    ((MCWDT_Type *)DT_INST_REG_ADDR(0))
#define LPM_NOM_FREQ DT_INST_PROP(0, clock_frequency)
#define LPM_ECO_FREQ DT_PROP(DT_NODELABEL(eco), clock_frequency)

#define LPM_ARM_TICKS      4U
#define LPM_TOGGLE_MARGIN  8U
#define LPM_MAX_TICKS      BIT(31)
#define LPM_CTR1_MAX_TICKS (0xFFFFU + LPM_ARM_TICKS)
#define LPM_SYNC_US        DIV_ROUND_UP(6U * USEC_PER_SEC, LPM_NOM_FREQ)
#define LPM_MHZ_PER_HZ     1000ULL
#define LPM_MAX_US         ((uint64_t)LPM_MAX_TICKS * USEC_PER_SEC / LPM_NOM_FREQ)

#define LPM_CAL_CYCLES  1638U
#define LPM_CAL_US      (2U * LPM_CAL_CYCLES * USEC_PER_SEC / LPM_NOM_FREQ)
#define LPM_CAL_TOL_PPM 5000U
#define LPM_IPC_LOCK    (&IPC->STRUCT[CONFIG_SOC_CYT4XX_PM_IPC_LOCK])

#define LPM_INTR_ALL (MCWDT_INTR_CTR0_INT_Msk | MCWDT_INTR_CTR1_INT_Msk | MCWDT_INTR_CTR2_INT_Msk)

static uint64_t lpm_freq_mhz = LPM_NOM_FREQ * LPM_MHZ_PER_HZ;
static uint32_t lpm_entry_c2;
static uint32_t lpm_us_rem;

static void lpm_timer_isr(const void *arg)
{
	ARG_UNUSED(arg);

	LPM_MCWDT->INTR_MASK = 0U;
	LPM_MCWDT->INTR = LPM_INTR_ALL;
	(void)LPM_MCWDT->INTR;
}

static void lpm_arm_ctr1(uint32_t ticks)
{
	uint32_t warn = MAX(ticks, LPM_ARM_TICKS + 2U) - LPM_ARM_TICKS;

	LPM_MCWDT->SERVICE = MCWDT_SERVICE_CTR1_SERVICE_Msk;
	(void)WAIT_FOR((LPM_MCWDT->SERVICE & MCWDT_SERVICE_CTR1_SERVICE_Msk) == 0U, LPM_SYNC_US,
		       NULL);
	LPM_MCWDT->CTR[1].WARN_LIMIT = warn;

	LPM_MCWDT->INTR = LPM_INTR_ALL;
	(void)LPM_MCWDT->INTR;
	LPM_MCWDT->INTR_MASK = MCWDT_INTR_MASK_CTR1_INT_Msk;
}

static void lpm_arm_ctr2(uint32_t target)
{
	uint32_t start = LPM_MCWDT->CTR2_CNT;
	uint32_t bit = 31U - __builtin_clz((start + LPM_TOGGLE_MARGIN) ^ target);

	LPM_MCWDT->CTR2_CONFIG = MCWDT_CTR2_CONFIG_DEBUG_RUN_Msk | MCWDT_CTR2_CONFIG_ACTION_Msk |
				 _VAL2FLD(MCWDT_CTR2_CONFIG_BITS, bit);
	(void)WAIT_FOR((LPM_MCWDT->CTR2_CNT - start) >= 3U, LPM_SYNC_US, NULL);

	LPM_MCWDT->INTR = LPM_INTR_ALL;
	(void)LPM_MCWDT->INTR;
	LPM_MCWDT->INTR_MASK = MCWDT_INTR_MASK_CTR2_INT_Msk;
}

void z_sys_clock_lpm_enter(uint64_t max_lpm_time_us)
{
	uint64_t ticks =
		(MIN(max_lpm_time_us, LPM_MAX_US) * lpm_freq_mhz) / (USEC_PER_SEC * LPM_MHZ_PER_HZ);
	uint32_t start = LPM_MCWDT->CTR2_CNT;

	LPM_MCWDT->INTR_MASK = 0U;

	if (ticks <= LPM_CTR1_MAX_TICKS) {
		lpm_arm_ctr1((uint32_t)ticks);
	} else {
		lpm_arm_ctr2(start + (uint32_t)MIN(ticks, LPM_MAX_TICKS));
	}

	lpm_entry_c2 = LPM_MCWDT->CTR2_CNT;
}

uint64_t z_sys_clock_lpm_exit(void)
{
	uint32_t now = LPM_MCWDT->CTR2_CNT;
	uint64_t total;

	LPM_MCWDT->INTR_MASK = 0U;
	LPM_MCWDT->INTR = LPM_INTR_ALL;

	for (uint32_t i = 0U; (i < LPM_SYNC_US) && (LPM_MCWDT->CTR2_CNT == now); i++) {
		Cy_SysLib_DelayUs(1U);
	}

	total = (uint64_t)(LPM_MCWDT->CTR2_CNT - lpm_entry_c2) * USEC_PER_SEC * LPM_MHZ_PER_HZ +
		lpm_us_rem;
	lpm_us_rem = (uint32_t)(total % lpm_freq_mhz);

	return total / lpm_freq_mhz;
}

static void lpm_calibrate(void)
{
	uint64_t nom = (uint64_t)LPM_NOM_FREQ * LPM_MHZ_PER_HZ;
	uint64_t freq;
	uint32_t eco_cycles;
	bool done;

	while ((LPM_IPC_LOCK->ACQUIRE & IPC_STRUCT_ACQUIRE_SUCCESS_Msk) == 0U) {
	}

	if (Cy_SysClk_StartClkMeasurementCounters(CY_SYSCLK_MEAS_CLK_WCO, LPM_CAL_CYCLES,
						  CY_SYSCLK_MEAS_CLK_ECO) != CY_SYSCLK_SUCCESS) {
		LPM_IPC_LOCK->RELEASE = 0U;
		return;
	}

	done = WAIT_FOR(Cy_SysClk_ClkMeasurementCountersDone(), LPM_CAL_US, NULL);
	eco_cycles = _FLD2VAL(SRSS_CLK_CAL_CNT2_CAL_COUNTER2, SRSS_CLK_CAL_CNT2);
	(void)Cy_SysClk_ClkMeasurementCountersGetFreq(true, LPM_ECO_FREQ);

	LPM_IPC_LOCK->RELEASE = 0U;

	if (!done || (eco_cycles == 0U)) {
		return;
	}

	freq = DIV_ROUND_CLOSEST((uint64_t)LPM_CAL_CYCLES * LPM_ECO_FREQ * LPM_MHZ_PER_HZ,
				 eco_cycles);
	if ((freq > (nom - nom * LPM_CAL_TOL_PPM / 1000000U)) &&
	    (freq < (nom + nom * LPM_CAL_TOL_PPM / 1000000U))) {
		lpm_freq_mhz = freq;
	}
}

static int lpm_timer_init(void)
{
	lpm_calibrate();

	LPM_MCWDT->LOCK = _VAL2FLD(MCWDT_LOCK_MCWDT_LOCK, 1U);
	LPM_MCWDT->LOCK = _VAL2FLD(MCWDT_LOCK_MCWDT_LOCK, 2U);

	LPM_MCWDT->INTR_MASK = 0U;

	LPM_MCWDT->CTR[1].LOWER_LIMIT = 0U;
	LPM_MCWDT->CTR[1].UPPER_LIMIT = MCWDT_CTR_UPPER_LIMIT_UPPER_LIMIT_Msk;
	LPM_MCWDT->CTR[1].WARN_LIMIT = MCWDT_CTR_WARN_LIMIT_WARN_LIMIT_Msk;
	LPM_MCWDT->CTR[1].CONFIG = MCWDT_CTR_CONFIG_DEBUG_RUN_Msk |
				   MCWDT_CTR_CONFIG_AUTO_SERVICE_Msk |
				   MCWDT_CTR_CONFIG_WARN_ACTION_Msk;
	LPM_MCWDT->CTR2_CONFIG = MCWDT_CTR2_CONFIG_DEBUG_RUN_Msk;

	LPM_MCWDT->CTR[1].CTL = MCWDT_CTR_CTL_ENABLE_Msk;
	LPM_MCWDT->CTR2_CTL = MCWDT_CTR2_CTL_ENABLE_Msk;

	if (!WAIT_FOR(((LPM_MCWDT->CTR[1].CTL & MCWDT_CTR_CTL_ENABLED_Msk) != 0U) &&
			      ((LPM_MCWDT->CTR2_CTL & MCWDT_CTR2_CTL_ENABLED_Msk) != 0U),
		      LPM_SYNC_US, NULL)) {
		return -ETIMEDOUT;
	}

	LPM_MCWDT->INTR = LPM_INTR_ALL;

	IRQ_CONNECT(DT_INST_IRQN(0), DT_INST_IRQ(0, priority), lpm_timer_isr, NULL, 0);
	irq_enable(DT_INST_IRQN(0));

	return 0;
}

SYS_INIT(lpm_timer_init, PRE_KERNEL_2, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);
