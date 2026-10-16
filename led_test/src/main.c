/*
 * Copyright (c) 2026 Microchip Technology Inc.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>
#include <soc.h>
#include <stdint.h>

#define PA15_MASK  (1U << 15)

/* Diagnostic register captures recorded in soc.c (.noinit section) */
extern volatile uint32_t dbg_trap_code;
extern volatile uint32_t dbg_gclk_genctrl0;
extern volatile uint32_t dbg_gclk_syncbusy;
extern volatile uint32_t dbg_mclk_cpudiv;
extern volatile uint32_t dbg_oscctrl_dpllctrla;
extern volatile uint32_t dbg_oscctrl_dpllstatus;
extern volatile uint32_t dbg_pm_plcfg;
extern volatile uint32_t dbg_nvmctrl_ctrlb;

/* Zephyr GPIO Devicetree for LED0 */
#define LED0_NODE DT_ALIAS(led0)
static const struct gpio_dt_spec led0 = GPIO_DT_SPEC_GET(LED0_NODE, gpios);

/* Software delay loop that works even if SysTick / RTOS timer is not running */
static void delay_cycles(volatile uint32_t count)
{
	while (count--) {
		__asm__ volatile("nop");
	}
}

int main(void)
{
	int count = 0;

	printk("\n");
	printk("====================================================\n");
	printk("PIC32CM5164LS00048 FDPLL96M 48MHz CLOCK & LED TEST\n");
	printk("====================================================\n");

	printk(">>> Diagnostic Trap Code: %u <<<\n", (unsigned int)dbg_trap_code);
	if (dbg_trap_code == 0) {
		printk("    -> STATUS: 48 MHz FDPLL96M LOCKED & ACTIVE!\n");
	} else if (dbg_trap_code == 1) {
		printk("    -> STATUS: FDPLL lock timed out (Running on 16 MHz fallback)\n");
	} else if (dbg_trap_code == 3) {
		printk("    -> STATUS: GCLK0 switch timed out\n");
	}

	printk("\n--- Clock Registers at Early Boot ---\n");
	printk("1. GCLK_GENCTRL[0]  = 0x%08X (Source=%u, DIV=%u)\n",
	       dbg_gclk_genctrl0,
	       (unsigned int)(dbg_gclk_genctrl0 & 0x0F),
	       (unsigned int)((dbg_gclk_genctrl0 >> 16) & 0xFFFF));
	printk("2. GCLK_SYNCBUSY    = 0x%08X\n", dbg_gclk_syncbusy);
	printk("3. MCLK_CPUDIV      = 0x%08X (CPUDIV=%u)\n",
	       dbg_mclk_cpudiv, (unsigned int)dbg_mclk_cpudiv);
	printk("4. DPLLCTRLA        = 0x%08X (ENABLE=%u)\n",
	       dbg_oscctrl_dpllctrla,
	       (unsigned int)((dbg_oscctrl_dpllctrla >> 1) & 0x01));
	printk("5. DPLLSTATUS       = 0x%08X (LOCK=%u, CLKRDY=%u)\n",
	       dbg_oscctrl_dpllstatus,
	       (unsigned int)(dbg_oscctrl_dpllstatus & 0x01),
	       (unsigned int)((dbg_oscctrl_dpllstatus >> 1) & 0x01));
	printk("6. PM_PLCFG         = 0x%08X (PLSEL=%u)\n",
	       dbg_pm_plcfg, (unsigned int)(dbg_pm_plcfg & 0x03));
	printk("7. NVMCTRL_CTRLB    = 0x%08X (RWS=%u)\n",
	       dbg_nvmctrl_ctrlb, (unsigned int)((dbg_nvmctrl_ctrlb >> 1) & 0x0F));

	uint32_t src = GCLK_REGS->GCLK_GENCTRL[0] & 0x0F;
	uint32_t sleep_ms = 200;

	if (src == 0x08) {
		printk("\n>>> SUCCESS: GCLK0 is running from FDPLL96M at 48.0 MHz! <<<\n");
		sleep_ms = 100; /* Fast blink = 48 MHz */
	} else if (src == 0x05) {
		printk("\n>>> WARNING: GCLK0 is running from OSC16M at 16.0 MHz! <<<\n");
		sleep_ms = 1000; /* Slow blink = 16 MHz */
	} else {
		printk("\n>>> GCLK0 Source is 0x%X <<<\n", (unsigned int)src);
	}
	printk("====================================================\n\n");

	/* Configure PA15 (Yellow LED0) */
	if (gpio_is_ready_dt(&led0)) {
		gpio_pin_configure_dt(&led0, GPIO_OUTPUT_ACTIVE);
		printk("Zephyr GPIO driver configured for LED0 (PA15)\n");
	} else {
		printk("Zephyr GPIO driver not ready for LED0, using direct PORT registers\n");
		PORT_SEC_REGS->GROUP[0].PORT_DIRSET = PA15_MASK;
		PORT_SEC_REGS->GROUP[0].PORT_PINCFG[15] = 0;
	}

	while (1) {
		count++;

		/* Toggle PA15 (Yellow LED0) */
		if (gpio_is_ready_dt(&led0)) {
			gpio_pin_toggle_dt(&led0);
		} else {
			PORT_SEC_REGS->GROUP[0].PORT_OUTTGL = PA15_MASK;
		}

		printk("Blink count: %d (Source=0x%X, Sleep=%dms)\n", count, (unsigned int)(GCLK_REGS->GCLK_GENCTRL[0] & 0x0F), (int)sleep_ms);

		k_msleep(sleep_ms);
	}

	return 0;
}
