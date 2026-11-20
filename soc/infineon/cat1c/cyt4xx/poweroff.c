/*
 * SPDX-FileCopyrightText: Copyright (c) 2026 Linumiz
 * SPDX-FileCopyrightText: Copyright (c) 2026 Infineon Technologies AG,
 * SPDX-FileCopyrightText: or an affiliate of Infineon Technologies AG. All rights reserved.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/sys/poweroff.h>
#include <zephyr/sys/util.h>

#include <soc.h>
#include <cmsis_core.h>
#include <cy_syspm.h>

#define IFX_HIB_NODE DT_NODELABEL(hibernate_wakeup)

#if defined(CY_IP_MXS40SRSS_VERSION_MINOR) && (CY_IP_MXS40SRSS_VERSION_MINOR >= 3U)
#define IFX_HIB_NUM_PINS 10
#else
#define IFX_HIB_NUM_PINS 2
#endif

#define IFX_HIB_PIN_SET(n, node) DT_NODE_HAS_PROP(node, wakeup_pin##n##_trigger)

BUILD_ASSERT(LISTIFY(10, IFX_HIB_PIN_SET, (+), IFX_HIB_NODE) ==
		     LISTIFY(IFX_HIB_NUM_PINS, IFX_HIB_PIN_SET, (+), IFX_HIB_NODE),
	     "hibernate-wakeup sets a wake pin this SoC does not have");

#define IFX_HIB_PIN_HIGH(n, _) (uint32_t)CY_SYSPM_HIBERNATE_PIN##n##_HIGH

#define IFX_HIB_PIN(n, node)                                                                       \
	COND_CODE_1(DT_NODE_HAS_PROP(node, wakeup_pin##n##_trigger),                               \
		    ((DT_ENUM_IDX(node, wakeup_pin##n##_trigger) == 0)                             \
			     ? (uint32_t)CY_SYSPM_HIBERNATE_PIN##n##_LOW                           \
			     : (uint32_t)CY_SYSPM_HIBERNATE_PIN##n##_HIGH),                        \
		    (0U))

#define IFX_HIB_ALL                                                                                \
	(LISTIFY(IFX_HIB_NUM_PINS, IFX_HIB_PIN_HIGH, (|)) |                                        \
	 (uint32_t)CY_SYSPM_HIBERNATE_RTC_ALARM | (uint32_t)CY_SYSPM_HIBERNATE_WDT)

#define IFX_HIB_SRC(node)                                                                          \
	(LISTIFY(IFX_HIB_NUM_PINS, IFX_HIB_PIN, (|), node) |                                       \
	 (DT_PROP(node, wakeup_rtc_alarm) ? (uint32_t)CY_SYSPM_HIBERNATE_RTC_ALARM : 0U) |         \
	 (DT_PROP(node, wakeup_wdt) ? (uint32_t)CY_SYSPM_HIBERNATE_WDT : 0U))

void z_sys_poweroff(void)
{
	Cy_SysPm_ClearHibernateWakeupSource(IFX_HIB_ALL);

	if (DT_NODE_HAS_STATUS_OKAY(IFX_HIB_NODE)) {
		Cy_SysPm_SetHibernateWakeupSource(IFX_HIB_SRC(IFX_HIB_NODE));
	}

	(void)Cy_SysPm_SystemEnterHibernate();

	for (;;) {
		__WFI();
	}
}
