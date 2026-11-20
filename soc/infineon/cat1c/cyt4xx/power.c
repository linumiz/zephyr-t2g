/*
 * SPDX-FileCopyrightText: Copyright (c) 2026 Linumiz
 * SPDX-FileCopyrightText: Copyright (c) 2026 Infineon Technologies AG,
 * SPDX-FileCopyrightText: or an affiliate of Infineon Technologies AG. All rights reserved.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/init.h>
#include <zephyr/pm/pm.h>
#include <zephyr/logging/log.h>

#include <soc.h>
#include <cy_syspm.h>
#include <cy_sysclk.h>

LOG_MODULE_REGISTER(soc_power, CONFIG_SOC_LOG_LEVEL);

#define IFX_PLL_LOCK_TIMEOUT_US 10000U
#define IFX_ECO_OK_TIMEOUT_US   10000U

#define IFX_PM_LOCK (&IPC->STRUCT[CONFIG_SOC_CYT4XX_PM_IPC_LOCK])

#define IFX_CORE_M0P  BIT(0)
#define IFX_CORE_M7_0 BIT(1)
#define IFX_CORE_M7_1 BIT(2)

#if defined(CONFIG_CPU_CORTEX_M0PLUS)
#define IFX_CORE_SELF IFX_CORE_M0P
#elif defined(CONFIG_SOC_CYT4XX_CORE_M7_0)
#define IFX_CORE_SELF IFX_CORE_M7_0
#else
#define IFX_CORE_SELF IFX_CORE_M7_1
#endif

#define IFX_ECO_PLL_PATH(node)                                                                     \
	COND_CODE_1(DT_SAME_NODE(DT_CLOCKS_CTLR(node), DT_NODELABEL(eco)),                         \
		    (DT_REG_ADDR(node),), ())

static const uint8_t ifx_eco_pll_paths[] = {
	DT_FOREACH_CHILD_STATUS_OKAY(DT_PATH(clocks, pll), IFX_ECO_PLL_PATH)};

static cy_en_syspm_status_t ifx_deepsleep_cb(cy_stc_syspm_callback_params_t *params,
					     cy_en_syspm_callback_mode_t mode);

static cy_stc_syspm_callback_params_t ifx_deepsleep_params;

static cy_stc_syspm_callback_t ifx_deepsleep = {
	.callback = ifx_deepsleep_cb,
	.type = CY_SYSPM_DEEPSLEEP,
	.callbackParams = &ifx_deepsleep_params,
	.order = UINT8_MAX,
};

static void ifx_pll_config_update(uint32_t path, uint32_t clear, uint32_t set)
{
	uint32_t pll = path - 1U;

	if (pll < CY_SRSS_NUM_PLL400M) {
		SRSS_CLK_PLL_400M_CONFIG(pll) = (SRSS_CLK_PLL_400M_CONFIG(pll) & ~clear) | set;
	} else {
		pll -= CY_SRSS_NUM_PLL400M;
		SRSS_CLK_PLL_CONFIG[pll] = (SRSS_CLK_PLL_CONFIG[pll] & ~clear) | set;
	}
}

static bool ifx_plls_locked(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(ifx_eco_pll_paths); i++) {
		if (!Cy_SysClk_PllLocked(ifx_eco_pll_paths[i])) {
			return false;
		}
	}

	return true;
}

static bool ifx_plls_enabled(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(ifx_eco_pll_paths); i++) {
		if (!Cy_SysClk_PllIsEnabled(ifx_eco_pll_paths[i])) {
			return false;
		}
	}

	return true;
}

static bool ifx_cm7_enabled(uint32_t pwr_ctl)
{
	return _FLD2VAL(CPUSS_CM7_0_PWR_CTL_PWR_MODE, pwr_ctl) == CY_SYS_CM7_STATUS_ENABLED;
}

static uint32_t ifx_live_cores(void)
{
	uint32_t live = IFX_CORE_M0P;

	if (ifx_cm7_enabled(CPUSS->CM7_0_PWR_CTL)) {
		live |= IFX_CORE_M7_0;
	}

	if (ifx_cm7_enabled(CPUSS->CM7_1_PWR_CTL)) {
		live |= IFX_CORE_M7_1;
	}

	return live;
}

static bool ifx_pm_trylock(void)
{
	return (IFX_PM_LOCK->ACQUIRE & IPC_STRUCT_ACQUIRE_SUCCESS_Msk) != 0U;
}

static void ifx_pm_lock(void)
{
	while (!ifx_pm_trylock()) {
	}
}

static void ifx_pm_unlock(void)
{
	IFX_PM_LOCK->RELEASE = 0U;
}

static void ifx_plls_down(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(ifx_eco_pll_paths); i++) {
		(void)Cy_SysClk_PllDisable(ifx_eco_pll_paths[i]);
	}
}

static int ifx_plls_up(void)
{
	uint32_t timeout = IFX_ECO_OK_TIMEOUT_US;

	while (((SRSS_CLK_ECO_STATUS & SRSS_CLK_ECO_STATUS_ECO_OK_Msk) == 0U) && (timeout != 0U)) {
		Cy_SysLib_DelayUs(1U);
		timeout--;
	}

	for (size_t i = 0; i < ARRAY_SIZE(ifx_eco_pll_paths); i++) {
		ifx_pll_config_update(ifx_eco_pll_paths[i], 0U, CLK_PLL400M_CONFIG_ENABLE_Msk);
	}

	timeout = IFX_PLL_LOCK_TIMEOUT_US;
	while (!ifx_plls_locked() && (timeout != 0U)) {
		Cy_SysLib_DelayUs(1U);
		timeout--;
	}

	if (timeout == 0U) {
		return -ETIMEDOUT;
	}

	for (size_t i = 0; i < ARRAY_SIZE(ifx_eco_pll_paths); i++) {
		ifx_pll_config_update(ifx_eco_pll_paths[i], CLK_PLL400M_CONFIG_BYPASS_SEL_Msk,
				      _VAL2FLD(CLK_PLL400M_CONFIG_BYPASS_SEL,
					       CY_SYSCLK_FLLPLL_OUTPUT_AUTO));
	}

	return 0;
}

static void ifx_lpm_down(void)
{
	uint32_t asleep = IFX_PM_LOCK->DATA0 | IFX_CORE_SELF;

	IFX_PM_LOCK->DATA0 = asleep;

	if ((ifx_live_cores() & ~asleep) == 0U) {
		ifx_plls_down();
	}

	ifx_pm_unlock();
}

static void ifx_lpm_up(void)
{
	int ret = 0;

	ifx_pm_lock();

	IFX_PM_LOCK->DATA0 &= ~IFX_CORE_SELF;

	if (!ifx_plls_enabled()) {
		ret = ifx_plls_up();
	}

	ifx_pm_unlock();

	if (ret != 0) {
		LOG_ERR("PLL relock failed after DeepSleep");
	}
}

static cy_en_syspm_status_t ifx_deepsleep_cb(cy_stc_syspm_callback_params_t *params,
					     cy_en_syspm_callback_mode_t mode)
{
	ARG_UNUSED(params);

	switch (mode) {
	case CY_SYSPM_CHECK_READY:
		return ifx_pm_trylock() ? CY_SYSPM_SUCCESS : CY_SYSPM_FAIL;
	case CY_SYSPM_CHECK_FAIL:
		ifx_pm_unlock();
		return CY_SYSPM_SUCCESS;
	case CY_SYSPM_BEFORE_TRANSITION:
		ifx_lpm_down();
		return CY_SYSPM_SUCCESS;
	case CY_SYSPM_AFTER_TRANSITION:
		ifx_lpm_up();
		return CY_SYSPM_SUCCESS;
	default:
		return CY_SYSPM_SUCCESS;
	}
}

void pm_state_set(enum pm_state state, uint8_t substate_id)
{
	unsigned int key;

	ARG_UNUSED(substate_id);

	if (state != PM_STATE_SUSPEND_TO_IDLE) {
		LOG_DBG("Unsupported power state %u", state);
		return;
	}

	key = arch_pm_state_set_prepare();

	(void)Cy_SysPm_CpuEnterDeepSleep(CY_SYSPM_WAIT_FOR_INTERRUPT);

	arch_pm_state_set_finish(key);
}

void pm_state_exit_post_ops(enum pm_state state, uint8_t substate_id)
{
	ARG_UNUSED(state);
	ARG_UNUSED(substate_id);
}

static int ifx_pm_init(void)
{
	ifx_pm_lock();
	if (IS_ENABLED(CONFIG_CPU_CORTEX_M0PLUS)) {
		IFX_PM_LOCK->DATA0 = 0U;
	} else {
		IFX_PM_LOCK->DATA0 &= ~IFX_CORE_SELF;
	}
	ifx_pm_unlock();

	if (!Cy_SysPm_RegisterCallback(&ifx_deepsleep)) {
		return -EIO;
	}

	return 0;
}

SYS_INIT(ifx_pm_init, PRE_KERNEL_2, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);
