#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/sys/printk.h>

#define LED_PIN_PA15 15
#define LED_PIN_PB02 2
#define BUTTON_PIN_PA23 23

static const struct device *porta = DEVICE_DT_GET(DT_NODELABEL(porta));
static const struct device *portb = DEVICE_DT_GET(DT_NODELABEL(portb));

static struct gpio_callback button_cb_data;

static volatile uint32_t button_press_count = 0;

void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	button_press_count++;
	printk("\n**************************************************\n");
	printk(">>> INTERRUPT FIRED! Button SW0 pressed! Count = %u <<<\n", button_press_count);
	printk("**************************************************\n\n");
}

int main(void)
{
	int ret_a = -1, ret_b = -1;
	int ret_btn = -1;

	/* Give user time to open terminal after reset */
	k_msleep(2000);

	printk("\n=========================================\n");
	printk("PIC32CM5164LS GPIO & INTERRUPT TEST\n");
	printk("=========================================\n");

	const struct device *eic_dev = DEVICE_DT_GET(DT_NODELABEL(eic));
	printk("EIC dev ptr=%p, ready=%d\n", eic_dev, device_is_ready(eic_dev));
	printk("EIC_SEC_REGS: CTRLA=0x%02X, INTENSET=0x%04X, SYNCBUSY=0x%08X\n",
	       (unsigned int)EIC_SEC_REGS->EIC_CTRLA,
	       (unsigned int)(EIC_SEC_REGS->EIC_INTENSET & 0xFFFF),
	       (unsigned int)EIC_SEC_REGS->EIC_SYNCBUSY);

	if (device_is_ready(porta)) {
		printk("PORTA READY\n");
		ret_a = gpio_pin_configure(porta, LED_PIN_PA15, GPIO_OUTPUT_ACTIVE);
		printk("PA15 (User LED) configure = %d\n", ret_a);

		/* Configure PA23 (User Button SW0) with interrupt */
		ret_btn = gpio_pin_configure(porta, BUTTON_PIN_PA23, GPIO_INPUT | GPIO_PULL_UP);
		printk("PA23 (User Button) configure = %d\n", ret_btn);

		if (ret_btn == 0) {
			ret_btn = gpio_pin_interrupt_configure(porta, BUTTON_PIN_PA23, GPIO_INT_EDGE_FALLING);
			printk("PA23 interrupt configure = %d\n", ret_btn);

			gpio_init_callback(&button_cb_data, button_pressed, BIT(BUTTON_PIN_PA23));
			int ret_cb = gpio_add_callback(porta, &button_cb_data);
			printk("PA23 add callback = %d\n", ret_cb);

			printk("PORTA PINCFG[23] = 0x%02X\n", (unsigned int)PORT_SEC_REGS->GROUP[0].PORT_PINCFG[23]);
			printk("PORTA PMUX[11] = 0x%02X\n", (unsigned int)PORT_SEC_REGS->GROUP[0].PORT_PMUX[11]);
			printk("EIC CONFIG0 = 0x%08X\n", (unsigned int)EIC_SEC_REGS->EIC_CONFIG0);
		}
	} else {
		printk("PORTA NOT READY!\n");
	}

	if (device_is_ready(portb)) {
		printk("PORTB READY\n");
		ret_b = gpio_pin_configure(portb, LED_PIN_PB02, GPIO_OUTPUT_ACTIVE);
		printk("PB02 configure = %d\n", ret_b);
	}

	while (1) {
		int btn_state = gpio_pin_get_raw(porta, BUTTON_PIN_PA23);

		if (ret_a == 0) {
			gpio_pin_set_raw(porta, LED_PIN_PA15, 0);
		}
		if (ret_b == 0) {
			gpio_pin_set_raw(portb, LED_PIN_PB02, 0);
		}
		k_msleep(500);

		if (ret_a == 0) {
			gpio_pin_set_raw(porta, LED_PIN_PA15, 1);
		}
		if (ret_b == 0) {
			gpio_pin_set_raw(portb, LED_PIN_PB02, 1);
		}
		k_msleep(500);

		printk("Status: PA23=%d, press_count=%u, EIC_INTEN=0x%04X, EIC_FLAG=0x%04X, CTRLA=0x%02X\n",
		       btn_state, (unsigned int)button_press_count,
		       (unsigned int)(EIC_SEC_REGS->EIC_INTENSET & 0xFFFF),
		       (unsigned int)(EIC_SEC_REGS->EIC_INTFLAG & 0xFFFF),
		       (unsigned int)EIC_SEC_REGS->EIC_CTRLA);
	}
}
