/*
 * Copyright (c) 2026 Microchip Technology Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ZEPHYR_INCLUDE_DRIVERS_CLOCK_CONTROL_MCHP_CLOCK_PIC32CM_LS_H_
#define ZEPHYR_INCLUDE_DRIVERS_CLOCK_CONTROL_MCHP_CLOCK_PIC32CM_LS_H_

#include <zephyr/drivers/clock_control.h>
#include <zephyr/dt-bindings/clock/mchp_pic32cm_ls_clock.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Generic Clock Generator IDs. */
enum clock_mchp_ls_gclkgen {
	CLOCK_MCHP_LS_GCLKGEN_GEN0 = 0,
	CLOCK_MCHP_LS_GCLKGEN_GEN1,
	CLOCK_MCHP_LS_GCLKGEN_GEN2,
	CLOCK_MCHP_LS_GCLKGEN_GEN3,
	CLOCK_MCHP_LS_GCLKGEN_GEN4,
	CLOCK_MCHP_LS_GCLKGEN_GEN5,
	CLOCK_MCHP_LS_GCLKGEN_GEN6,
	CLOCK_MCHP_LS_GCLKGEN_GEN7,
};

/** @brief Main Clock Peripheral Bus IDs. */
enum clock_mchp_ls_mclkperiph_bus {
	CLOCK_MCHP_LS_MCLK_BUS_AHB = 0,
	CLOCK_MCHP_LS_MCLK_BUS_APBA,
	CLOCK_MCHP_LS_MCLK_BUS_APBB,
	CLOCK_MCHP_LS_MCLK_BUS_APBC,
};

/** @brief OSC16M frequency selection. */
enum clock_mchp_osc16m_fsel {
	CLOCK_MCHP_OSC16M_FSEL_4MHZ  = 0,
	CLOCK_MCHP_OSC16M_FSEL_8MHZ  = 1,
	CLOCK_MCHP_OSC16M_FSEL_12MHZ = 2,
	CLOCK_MCHP_OSC16M_FSEL_16MHZ = 3,
};

/** @brief OSC16M configuration. */
struct clock_mchp_subsys_osc16m_config {
	enum clock_mchp_osc16m_fsel fsel;
	bool on_demand_en;
	bool run_in_standby_en;
};

/** @brief FDPLL Reference Clock Selection (PIC32CM LS). */
enum clock_mchp_ls_fdpll_refclk {
	CLOCK_MCHP_LS_FDPLL_REFCLK_XOSC32K = 0, /**< 32.768 kHz external crystal. */
	CLOCK_MCHP_LS_FDPLL_REFCLK_GCLK    = 2, /**< Generic Clock Generator. */
};

/** @brief FDPLL Filter Selection. */
enum clock_mchp_ls_fdpll_filter {
	CLOCK_MCHP_LS_FDPLL_FILTER_DEFAULT = 0,
	CLOCK_MCHP_LS_FDPLL_FILTER_LBFILT  = 1,
	CLOCK_MCHP_LS_FDPLL_FILTER_HBFILT  = 2,
	CLOCK_MCHP_LS_FDPLL_FILTER_HDFILT  = 3,
};

/** @brief FDPLL Prescaler. */
enum clock_mchp_ls_fdpll_prescaler {
	CLOCK_MCHP_LS_FDPLL_PRESC_DIV1 = 0,
	CLOCK_MCHP_LS_FDPLL_PRESC_DIV2 = 1,
	CLOCK_MCHP_LS_FDPLL_PRESC_DIV4 = 2,
};

/** @brief FDPLL configuration. */
struct clock_mchp_subsys_fdpll_config {
	enum clock_mchp_ls_fdpll_refclk refclk;
	enum clock_mchp_ls_fdpll_filter filter;
	enum clock_mchp_ls_fdpll_prescaler prescaler;
	uint16_t loop_div_int;
	uint8_t  loop_div_frac;
	uint16_t clock_div;
	bool     on_demand_en;
	bool     run_in_standby_en;
};

/**
 * @brief RTC clock sources for PIC32CM LS.
 * Matches OSC32KCTRL_RTCCTRL_RTCSEL values in LS pack.
 */
enum clock_mchp_ls_rtc_src_clock {
	CLOCK_MCHP_LS_RTC_SRC_ULP1K  = 0,
	CLOCK_MCHP_LS_RTC_SRC_ULP32K = 1,
	CLOCK_MCHP_LS_RTC_SRC_XOSC1K = 4,
};

/** @brief RTC clock configuration. */
struct clock_mchp_subsys_rtc_config {
	enum clock_mchp_ls_rtc_src_clock src;
};

/** @brief XOSC32K (external 32 kHz oscillator) configuration. */
struct clock_mchp_subsys_xosc32k_config {
	bool on_demand_en;
	bool run_in_standby_en;
};

/** @brief GCLK generator source clocks (PIC32CM LS hardware values). */
enum clock_mchp_ls_gclk_src_clock {
	CLOCK_MCHP_LS_GCLK_SRC_XOSC      = 0, /**< Reserved / external XOSC. */
	CLOCK_MCHP_LS_GCLK_SRC_GCLKPIN   = 1, /**< GCLK input pad. */
	CLOCK_MCHP_LS_GCLK_SRC_GCLKGEN1  = 2, /**< GCLK generator 1. */
	CLOCK_MCHP_LS_GCLK_SRC_OSCULP32K = 3, /**< Ultra-low-power 32 kHz oscillator. */
	CLOCK_MCHP_LS_GCLK_SRC_XOSC32K   = 4, /**< External 32 kHz oscillator. */
	CLOCK_MCHP_LS_GCLK_SRC_OSC16M    = 5, /**< Internal 16 MHz oscillator. */
	CLOCK_MCHP_LS_GCLK_SRC_DFLLULP   = 6, /**< Ultra-low-power DFLL. */
	CLOCK_MCHP_LS_GCLK_SRC_DFLL48M   = 7, /**< Internal calibrated 48 MHz DFLL. */
	CLOCK_MCHP_LS_GCLK_SRC_FDPLL96M  = 8, /**< Fractional DPLL (up to 48/96 MHz). */

	CLOCK_MCHP_LS_GCLK_SRC_MAX = CLOCK_MCHP_LS_GCLK_SRC_FDPLL96M
};

/** @brief GCLK generator configuration. */
struct clock_mchp_subsys_gclkgen_config {
	uint16_t div_factor;
	bool     run_in_standby_en;
	bool     improve_duty_cycle_en;
	bool     output_enable;
	bool     output_off_val;
	bool     div_select;
	enum clock_mchp_ls_gclk_src_clock src;
};

/** @brief GCLK peripheral channel configuration. */
struct clock_mchp_subsys_gclkperiph_config {
	enum clock_mchp_ls_gclkgen gclkgen_id;
	bool write_lock;
};

/** @brief MCLK CPU prescaler configuration. */
struct clock_mchp_subsys_mclkcpu_config {
	uint8_t division_factor;
};

#ifdef __cplusplus
}
#endif

#endif /* ZEPHYR_INCLUDE_DRIVERS_CLOCK_CONTROL_MCHP_CLOCK_PIC32CM_LS_H_ */
