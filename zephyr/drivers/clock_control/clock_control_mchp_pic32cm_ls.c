/*
 * Copyright (c) 2026 Microchip Technology Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file clock_control_mchp_pic32cm_ls.c
 * @brief Clock control driver for PIC32CM LS family devices.
 *
 * Adapted from the PIC32CM JH clock driver. Key LS differences:
 *  - OSC16M (4/8/12/16 MHz FSEL) replaces OSC48M.
 *  - No separate internal OSC32K oscillator (only OSCULP32K and XOSC32K).
 *  - LS RTCCTRL supports only ULP1K, ULP32K, XOSC1K sources.
 *  - No SPI support in SERCOM (UART only).
 *  - Register base addresses taken from DFP (OSCCTRL_REGS, GCLK_REGS, etc.).
 *  - Clock hardware init is performed in soc.c soc_reset_hook(); the driver
 *    init function only sets up software state.
 */

#include <string.h>
#include <zephyr/logging/log.h>
#include <zephyr/drivers/clock_control/mchp_clock_control.h>

#define DT_DRV_COMPAT microchip_pic32cm_ls_clock

LOG_MODULE_REGISTER(clock_mchp_pic32cm_ls, CONFIG_CLOCK_CONTROL_LOG_LEVEL);

/* Frequency constants */
#define FREQ_32KHZ  32768U
#define FREQ_1KHZ   1024U

/* GCLK pin source input limit */
#define GCLK_IO_MAX 8

/* LS DPLL source type values in DPLLCTRLB.REFCLK (from DFP component/oscctrl.h) */
#define DPLL_REFCLK_XOSC32K_VAL OSCCTRL_DPLLCTRLB_REFCLK_XOSC32K_Val
#define DPLL_REFCLK_GCLK_VAL    OSCCTRL_DPLLCTRLB_REFCLK_GCLK_Val

/* Clock subsystem types (encoded in subsys bits[31:26]) */
#define SUBSYS_TYPE_OSC16M     (0)
#define SUBSYS_TYPE_FDPLL      (1)
#define SUBSYS_TYPE_RTC        (2)
#define SUBSYS_TYPE_XOSC32K    (3)
#define SUBSYS_TYPE_OSCULP32K  (4)
#define SUBSYS_TYPE_GCLKGEN    (5)
#define SUBSYS_TYPE_GCLKPERIPH (6)
#define SUBSYS_TYPE_MCLKCPU    (7)
#define SUBSYS_TYPE_MCLKPERIPH (8)
#define SUBSYS_TYPE_MAX        (8)

/* MCLK bus selectors (encoded in subsys bits[25:20]) */
#define MBUS_AHB  (0)
#define MBUS_APBA (1)
#define MBUS_APBB (2)
#define MBUS_APBC (3)
#define MBUS_MAX  (3)

/* Not-applicable sentinels */
#define MBUS_NA    (0x3f)
#define MMASK_NA   (0x3f)
#define GCLK_PH_NA (0x3f)
#define GCLK_PH_MAX 35
#define BIT_MASK_MAX 31

/* XOSC32K instances */
#define INST_XOSC32K_XOSC1K  0
#define INST_XOSC32K_XOSC32K 1

/**
 * @brief Packed clock subsystem descriptor.
 *
 * Bit layout:
 *  [07:00] inst
 *  [13:08] gclkperiph
 *  [19:14] mclkmaskbit
 *  [25:20] mclkbus
 *  [31:26] type
 */
union clock_mchp_subsys {
	uint32_t val;
	struct {
		uint32_t inst:        8;
		uint32_t gclkperiph:  6;
		uint32_t mclkmaskbit: 6;
		uint32_t mclkbus:     6;
		uint32_t type:        6;
	} bits;
};

/* Clock driver configuration - uses DFP register pointers directly. */
struct clock_mchp_config {
	oscctrl_registers_t    *oscctrl_regs;
	osc32kctrl_registers_t *osc32kctrl_regs;
	gclk_registers_t       *gclk_regs;
	mclk_registers_t       *mclk_regs;
	uint32_t                on_timeout_ms;
};

/* Clock driver data. */
struct clock_mchp_data {
	/* Frequency of an external signal on each GCLK IO pin. */
	uint32_t gclkpin_freq[GCLK_IO_MAX + 1];
	/* Source driving GCLK0 (tracked to protect from bad OSC16M off). */
	uint8_t gclk0_src;
};

/* Forward declaration */
static enum clock_control_status clock_mchp_get_status(const struct device *dev,
						       clock_control_subsys_t sys);

/* ---------- Internal helpers ---------- */

static int clock_check_subsys(union clock_mchp_subsys subsys)
{
	uint32_t inst_max        = 0;
	uint32_t gclkperiph_max  = GCLK_PH_NA;
	uint32_t mclkbus_max     = MBUS_NA;
	uint32_t mclkmaskbit_max = MMASK_NA;

	if (subsys.val == (uint32_t)CLOCK_CONTROL_SUBSYS_ALL) {
		return -EINVAL;
	}
	if (subsys.bits.type > SUBSYS_TYPE_MAX) {
		return -EINVAL;
	}

	switch (subsys.bits.type) {
	case SUBSYS_TYPE_OSC16M:
		inst_max = CLOCK_MCHP_LS_OSC16M_ID_MAX;
		break;
	case SUBSYS_TYPE_FDPLL:
		inst_max       = CLOCK_MCHP_LS_FDPLL_ID_MAX;
		gclkperiph_max = 0;
		break;
	case SUBSYS_TYPE_RTC:
		inst_max = CLOCK_MCHP_LS_RTC_ID_MAX;
		break;
	case SUBSYS_TYPE_XOSC32K:
		inst_max = CLOCK_MCHP_LS_XOSC32K_ID_MAX;
		break;
	case SUBSYS_TYPE_OSCULP32K:
		inst_max = CLOCK_MCHP_LS_OSCULP32K_ID_MAX;
		break;
	case SUBSYS_TYPE_GCLKGEN:
		inst_max = CLOCK_MCHP_LS_GCLKGEN_ID_MAX;
		break;
	case SUBSYS_TYPE_GCLKPERIPH:
		inst_max       = CLOCK_MCHP_LS_GCLKPERIPH_ID_MAX;
		gclkperiph_max = GCLK_PH_MAX;
		break;
	case SUBSYS_TYPE_MCLKCPU:
		inst_max = CLOCK_MCHP_LS_MCLKCPU_MAX;
		break;
	case SUBSYS_TYPE_MCLKPERIPH:
		inst_max        = CLOCK_MCHP_LS_MCLKPERIPH_ID_MAX;
		mclkbus_max     = MBUS_MAX;
		mclkmaskbit_max = BIT_MASK_MAX;
		break;
	default:
		return -EINVAL;
	}

	if ((subsys.bits.inst > inst_max) ||
	    (subsys.bits.gclkperiph > gclkperiph_max) ||
	    (subsys.bits.mclkbus > mclkbus_max) ||
	    (subsys.bits.mclkmaskbit > mclkmaskbit_max)) {
		return -EINVAL;
	}
	return 0;
}

static __IO uint32_t *get_mclkbus_mask_reg(mclk_registers_t *mclk_regs, uint32_t bus)
{
	switch (bus) {
	case MBUS_AHB:  return &mclk_regs->MCLK_AHBMASK;
	case MBUS_APBA: return &mclk_regs->MCLK_APBAMASK;
	case MBUS_APBB: return &mclk_regs->MCLK_APBBMASK;
	case MBUS_APBC: return &mclk_regs->MCLK_APBCMASK;
	default:
		LOG_ERR("Unsupported mclkbus %u", bus);
		return NULL;
	}
}

static enum clock_control_status clock_get_status(const struct device *dev,
						  clock_control_subsys_t sys)
{
	const struct clock_mchp_config *config = dev->config;
	oscctrl_registers_t    *oscctrl_regs    = config->oscctrl_regs;
	osc32kctrl_registers_t *osc32kctrl_regs = config->osc32kctrl_regs;
	gclk_registers_t       *gclk_regs       = config->gclk_regs;
	union clock_mchp_subsys subsys = {.val = (uint32_t)sys};
	uint8_t  inst = subsys.bits.inst;
	uint32_t mask;
	__IO uint32_t *reg32 = NULL;

	switch (subsys.bits.type) {
	case SUBSYS_TYPE_OSC16M:
		if ((oscctrl_regs->OSCCTRL_OSC16MCTRL & OSCCTRL_OSC16MCTRL_ENABLE_Msk) != 0) {
			return ((oscctrl_regs->OSCCTRL_STATUS &
				 OSCCTRL_STATUS_OSC16MRDY_Msk) == 0)
				       ? CLOCK_CONTROL_STATUS_STARTING
				       : CLOCK_CONTROL_STATUS_ON;
		}
		return CLOCK_CONTROL_STATUS_OFF;

	case SUBSYS_TYPE_FDPLL:
		if ((oscctrl_regs->OSCCTRL_DPLLCTRLA & OSCCTRL_DPLLCTRLA_ENABLE_Msk) != 0) {
			mask = OSCCTRL_DPLLSTATUS_LOCK_Msk | OSCCTRL_DPLLSTATUS_CLKRDY_Msk;
			return ((oscctrl_regs->OSCCTRL_DPLLSYNCBUSY != 0) ||
				((oscctrl_regs->OSCCTRL_DPLLSTATUS & mask) != mask))
				       ? CLOCK_CONTROL_STATUS_STARTING
				       : CLOCK_CONTROL_STATUS_ON;
		}
		return CLOCK_CONTROL_STATUS_OFF;

	case SUBSYS_TYPE_RTC:
		/* RTC clock always considered available once selected */
		return CLOCK_CONTROL_STATUS_ON;

	case SUBSYS_TYPE_XOSC32K:
		if (inst == INST_XOSC32K_XOSC1K) {
			mask = OSC32KCTRL_XOSC32K_ENABLE_Msk | OSC32KCTRL_XOSC32K_EN1K_Msk;
		} else {
			mask = OSC32KCTRL_XOSC32K_ENABLE_Msk | OSC32KCTRL_XOSC32K_EN32K_Msk;
		}
		return ((osc32kctrl_regs->OSC32KCTRL_XOSC32K & mask) == mask)
			       ? CLOCK_CONTROL_STATUS_ON
			       : CLOCK_CONTROL_STATUS_OFF;

	case SUBSYS_TYPE_OSCULP32K:
		/* OSCULP32K is always-on */
		return CLOCK_CONTROL_STATUS_ON;

	case SUBSYS_TYPE_GCLKGEN:
		if ((gclk_regs->GCLK_GENCTRL[inst] & GCLK_GENCTRL_GENEN_Msk) != 0) {
			return ((gclk_regs->GCLK_SYNCBUSY &
				 (1u << (GCLK_SYNCBUSY_GENCTRL_Pos + inst))) != 0)
				       ? CLOCK_CONTROL_STATUS_STARTING
				       : CLOCK_CONTROL_STATUS_ON;
		}
		return CLOCK_CONTROL_STATUS_OFF;

	case SUBSYS_TYPE_GCLKPERIPH:
		return ((gclk_regs->GCLK_PCHCTRL[subsys.bits.gclkperiph] &
			 GCLK_PCHCTRL_CHEN_Msk) != 0)
			       ? CLOCK_CONTROL_STATUS_ON
			       : CLOCK_CONTROL_STATUS_OFF;

	case SUBSYS_TYPE_MCLKCPU:
		return CLOCK_CONTROL_STATUS_ON;

	case SUBSYS_TYPE_MCLKPERIPH:
		reg32 = get_mclkbus_mask_reg(config->mclk_regs, subsys.bits.mclkbus);
		if (reg32 != NULL) {
			mask = 1u << subsys.bits.mclkmaskbit;
			return ((*reg32 & mask) != 0)
				       ? CLOCK_CONTROL_STATUS_ON
				       : CLOCK_CONTROL_STATUS_OFF;
		}
		break;

	default:
		break;
	}
	return CLOCK_CONTROL_STATUS_UNKNOWN;
}

static int clock_on(const struct clock_mchp_config *config,
		    const union clock_mchp_subsys subsys)
{
	oscctrl_registers_t    *oscctrl_regs    = config->oscctrl_regs;
	osc32kctrl_registers_t *osc32kctrl_regs = config->osc32kctrl_regs;
	gclk_registers_t       *gclk_regs       = config->gclk_regs;
	uint8_t inst = subsys.bits.inst;
	__IO uint32_t *reg32 = NULL;

	switch (subsys.bits.type) {
	case SUBSYS_TYPE_OSC16M:
		oscctrl_regs->OSCCTRL_OSC16MCTRL |= OSCCTRL_OSC16MCTRL_ENABLE_Msk;
		break;
	case SUBSYS_TYPE_FDPLL:
		oscctrl_regs->OSCCTRL_DPLLCTRLA |= OSCCTRL_DPLLCTRLA_ENABLE_Msk;
		break;
	case SUBSYS_TYPE_XOSC32K:
		if (inst == INST_XOSC32K_XOSC1K) {
			osc32kctrl_regs->OSC32KCTRL_XOSC32K |= OSC32KCTRL_XOSC32K_EN1K_Msk;
		} else {
			osc32kctrl_regs->OSC32KCTRL_XOSC32K |= OSC32KCTRL_XOSC32K_EN32K_Msk;
		}
		osc32kctrl_regs->OSC32KCTRL_XOSC32K |= OSC32KCTRL_XOSC32K_ENABLE_Msk;
		break;
	case SUBSYS_TYPE_OSCULP32K:
		/* Always on — nothing to do */
		break;
	case SUBSYS_TYPE_GCLKGEN:
		if (inst == CLOCK_MCHP_LS_GCLKGEN_GEN0) {
			break; /* GEN0 always on */
		}
		gclk_regs->GCLK_GENCTRL[inst] |= GCLK_GENCTRL_GENEN_Msk;
		break;
	case SUBSYS_TYPE_GCLKPERIPH:
		gclk_regs->GCLK_PCHCTRL[subsys.bits.gclkperiph] |= GCLK_PCHCTRL_CHEN_Msk;
		break;
	case SUBSYS_TYPE_MCLKPERIPH:
		reg32 = get_mclkbus_mask_reg(config->mclk_regs, subsys.bits.mclkbus);
		if (reg32 != NULL) {
			*reg32 |= 1u << subsys.bits.mclkmaskbit;
		}
		break;
	default:
		return -ENOTSUP;
	}
	return 0;
}

static int clock_off(const struct clock_mchp_config *config,
		     const union clock_mchp_subsys subsys)
{
	oscctrl_registers_t    *oscctrl_regs    = config->oscctrl_regs;
	osc32kctrl_registers_t *osc32kctrl_regs = config->osc32kctrl_regs;
	gclk_registers_t       *gclk_regs       = config->gclk_regs;
	uint8_t inst = subsys.bits.inst;
	__IO uint32_t *reg32 = NULL;

	switch (subsys.bits.type) {
	case SUBSYS_TYPE_OSC16M:
		oscctrl_regs->OSCCTRL_OSC16MCTRL &= ~OSCCTRL_OSC16MCTRL_ENABLE_Msk;
		break;
	case SUBSYS_TYPE_FDPLL:
		oscctrl_regs->OSCCTRL_DPLLCTRLA &= ~OSCCTRL_DPLLCTRLA_ENABLE_Msk;
		break;
	case SUBSYS_TYPE_XOSC32K:
		if (inst == INST_XOSC32K_XOSC1K) {
			osc32kctrl_regs->OSC32KCTRL_XOSC32K &= ~OSC32KCTRL_XOSC32K_EN1K_Msk;
		} else {
			osc32kctrl_regs->OSC32KCTRL_XOSC32K &= ~OSC32KCTRL_XOSC32K_EN32K_Msk;
		}
		if ((osc32kctrl_regs->OSC32KCTRL_XOSC32K &
		     (OSC32KCTRL_XOSC32K_EN1K_Msk | OSC32KCTRL_XOSC32K_EN32K_Msk)) == 0) {
			osc32kctrl_regs->OSC32KCTRL_XOSC32K &= ~OSC32KCTRL_XOSC32K_ENABLE_Msk;
		}
		break;
	case SUBSYS_TYPE_OSCULP32K:
		/* Cannot turn off OSCULP32K */
		return -ENOTSUP;
	case SUBSYS_TYPE_GCLKGEN:
		if (inst == CLOCK_MCHP_LS_GCLKGEN_GEN0) {
			break; /* GEN0 must stay on */
		}
		gclk_regs->GCLK_GENCTRL[inst] &= ~GCLK_GENCTRL_GENEN_Msk;
		break;
	case SUBSYS_TYPE_GCLKPERIPH:
		gclk_regs->GCLK_PCHCTRL[subsys.bits.gclkperiph] &= ~GCLK_PCHCTRL_CHEN_Msk;
		break;
	case SUBSYS_TYPE_MCLKPERIPH:
		reg32 = get_mclkbus_mask_reg(config->mclk_regs, subsys.bits.mclkbus);
		if (reg32 != NULL) {
			*reg32 &= ~(1u << subsys.bits.mclkmaskbit);
		}
		break;
	default:
		return -ENOTSUP;
	}
	return 0;
}

/* ---------- get_rate helpers ---------- */

#if CONFIG_CLOCK_CONTROL_MCHP_GET_RATE

static int clock_get_rate_gclkgen(const struct device *dev,
				  enum clock_mchp_ls_gclkgen gclkgen_id,
				  int gclkgen_called_src,
				  uint32_t *freq);

static int clock_get_rate_osc16m(const struct device *dev, uint32_t *freq)
{
	const struct clock_mchp_config *config = dev->config;
	oscctrl_registers_t *osc = config->oscctrl_regs;

	if ((osc->OSCCTRL_STATUS & OSCCTRL_STATUS_OSC16MRDY_Msk) == 0) {
		*freq = 0;
		return 0;
	}

	static const uint32_t fsel_freq[] = {4000000U, 8000000U, 12000000U, 16000000U};
	uint8_t fsel = (osc->OSCCTRL_OSC16MCTRL & OSCCTRL_OSC16MCTRL_FSEL_Msk) >>
		       OSCCTRL_OSC16MCTRL_FSEL_Pos;

	*freq = (fsel < 4u) ? fsel_freq[fsel] : 16000000U;
	return 0;
}

static int clock_get_rate_fdpll(const struct device *dev, uint32_t *freq)
{
	const struct clock_mchp_config *config = dev->config;
	oscctrl_registers_t *osc = config->oscctrl_regs;
	gclk_registers_t    *gclk = config->gclk_regs;
	uint32_t src_freq = 0, mult_int, mult_frac, frac_max;
	uint8_t  ref_type;
	int ret;

	if (clock_mchp_get_status(dev,
		(clock_control_subsys_t)MCHP_CLOCK_LS_DERIVE_ID(
			SUBSYS_TYPE_FDPLL, MBUS_NA, MMASK_NA, 0, 0)) !=
	    CLOCK_CONTROL_STATUS_ON) {
		*freq = 0;
		return 0;
	}

	ref_type = (osc->OSCCTRL_DPLLCTRLB & OSCCTRL_DPLLCTRLB_REFCLK_Msk) >>
		   OSCCTRL_DPLLCTRLB_REFCLK_Pos;

	if (ref_type == DPLL_REFCLK_XOSC32K_VAL) {
		src_freq = 32768U;
	} else {
		/* GCLK reference */
		uint8_t gclkgen_src =
			(gclk->GCLK_PCHCTRL[OSCCTRL_GCLK_ID_FDPLL] & GCLK_PCHCTRL_GEN_Msk) >>
			GCLK_PCHCTRL_GEN_Pos;
		ret = clock_get_rate_gclkgen(dev, (enum clock_mchp_ls_gclkgen)gclkgen_src,
					     CLOCK_MCHP_LS_GCLK_SRC_FDPLL96M,
					     &src_freq);
		if (ret != 0) {
			return ret;
		}
	}

	mult_int  = (osc->OSCCTRL_DPLLRATIO & OSCCTRL_DPLLRATIO_LDR_Msk) >>
		    OSCCTRL_DPLLRATIO_LDR_Pos;
	mult_frac = (osc->OSCCTRL_DPLLRATIO & OSCCTRL_DPLLRATIO_LDRFRAC_Msk) >>
		    OSCCTRL_DPLLRATIO_LDRFRAC_Pos;
	frac_max  = OSCCTRL_DPLLRATIO_LDRFRAC_Msk >> OSCCTRL_DPLLRATIO_LDRFRAC_Pos;

	*freq = (src_freq * (((mult_int + 1) * (frac_max + 1)) + mult_frac)) / (frac_max + 1);
	return 0;
}

static int clock_get_rate_rtc(const struct device *dev, uint32_t *freq)
{
	const struct clock_mchp_config *config = dev->config;
	osc32kctrl_registers_t *osc32k = config->osc32kctrl_regs;
	uint8_t rtc_src;

	rtc_src = (osc32k->OSC32KCTRL_RTCCTRL & OSC32KCTRL_RTCCTRL_RTCSEL_Msk) >>
		  OSC32KCTRL_RTCCTRL_RTCSEL_Pos;

	switch (rtc_src) {
	case OSC32KCTRL_RTCCTRL_RTCSEL_ULP1K_Val:
		/* 1 kHz from OSCULP32K */
		*freq = 1024U;
		break;
	case OSC32KCTRL_RTCCTRL_RTCSEL_ULP32K_Val:
		/* 32 kHz from OSCULP32K */
		*freq = 32768U;
		break;
	case OSC32KCTRL_RTCCTRL_RTCSEL_XOSC1K_Val:
		/* 1 kHz from XOSC32K (requires EN1K set) */
		{
			uint32_t mask = OSC32KCTRL_XOSC32K_ENABLE_Msk |
					OSC32KCTRL_XOSC32K_EN1K_Msk;
			*freq = ((osc32k->OSC32KCTRL_XOSC32K & mask) == mask) ? 1024U : 0U;
		}
		break;
	default:
		*freq = 0;
		return -ENOTSUP;
	}
	return 0;
}

#define GCLKGEN_POWER_DIV_MAX 29

static int clock_get_rate_gclkgen(const struct device *dev,
				  enum clock_mchp_ls_gclkgen gclkgen_id,
				  int gclkgen_called_src,
				  uint32_t *freq)
{
	const struct clock_mchp_config *config = dev->config;
	gclk_registers_t       *gclk  = config->gclk_regs;
	osc32kctrl_registers_t *osc32k = config->osc32kctrl_regs;
	struct clock_mchp_data *data   = dev->data;
	enum clock_mchp_ls_gclk_src_clock src;
	uint32_t src_freq = 0, mask;
	uint16_t div;
	bool power_div;
	int  ret = 0;

	/* Generator off? */
	if (clock_mchp_get_status(dev,
		(clock_control_subsys_t)MCHP_CLOCK_LS_DERIVE_ID(
			SUBSYS_TYPE_GCLKGEN, MBUS_NA, MMASK_NA, GCLK_PH_NA,
			(uint8_t)gclkgen_id)) != CLOCK_CONTROL_STATUS_ON) {
		*freq = 0;
		return 0;
	}

	src = (enum clock_mchp_ls_gclk_src_clock)(
		(gclk->GCLK_GENCTRL[gclkgen_id] & GCLK_GENCTRL_SRC_Msk) >>
		GCLK_GENCTRL_SRC_Pos);

	/* Guard against circular dependency */
	if ((int)src == gclkgen_called_src) {
		return -ENOTSUP;
	}

	switch (src) {
	case CLOCK_MCHP_LS_GCLK_SRC_OSC16M:
		ret = clock_get_rate_osc16m(dev, &src_freq);
		break;
	case CLOCK_MCHP_LS_GCLK_SRC_DFLL48M:
		src_freq = 48000000U;
		break;
	case CLOCK_MCHP_LS_GCLK_SRC_FDPLL96M:
		ret = clock_get_rate_fdpll(dev, &src_freq);
		break;
	case CLOCK_MCHP_LS_GCLK_SRC_OSCULP32K:
		src_freq = 32768U;
		break;
	case CLOCK_MCHP_LS_GCLK_SRC_XOSC32K:
		mask = OSC32KCTRL_XOSC32K_ENABLE_Msk | OSC32KCTRL_XOSC32K_EN32K_Msk;
		src_freq = ((osc32k->OSC32KCTRL_XOSC32K & mask) == mask) ? 32768U : 0U;
		break;
	case CLOCK_MCHP_LS_GCLK_SRC_GCLKPIN:
		src_freq = (gclkgen_id <= (enum clock_mchp_ls_gclkgen)GCLK_IO_MAX)
				   ? data->gclkpin_freq[gclkgen_id]
				   : 0U;
		break;
	case CLOCK_MCHP_LS_GCLK_SRC_GCLKGEN1:
		ret = (gclkgen_id == CLOCK_MCHP_LS_GCLKGEN_GEN1)
			      ? -ELOOP
			      : clock_get_rate_gclkgen(dev, CLOCK_MCHP_LS_GCLKGEN_GEN1,
						       (int)CLOCK_MCHP_LS_GCLK_SRC_MAX + 1,
						       &src_freq);
		break;
	default:
		src_freq = 0;
		break;
	}

	if (ret != 0) {
		return ret;
	}

	power_div = (((gclk->GCLK_GENCTRL[gclkgen_id] & GCLK_GENCTRL_DIVSEL_Msk) >>
		      GCLK_GENCTRL_DIVSEL_Pos) != GCLK_GENCTRL_DIVSEL_DIV1_Val);

	div = (uint16_t)((gclk->GCLK_GENCTRL[gclkgen_id] & GCLK_GENCTRL_DIV_Msk) >>
			 GCLK_GENCTRL_DIV_Pos);

	/* GEN1 has a 16-bit div field; others are 8-bit */
	if (gclkgen_id != CLOCK_MCHP_LS_GCLKGEN_GEN1) {
		div = div & 0xFFu;
	}

	if (power_div) {
		if (div > GCLKGEN_POWER_DIV_MAX) {
			div = GCLKGEN_POWER_DIV_MAX;
		}
		div = (uint16_t)(1u << (div + 1u));
	}
	if (div == 0) {
		div = 1;
	}

	*freq = src_freq / div;
	return 0;
}

#endif /* CONFIG_CLOCK_CONTROL_MCHP_GET_RATE */

/* ---------- Runtime configure helpers ---------- */

#if CONFIG_CLOCK_CONTROL_MCHP_CONFIG_RUNTIME

static void clock_configure_osc16m(const struct device *dev, void *req_config)
{
	const struct clock_mchp_config *config = dev->config;
	oscctrl_registers_t *osc = config->oscctrl_regs;
	struct clock_mchp_subsys_osc16m_config *c =
		(struct clock_mchp_subsys_osc16m_config *)req_config;
	uint8_t val8;

	val8 = osc->OSCCTRL_OSC16MCTRL;
	val8 &= ~(OSCCTRL_OSC16MCTRL_RUNSTDBY_Msk |
		  OSCCTRL_OSC16MCTRL_ONDEMAND_Msk |
		  OSCCTRL_OSC16MCTRL_FSEL_Msk);
	val8 |= (c->run_in_standby_en ? OSCCTRL_OSC16MCTRL_RUNSTDBY(1) : 0);
	val8 |= (c->on_demand_en      ? OSCCTRL_OSC16MCTRL_ONDEMAND(1) : 0);
	val8 |= OSCCTRL_OSC16MCTRL_FSEL(c->fsel);
	osc->OSCCTRL_OSC16MCTRL = val8;
}

static void clock_configure_fdpll(const struct device *dev, void *req_config)
{
	const struct clock_mchp_config *config = dev->config;
	oscctrl_registers_t *osc  = config->oscctrl_regs;
	struct clock_mchp_subsys_fdpll_config *fc =
		(struct clock_mchp_subsys_fdpll_config *)req_config;
	uint32_t val32;
	uint8_t  val8;

	val32 = osc->OSCCTRL_DPLLCTRLB;
	val32 &= ~(OSCCTRL_DPLLCTRLB_REFCLK_Msk | OSCCTRL_DPLLCTRLB_DIV_Msk);
	if (fc->refclk == CLOCK_MCHP_LS_FDPLL_REFCLK_XOSC32K) {
		val32 |= OSCCTRL_DPLLCTRLB_REFCLK(DPLL_REFCLK_XOSC32K_VAL);
	} else {
		val32 |= OSCCTRL_DPLLCTRLB_REFCLK(DPLL_REFCLK_GCLK_VAL);
	}
	val32 |= OSCCTRL_DPLLCTRLB_DIV(fc->clock_div);
	osc->OSCCTRL_DPLLCTRLB = val32;

	val32 = osc->OSCCTRL_DPLLRATIO;
	val32 &= ~(OSCCTRL_DPLLRATIO_LDRFRAC_Msk | OSCCTRL_DPLLRATIO_LDR_Msk);
	val32 |= OSCCTRL_DPLLRATIO_LDRFRAC(fc->loop_div_frac);
	val32 |= OSCCTRL_DPLLRATIO_LDR(fc->loop_div_int);
	osc->OSCCTRL_DPLLRATIO = val32;

	val8 = osc->OSCCTRL_DPLLCTRLA;
	val8 &= ~(OSCCTRL_DPLLCTRLA_RUNSTDBY_Msk | OSCCTRL_DPLLCTRLA_ONDEMAND_Msk);
	val8 |= (fc->run_in_standby_en ? OSCCTRL_DPLLCTRLA_RUNSTDBY(1) : 0);
	val8 |= (fc->on_demand_en      ? OSCCTRL_DPLLCTRLA_ONDEMAND(1) : 0);
	osc->OSCCTRL_DPLLCTRLA = val8;
}

static void clock_configure_gclkgen(const struct device *dev, uint8_t inst, void *req_config)
{
	const struct clock_mchp_config *config = dev->config;
	gclk_registers_t *gclk = config->gclk_regs;
	struct clock_mchp_subsys_gclkgen_config *gc =
		(struct clock_mchp_subsys_gclkgen_config *)req_config;
	uint32_t val32;

	val32 = gclk->GCLK_GENCTRL[inst];
	val32 &= ~(GCLK_GENCTRL_RUNSTDBY_Msk | GCLK_GENCTRL_SRC_Msk | GCLK_GENCTRL_DIV_Msk);
	val32 |= (gc->run_in_standby_en ? GCLK_GENCTRL_RUNSTDBY(1) : 0);
	val32 |= GCLK_GENCTRL_SRC(gc->src);
	if ((inst == (uint8_t)CLOCK_MCHP_LS_GCLKGEN_GEN1) || (gc->div_factor <= 0xFFu)) {
		val32 |= GCLK_GENCTRL_DIV(gc->div_factor);
	}
	gclk->GCLK_GENCTRL[inst] = val32;
}

#endif /* CONFIG_CLOCK_CONTROL_MCHP_CONFIG_RUNTIME */

/* ---------- Zephyr clock_control API ---------- */

static int clock_mchp_on(const struct device *dev, clock_control_subsys_t sys)
{
	const struct clock_mchp_config *config = dev->config;
	osc32kctrl_registers_t *osc32k = config->osc32kctrl_regs;
	union clock_mchp_subsys subsys = {.val = (uint32_t)sys};
	enum clock_control_status status;
	uint32_t waited_ms = 0;
	int ret = -ENOTSUP;

	if (clock_check_subsys(subsys) != 0) {
		return -ENOTSUP;
	}

	status = clock_mchp_get_status(dev, sys);
	if (status == CLOCK_CONTROL_STATUS_ON) {
		return -EALREADY;
	}

	ret = clock_on(config, subsys);
	if (ret != 0) {
		return ret;
	}

	/* Wait for ready */
	while (waited_ms < config->on_timeout_ms) {
		if (subsys.bits.type == SUBSYS_TYPE_XOSC32K) {
			if ((osc32k->OSC32KCTRL_STATUS &
			     OSC32KCTRL_STATUS_XOSC32KRDY_Msk) != 0) {
				return 0;
			}
		} else {
			if (clock_mchp_get_status(dev, sys) == CLOCK_CONTROL_STATUS_ON) {
				return 0;
			}
		}

		if (!k_is_pre_kernel() && k_current_get() != NULL) {
			k_sleep(K_MSEC(1));
			waited_ms++;
		} else {
			/* Pre-kernel: busy-wait briefly */
			k_busy_wait(1000);
			waited_ms++;
		}
	}

	return -ETIMEDOUT;
}

static int clock_mchp_off(const struct device *dev, clock_control_subsys_t sys)
{
	const struct clock_mchp_config *config = dev->config;
	union clock_mchp_subsys subsys = {.val = (uint32_t)sys};

	if (clock_check_subsys(subsys) != 0) {
		return -ENOTSUP;
	}
	return clock_off(config, subsys);
}

static enum clock_control_status clock_mchp_get_status(const struct device *dev,
						       clock_control_subsys_t sys)
{
	union clock_mchp_subsys subsys = {.val = (uint32_t)sys};

	if (clock_check_subsys(subsys) != 0) {
		return CLOCK_CONTROL_STATUS_UNKNOWN;
	}
	return clock_get_status(dev, sys);
}

#if CONFIG_CLOCK_CONTROL_MCHP_GET_RATE
static int clock_mchp_get_rate(const struct device *dev, clock_control_subsys_t sys,
			       uint32_t *freq)
{
	const struct clock_mchp_config *config = dev->config;
	union clock_mchp_subsys subsys = {.val = (uint32_t)sys};
	uint8_t inst = subsys.bits.inst;
	uint32_t gclkgen_src_freq = 0;
	uint8_t cpu_div, gclkperiph_src;
	int ret = 0;

	if (clock_check_subsys(subsys) != 0) {
		return -ENOTSUP;
	}
	if (clock_mchp_get_status(dev, sys) != CLOCK_CONTROL_STATUS_ON) {
		*freq = 0;
		return 0;
	}

	switch (subsys.bits.type) {
	case SUBSYS_TYPE_OSC16M:
		ret = clock_get_rate_osc16m(dev, freq);
		break;
	case SUBSYS_TYPE_FDPLL:
		ret = clock_get_rate_fdpll(dev, freq);
		break;
	case SUBSYS_TYPE_RTC:
		ret = clock_get_rate_rtc(dev, freq);
		break;
	case SUBSYS_TYPE_XOSC32K:
		*freq = (inst == INST_XOSC32K_XOSC1K) ? 1024U : 32768U;
		break;
	case SUBSYS_TYPE_OSCULP32K:
		*freq = 32768U;
		break;
	case SUBSYS_TYPE_GCLKGEN:
		ret = clock_get_rate_gclkgen(dev, (enum clock_mchp_ls_gclkgen)inst,
					     (int)CLOCK_MCHP_LS_GCLK_SRC_MAX + 1, freq);
		break;
	case SUBSYS_TYPE_GCLKPERIPH:
		gclkperiph_src =
			(config->gclk_regs->GCLK_PCHCTRL[subsys.bits.gclkperiph] &
			 GCLK_PCHCTRL_GEN_Msk) >>
			GCLK_PCHCTRL_GEN_Pos;
		ret = clock_get_rate_gclkgen(dev, (enum clock_mchp_ls_gclkgen)gclkperiph_src,
					     (int)CLOCK_MCHP_LS_GCLK_SRC_MAX + 1, freq);
		break;
	case SUBSYS_TYPE_MCLKCPU:
	case SUBSYS_TYPE_MCLKPERIPH:
		ret = clock_get_rate_gclkgen(dev, CLOCK_MCHP_LS_GCLKGEN_GEN0,
					     (int)CLOCK_MCHP_LS_GCLK_SRC_MAX + 1,
					     &gclkgen_src_freq);
		if (ret == 0) {
			cpu_div = (config->mclk_regs->MCLK_CPUDIV & MCLK_CPUDIV_CPUDIV_Msk) >>
				  MCLK_CPUDIV_CPUDIV_Pos;
			*freq = (cpu_div != 0) ? (gclkgen_src_freq / cpu_div) : gclkgen_src_freq;
		}
		break;
	default:
		ret = -ENOTSUP;
		break;
	}
	return ret;
}
#endif /* CONFIG_CLOCK_CONTROL_MCHP_GET_RATE */

#if CONFIG_CLOCK_CONTROL_MCHP_CONFIG_RUNTIME
static int clock_mchp_configure(const struct device *dev, clock_control_subsys_t sys,
				void *req_config)
{
	const struct clock_mchp_config *config = dev->config;
	osc32kctrl_registers_t *osc32k = config->osc32kctrl_regs;
	gclk_registers_t       *gclk   = config->gclk_regs;
	union clock_mchp_subsys subsys  = {.val = (uint32_t)sys};
	uint16_t inst = subsys.bits.inst;
	uint32_t val32;
	uint16_t val16;

	if (req_config == NULL) {
		return -EINVAL;
	}
	if (clock_check_subsys(subsys) != 0) {
		return -ENOTSUP;
	}

	switch (subsys.bits.type) {
	case SUBSYS_TYPE_OSC16M:
		clock_configure_osc16m(dev, req_config);
		break;
	case SUBSYS_TYPE_FDPLL:
		clock_configure_fdpll(dev, req_config);
		break;
	case SUBSYS_TYPE_RTC: {
		struct clock_mchp_subsys_rtc_config *rtc =
			(struct clock_mchp_subsys_rtc_config *)req_config;
		osc32k->OSC32KCTRL_RTCCTRL = OSC32KCTRL_RTCCTRL_RTCSEL(rtc->src);
		break;
	}
	case SUBSYS_TYPE_XOSC32K: {
		struct clock_mchp_subsys_xosc32k_config *xc =
			(struct clock_mchp_subsys_xosc32k_config *)req_config;
		val16 = osc32k->OSC32KCTRL_XOSC32K;
		val16 &= ~(OSC32KCTRL_XOSC32K_RUNSTDBY_Msk | OSC32KCTRL_XOSC32K_ONDEMAND_Msk);
		val16 |= (xc->run_in_standby_en ? OSC32KCTRL_XOSC32K_RUNSTDBY(1) : 0);
		val16 |= (xc->on_demand_en      ? OSC32KCTRL_XOSC32K_ONDEMAND(1) : 0);
		osc32k->OSC32KCTRL_XOSC32K = val16;
		break;
	}
	case SUBSYS_TYPE_GCLKGEN:
		clock_configure_gclkgen(dev, (uint8_t)inst, req_config);
		break;
	case SUBSYS_TYPE_GCLKPERIPH: {
		struct clock_mchp_subsys_gclkperiph_config *gc =
			(struct clock_mchp_subsys_gclkperiph_config *)req_config;
		val32 = gclk->GCLK_PCHCTRL[subsys.bits.gclkperiph];
		val32 &= ~GCLK_PCHCTRL_GEN_Msk;
		val32 |= GCLK_PCHCTRL_GEN(gc->gclkgen_id);
		gclk->GCLK_PCHCTRL[subsys.bits.gclkperiph] = val32;
		break;
	}
	case SUBSYS_TYPE_MCLKCPU: {
		struct clock_mchp_subsys_mclkcpu_config *mc =
			(struct clock_mchp_subsys_mclkcpu_config *)req_config;
		config->mclk_regs->MCLK_CPUDIV = MCLK_CPUDIV_CPUDIV(mc->division_factor);
		break;
	}
	default:
		return -ENOTSUP;
	}
	return 0;
}
#endif /* CONFIG_CLOCK_CONTROL_MCHP_CONFIG_RUNTIME */

/* ---------- Driver initialization ---------- */

/*
 * The actual hardware clock init (OSC16M -> GCLK1 -> FDPLL96M -> GCLK0 @48MHz)
 * is performed in soc.c:soc_reset_hook() -> pic32cm_ls_clock_init().
 * This init function only sets up software state.
 */
static int clock_mchp_init(const struct device *dev)
{
	struct clock_mchp_data *data = dev->data;
	const struct clock_mchp_config *config = dev->config;

	memset(data->gclkpin_freq, 0, sizeof(data->gclkpin_freq));

	/* Read GCLK0 source from hardware (set by soc.c) */
	data->gclk0_src =
		(uint8_t)((config->gclk_regs->GCLK_GENCTRL[0] & GCLK_GENCTRL_SRC_Msk) >>
			  GCLK_GENCTRL_SRC_Pos);

	return 0;
}

static DEVICE_API(clock_control, clock_mchp_driver_api) = {
	.on         = clock_mchp_on,
	.off        = clock_mchp_off,
	.get_status = clock_mchp_get_status,
#if CONFIG_CLOCK_CONTROL_MCHP_GET_RATE
	.get_rate   = clock_mchp_get_rate,
#endif
#if CONFIG_CLOCK_CONTROL_MCHP_CONFIG_RUNTIME
	.configure  = clock_mchp_configure,
#endif
};

/*
 * Use DFP-provided hardware register base addresses directly.
 * The clock DT node has a single reg entry; the peripheral module
 * base addresses come from the device header pack macros.
 */
#define CLOCK_MCHP_LS_CONFIG_DEFN(n)					\
	static const struct clock_mchp_config clock_config_##n = {	\
		.on_timeout_ms   = 5,					\
		.mclk_regs       = MCLK_REGS,				\
		.oscctrl_regs    = OSCCTRL_REGS,			\
		.osc32kctrl_regs = OSC32KCTRL_REGS,			\
		.gclk_regs       = GCLK_REGS,				\
	}

#define CLOCK_MCHP_LS_DATA_DEFN(n) \
	static struct clock_mchp_data clock_data_##n;

#define CLOCK_MCHP_LS_DEVICE_INIT(n)					\
	CLOCK_MCHP_LS_CONFIG_DEFN(n);					\
	CLOCK_MCHP_LS_DATA_DEFN(n);					\
	DEVICE_DT_INST_DEFINE(n, clock_mchp_init, NULL,			\
			      &clock_data_##n, &clock_config_##n,	\
			      PRE_KERNEL_1,				\
			      CONFIG_CLOCK_CONTROL_INIT_PRIORITY,	\
			      &clock_mchp_driver_api);

DT_INST_FOREACH_STATUS_OKAY(CLOCK_MCHP_LS_DEVICE_INIT)
