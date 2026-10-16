/*
 * Copyright (c) 2026 Microchip Technology Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file soc.c
 * @brief Microchip PIC32CM LS00 family initialization code
 */

#include <zephyr/devicetree.h>
#include <soc.h>

#define SRAM0_NODE DT_CHOSEN(zephyr_sram)
#define SRAM0_BASE DT_REG_ADDR(SRAM0_NODE)
#define SRAM0_SIZE DT_REG_SIZE(SRAM0_NODE)

#define TIMEOUT_CYCLES 10000U

/**
 * @brief Configure system clocks for 48 MHz operation via FDPLL96M (1 MHz ref -> 48 MHz).
 */
void pic32cm_ls_clock_init(void)
{
	/* 1. Flash wait states: 2 wait states for 48 MHz operation at PL2 */
	NVMCTRL_REGS->NVMCTRL_CTRLB = (NVMCTRL_REGS->NVMCTRL_CTRLB & ~NVMCTRL_CTRLB_RWS_Msk) | NVMCTRL_CTRLB_RWS(2);

	/* 2. Switch Power Manager to Performance Level 2 (PL2) */
	PM_REGS->PM_PLCFG = PM_PLCFG_PLSEL_PL2;
	for (volatile uint32_t t = 0; t < TIMEOUT_CYCLES; t++) {
		if (PM_REGS->PM_INTFLAG & PM_INTFLAG_PLRDY_Msk) {
			PM_REGS->PM_INTFLAG = PM_INTFLAG_PLRDY_Msk;
			break;
		}
	}

	/* 3. Configure OSC16M at 16 MHz as a fallback/intermediate clock */
	OSCCTRL_REGS->OSCCTRL_OSC16MCTRL = OSCCTRL_OSC16MCTRL_FSEL_16MHZ | OSCCTRL_OSC16MCTRL_ENABLE(1);
	for (volatile uint32_t t = 0; t < TIMEOUT_CYCLES; t++) {
		if (OSCCTRL_REGS->OSCCTRL_STATUS & OSCCTRL_STATUS_OSC16MRDY_Msk) {
			break;
		}
	}

	/* 4. Configure and Start DFLL48M at 48 MHz */
	/* 4a. Read factory COARSE calibration from NVM OTP Software Calibration Area */
	uint32_t sw_calib = *((volatile uint32_t *)0x00806020U);
	uint32_t coarse = (sw_calib >> 25) & 0x3FU;
	if (coarse == 0U || coarse == 0x3FU) {
		coarse = 32U; /* Mid-scale fallback */
	}

	/* 4b. Enable DFLL48M with ONDEMAND = 0 (open-loop) */
	OSCCTRL_REGS->OSCCTRL_DFLLCTRL = OSCCTRL_DFLLCTRL_ENABLE(1);
	for (volatile uint32_t t = 0; t < TIMEOUT_CYCLES; t++) {
		if (OSCCTRL_REGS->OSCCTRL_STATUS & OSCCTRL_STATUS_DFLLRDY_Msk) {
			break;
		}
	}

	/* 4c. Now that DFLLRDY is 1, load factory COARSE calibration + midscale FINE */
	OSCCTRL_REGS->OSCCTRL_DFLLVAL = OSCCTRL_DFLLVAL_COARSE(coarse) |
					OSCCTRL_DFLLVAL_FINE(512U);
	for (volatile uint32_t t = 0; t < TIMEOUT_CYCLES; t++) {
		if (OSCCTRL_REGS->OSCCTRL_STATUS & OSCCTRL_STATUS_DFLLRDY_Msk) {
			break;
		}
	}

	/* 5. Switch GCLK0 to DFLL48M (48 MHz) */
	GCLK_REGS->GCLK_GENCTRL[0] = GCLK_GENCTRL_SRC_DFLL48M | GCLK_GENCTRL_GENEN(1);
	for (volatile uint32_t t = 0; t < TIMEOUT_CYCLES; t++) {
		if (!(GCLK_REGS->GCLK_SYNCBUSY & GCLK_SYNCBUSY_GENCTRL0_Msk)) {
			break;
		}
	}

	/* 11. Ensure CPU divisor is 1 */
	MCLK_REGS->MCLK_CPUDIV = MCLK_CPUDIV_CPUDIV_DIV1;

	/* 12. Enable PORT, SERCOM0 & SERCOM3 APB clocks */
	MCLK_REGS->MCLK_APBAMASK |= MCLK_APBAMASK_PORT_Msk;
	MCLK_REGS->MCLK_APBCMASK |= MCLK_APBCMASK_SERCOM0_Msk | MCLK_APBCMASK_SERCOM3_Msk;

	/* 13. Allow Non-Secure access to PORTA and PORTB pins (ARM TrustZone) */
	PORT_REGS->GROUP[0].PORT_NONSEC = 0xFFFFFFFFU;
	PORT_REGS->GROUP[1].PORT_NONSEC = 0xFFFFFFFFU;

	/* 14. Route GCLK0 (48 MHz) to SERCOM0 (Ch 17) and SERCOM3 (Ch 20) */
	GCLK_REGS->GCLK_PCHCTRL[17] = GCLK_PCHCTRL_GEN_GCLK0 | GCLK_PCHCTRL_CHEN(1);
	GCLK_REGS->GCLK_PCHCTRL[20] = GCLK_PCHCTRL_GEN_GCLK0 | GCLK_PCHCTRL_CHEN(1);
}

/**
 * @brief Reset hook to run SoC-specific initialization.
 *
 * Calls clock initialization before C runtime environment setup.
 */
void soc_reset_hook(void)
{
	pic32cm_ls_clock_init();
}
