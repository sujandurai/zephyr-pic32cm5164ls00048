/*
 * Copyright (c) 2026 Microchip Technology Inc.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/**
 * @file soc.c
 * @brief Microchip PIC32CM LS00 family initialization code
 *
 * Clock architecture:
 *   OSC16M (16 MHz) -> GCLK1 (/16 = 1.0 MHz ref) -> FDPLL96M (x48 = 48 MHz)
 *   -> GCLK0 -> CPU (48 MHz)
 *
 * Key sync requirements (from PIC32CM LS datasheet):
 *   1. After DPLLRATIO write: wait DPLLSYNCBUSY.DPLLRATIO
 *   2. After DPLLCTRLA.ENABLE write: wait DPLLSYNCBUSY.ENABLE
 *      (DPLLSTATUS is UNDEFINED until DPLLSYNCBUSY.ENABLE clears)
 *   3. After GCLK_GENCTRL write: wait GCLK_SYNCBUSY.GENCTRLn
 *   4. GCLK_GENCTRL.DIV=0 in linear mode (DIVSEL=0) = divide by 1
 */

#include <zephyr/devicetree.h>
#include <soc.h>

/* Timeout for all polling loops (cycles at 16 MHz) */
#define TIMEOUT_CYCLES 4000000U

/*
 * Debug variables placed in .noinit so the C runtime does NOT zero/overwrite
 * them before main() reads them. soc.c writes them; main() reads them.
 *
 * dbg_trap_code values:
 *   0 = Success (48 MHz active)
 *   1 = FDPLL did not lock (DPLLSTATUS timeout)
 *   2 = DPLLSYNCBUSY.ENABLE did not clear
 *   3 = GCLK0 sync timeout
 */
volatile uint32_t dbg_trap_code          __attribute__((section(".noinit")));
volatile uint32_t dbg_gclk_genctrl0      __attribute__((section(".noinit")));
volatile uint32_t dbg_gclk_syncbusy      __attribute__((section(".noinit")));
volatile uint32_t dbg_mclk_cpudiv        __attribute__((section(".noinit")));
volatile uint32_t dbg_oscctrl_dpllctrla  __attribute__((section(".noinit")));
volatile uint32_t dbg_oscctrl_dpllstatus __attribute__((section(".noinit")));
volatile uint32_t dbg_pm_plcfg           __attribute__((section(".noinit")));
volatile uint32_t dbg_nvmctrl_ctrlb      __attribute__((section(".noinit")));

void pic32cm_ls_clock_init(void)
{
	volatile uint32_t t;

	/* Initialize debug variables */
	dbg_trap_code          = 0;
	dbg_gclk_genctrl0      = 0;
	dbg_gclk_syncbusy      = 0;
	dbg_mclk_cpudiv        = 0;
	dbg_oscctrl_dpllctrla  = 0;
	dbg_oscctrl_dpllstatus = 0;
	dbg_pm_plcfg           = 0;
	dbg_nvmctrl_ctrlb      = 0;

	/* ------------------------------------------------------------------
	 * Step 0: Enable PORT APB clock, unlock TrustZone, light LED (PA15)
	 * ------------------------------------------------------------------ */
	MCLK_REGS->MCLK_APBAMASK |= MCLK_APBAMASK_PORT_Msk;
	PORT_SEC_REGS->GROUP[0].PORT_NONSEC = 0xFFFFFFFFU;
	PORT_SEC_REGS->GROUP[1].PORT_NONSEC = 0xFFFFFFFFU;

	/* PA15 = output, drive LOW = LED ON (active-low) */
	PORT_SEC_REGS->GROUP[0].PORT_DIRSET   = (1U << 15);
	PORT_SEC_REGS->GROUP[0].PORT_PINCFG[15] = 0;
	PORT_SEC_REGS->GROUP[0].PORT_OUTCLR   = (1U << 15);

	/* ------------------------------------------------------------------
	 * Step 1: Flash wait states = 2 (required for 48 MHz at PL2)
	 *   CRITICAL: PIC32CM LS boots in Secure mode!
	 *   NVMCTRL is secure-only, so writes to NVMCTRL_REGS (0x41004000)
	 *   are dropped. Must write NVMCTRL_SEC_REGS (0x41005000)!
	 * ------------------------------------------------------------------ */
#if defined(NVMCTRL_SEC_REGS)
	NVMCTRL_SEC_REGS->NVMCTRL_CTRLB =
		(NVMCTRL_SEC_REGS->NVMCTRL_CTRLB & ~NVMCTRL_CTRLB_RWS_Msk) |
		NVMCTRL_CTRLB_RWS(2);
#endif
	NVMCTRL_REGS->NVMCTRL_CTRLB =
		(NVMCTRL_REGS->NVMCTRL_CTRLB & ~NVMCTRL_CTRLB_RWS_Msk) |
		NVMCTRL_CTRLB_RWS(2);

	/* ------------------------------------------------------------------
	 * Step 2: Switch Power Manager to Performance Level 2 (PL2)
	 * ------------------------------------------------------------------ */
	PM_REGS->PM_PLCFG = PM_PLCFG_PLSEL_PL2;
	for (t = 0; t < TIMEOUT_CYCLES; t++) {
		if (PM_REGS->PM_INTFLAG & PM_INTFLAG_PLRDY_Msk) {
			PM_REGS->PM_INTFLAG = PM_INTFLAG_PLRDY_Msk;
			break;
		}
	}

	/* ------------------------------------------------------------------
	 * Step 2b: Enable VREGPLL voltage regulator in SUPC for VDDPLL
	 *   Required to power the FDPLL96M analog core
	 * ------------------------------------------------------------------ */
	SUPC_REGS->SUPC_VREGPLL = SUPC_VREGPLL_ENABLE(1);
	for (t = 0; t < TIMEOUT_CYCLES; t++) {
		if (SUPC_REGS->SUPC_STATUS & SUPC_STATUS_VCOREPLLRDY_Msk) {
			break;
		}
	}

	/* ------------------------------------------------------------------
	 * Step 3: Configure OSC16M at 16 MHz, wait for ready
	 * ------------------------------------------------------------------ */
	OSCCTRL_REGS->OSCCTRL_OSC16MCTRL = OSCCTRL_OSC16MCTRL_FSEL_16MHZ |
					   OSCCTRL_OSC16MCTRL_ONDEMAND(0) |
					   OSCCTRL_OSC16MCTRL_ENABLE(1);
	for (t = 0; t < TIMEOUT_CYCLES; t++) {
		if (OSCCTRL_REGS->OSCCTRL_STATUS & OSCCTRL_STATUS_OSC16MRDY_Msk) {
			break;
		}
	}

	/* ------------------------------------------------------------------
	 * Step 4a: GCLK1 = OSC16M / 16 = 1.0 MHz (FDPLL reference)
	 *   DIV=16, DIVSEL=0 (linear), so actual division = 16
	 * ------------------------------------------------------------------ */
	GCLK_REGS->GCLK_GENCTRL[1] = GCLK_GENCTRL_SRC_OSC16M |
				     GCLK_GENCTRL_DIV(16U) |
				     GCLK_GENCTRL_GENEN(1);
	for (t = 0; t < TIMEOUT_CYCLES; t++) {
		if (!(GCLK_REGS->GCLK_SYNCBUSY & GCLK_SYNCBUSY_GENCTRL1_Msk)) {
			break;
		}
	}

	/* ------------------------------------------------------------------
	 * Step 4b: Connect GCLK1 to FDPLL peripheral clock channel 0
	 * ------------------------------------------------------------------ */
	GCLK_REGS->GCLK_PCHCTRL[OSCCTRL_GCLK_ID_FDPLL] =
		GCLK_PCHCTRL_GEN_GCLK1 | GCLK_PCHCTRL_CHEN(1);
	for (t = 0; t < TIMEOUT_CYCLES; t++) {
		if (GCLK_REGS->GCLK_PCHCTRL[OSCCTRL_GCLK_ID_FDPLL] & GCLK_PCHCTRL_CHEN_Msk) {
			break;
		}
	}

	/* ------------------------------------------------------------------
	 * Step 4c: DPLL ratio — (LDR+1) * 1.0 MHz = 48.0 MHz
	 *   Write DPLLRATIO BEFORE enabling the DPLL, then wait for sync
	 * ------------------------------------------------------------------ */
	OSCCTRL_REGS->OSCCTRL_DPLLRATIO = OSCCTRL_DPLLRATIO_LDR(47U) |
					  OSCCTRL_DPLLRATIO_LDRFRAC(0U);
	for (t = 0; t < TIMEOUT_CYCLES; t++) {
		if (!(OSCCTRL_REGS->OSCCTRL_DPLLSYNCBUSY &
		      OSCCTRL_DPLLSYNCBUSY_DPLLRATIO_Msk)) {
			break;
		}
	}

	/* ------------------------------------------------------------------
	 * Step 4d: DPLLCTRLB — reference = GCLK (value 0x2)
	 *   OSCCTRL_DPLLCTRLB_REFCLK_GCLK_Val = 0x2 = GCLK reference
	 *   DIV=0 → no extra division of the reference
	 * ------------------------------------------------------------------ */
	OSCCTRL_REGS->OSCCTRL_DPLLCTRLB = OSCCTRL_DPLLCTRLB_REFCLK_GCLK |
					  OSCCTRL_DPLLCTRLB_DIV(0U);

	/* ------------------------------------------------------------------
	 * Step 4e: Enable FDPLL, wait for DPLLSYNCBUSY.ENABLE to clear
	 *   CRITICAL: DPLLSTATUS is UNDEFINED while ENABLE sync is pending!
	 * ------------------------------------------------------------------ */
	OSCCTRL_REGS->OSCCTRL_DPLLCTRLA = OSCCTRL_DPLLCTRLA_ENABLE(1) |
					  OSCCTRL_DPLLCTRLA_ONDEMAND(0);

	bool enable_synced = false;

	for (t = 0; t < TIMEOUT_CYCLES; t++) {
		if (!(OSCCTRL_REGS->OSCCTRL_DPLLSYNCBUSY &
		      OSCCTRL_DPLLSYNCBUSY_ENABLE_Msk)) {
			enable_synced = true;
			break;
		}
	}

	if (!enable_synced) {
		dbg_trap_code = 2; /* DPLLSYNCBUSY.ENABLE never cleared */
		goto record_and_exit;
	}

	/* ------------------------------------------------------------------
	 * Step 4f: Wait for FDPLL to lock (LOCK=1 and CLKRDY=1)
	 * ------------------------------------------------------------------ */
	{
		bool dpll_ready = false;

		for (t = 0; t < TIMEOUT_CYCLES; t++) {
			uint8_t st = OSCCTRL_REGS->OSCCTRL_DPLLSTATUS;

			if ((st & (OSCCTRL_DPLLSTATUS_LOCK_Msk |
				   OSCCTRL_DPLLSTATUS_CLKRDY_Msk)) ==
			    (OSCCTRL_DPLLSTATUS_LOCK_Msk |
			     OSCCTRL_DPLLSTATUS_CLKRDY_Msk)) {
				dpll_ready = true;
				break;
			}
		}

		if (!dpll_ready) {
			dbg_trap_code = 1; /* FDPLL did not lock */
			goto record_and_exit;
		}
	}

	/* ------------------------------------------------------------------
	 * Step 4g: Switch GCLK0 to FDPLL96M (48 MHz)
	 *   DIV=0 in linear mode (DIVSEL=0) = divide by 1 = pass-through
	 * ------------------------------------------------------------------ */
	while (GCLK_REGS->GCLK_SYNCBUSY & GCLK_SYNCBUSY_GENCTRL0_Msk) {
	}

	GCLK_REGS->GCLK_GENCTRL[0] = GCLK_GENCTRL_SRC_FDPLL96M |
				     GCLK_GENCTRL_DIV(0U) |
				     GCLK_GENCTRL_GENEN(1);
	{
		bool gclk0_synced = false;

		for (t = 0; t < TIMEOUT_CYCLES; t++) {
			if (!(GCLK_REGS->GCLK_SYNCBUSY &
			      GCLK_SYNCBUSY_GENCTRL0_Msk)) {
				gclk0_synced = true;
				break;
			}
		}
		if (!gclk0_synced) {
			dbg_trap_code = 3; /* GCLK0 sync timeout */
			goto record_and_exit;
		}
	}

	/* ------------------------------------------------------------------
	 * Step 4h: Set MCLK CPU divider to 1 (48 MHz to CPU)
	 * ------------------------------------------------------------------ */
	MCLK_REGS->MCLK_CPUDIV = MCLK_CPUDIV_CPUDIV_DIV1;

	/* dbg_trap_code = 0 = success */
	dbg_trap_code = 0;

record_and_exit:
	/* Record register snapshot for main() to print */
	dbg_gclk_genctrl0      = GCLK_REGS->GCLK_GENCTRL[0];
	dbg_gclk_syncbusy      = GCLK_REGS->GCLK_SYNCBUSY;
	dbg_mclk_cpudiv        = MCLK_REGS->MCLK_CPUDIV;
	dbg_oscctrl_dpllctrla  = OSCCTRL_REGS->OSCCTRL_DPLLCTRLA;
	dbg_oscctrl_dpllstatus = OSCCTRL_REGS->OSCCTRL_DPLLSTATUS;
	dbg_pm_plcfg           = PM_REGS->PM_PLCFG;
#if defined(NVMCTRL_SEC_REGS)
	dbg_nvmctrl_ctrlb      = NVMCTRL_SEC_REGS->NVMCTRL_CTRLB;
#else
	dbg_nvmctrl_ctrlb      = NVMCTRL_REGS->NVMCTRL_CTRLB;
#endif
	__DSB();
	__ISB();

	/* ------------------------------------------------------------------
	 * Step 5: Enable SERCOM clocks for UART (regardless of clock result)
	 * ------------------------------------------------------------------ */
	MCLK_REGS->MCLK_APBCMASK |= MCLK_APBCMASK_SERCOM0_Msk |
				     MCLK_APBCMASK_SERCOM3_Msk;
	GCLK_REGS->GCLK_PCHCTRL[17] = GCLK_PCHCTRL_GEN_GCLK0 | GCLK_PCHCTRL_CHEN(1);
	GCLK_REGS->GCLK_PCHCTRL[20] = GCLK_PCHCTRL_GEN_GCLK0 | GCLK_PCHCTRL_CHEN(1);
}

/**
 * @brief Reset hook — called very early before C runtime initializes.
 */
void soc_reset_hook(void)
{
	pic32cm_ls_clock_init();
}
