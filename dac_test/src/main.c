#include <zephyr/kernel.h>
#include <zephyr/drivers/dac.h>
#include <zephyr/sys/printk.h>
#include <soc.h>

#define DAC_NODE DT_NODELABEL(dac)
static const struct device *const dac_dev = DEVICE_DT_GET(DAC_NODE);

/* 12-bit DAC: 2048 counts / 4095 * 3.3V = 1.65 V */
#define DAC_50_PERCENT_COUNTS  2048

static const struct dac_channel_cfg dac_ch_cfg = {
	.channel_id = 0,
	.resolution = 12,
};

int main(void)
{
	printk("\n============================================\n");
	printk("  PA02 LOCKED TO CONSTANT 1.65 V (50%% DAC)\n");
	printk("============================================\n");

	if (!device_is_ready(dac_dev)) {
		printk("Error: DAC device not ready!\n");
		return 0;
	}

	/* 1. Setup through Zephyr driver */
	dac_channel_setup(dac_dev, &dac_ch_cfg);

	/* 2. Connect physical pin PA02 to DAC VOUT0 (Function B) */
	PORT_REGS->GROUP[0].PORT_WRCONFIG =
		PORT_WRCONFIG_WRPINCFG(1) |
		PORT_WRCONFIG_WRPMUX(1) |
		PORT_WRCONFIG_PMUX(PORT_PMUX_PMUXE_B_Val) | /* Function B = DAC */
		PORT_WRCONFIG_PMUXEN(1) |
		PORT_WRCONFIG_PINMASK(1U << 2);

#if defined(PORT_SEC_REGS)
	PORT_SEC_REGS->GROUP[0].PORT_WRCONFIG =
		PORT_WRCONFIG_WRPINCFG(1) |
		PORT_WRCONFIG_WRPMUX(1) |
		PORT_WRCONFIG_PMUX(PORT_PMUX_PMUXE_B_Val) |
		PORT_WRCONFIG_PMUXEN(1) |
		PORT_WRCONFIG_PINMASK(1U << 2);
#endif

	/* 3. Configure DAC hardware for Single-ended, full drive */
	DAC_REGS->DAC_CTRLA &= ~DAC_CTRLA_ENABLE_Msk;
	while (DAC_REGS->DAC_SYNCBUSY & DAC_SYNCBUSY_ENABLE_Msk) {}

	DAC_REGS->DAC_CTRLB = DAC_CTRLB_REFSEL_AVDD;

	DAC_REGS->DAC_DACCTRL[0] = DAC_DACCTRL_ENABLE_Msk |
	                           DAC_DACCTRL_CCTRL_CC12M |
	                           DAC_DACCTRL_RUNSTDBY_Msk;

	DAC_REGS->DAC_CTRLA |= DAC_CTRLA_ENABLE_Msk;
	while (DAC_REGS->DAC_SYNCBUSY & DAC_SYNCBUSY_ENABLE_Msk) {}

	/* 4. Write 2048 counts (1.65 V) to DAC */
	DAC_REGS->DAC_DATA[0] = DAC_50_PERCENT_COUNTS;
	while (DAC_REGS->DAC_SYNCBUSY & DAC_SYNCBUSY_DATA0_Msk) {}

	printk("DAC output locked at constant 1.65 V on PA02.\n");

	while (1) {
		/* Continuously hold 1.65 V */
		DAC_REGS->DAC_DATABUF[0] = DAC_50_PERCENT_COUNTS;
		k_msleep(200);
	}

	return 0;
}