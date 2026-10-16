#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/drivers/gpio.h>

static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios);

int main(void)
{
	int count = 0;

	printk("\n");
	printk("====================================================\n");
	printk("   Hello World from PIC32CM LS00 Curiosity Nano!   \n");
	printk("   Running on Cortex-M23 @ 48 MHz with Zephyr OS   \n");
	printk("====================================================\n\n");

	if (gpio_is_ready_dt(&led)) {
		gpio_pin_configure_dt(&led, GPIO_OUTPUT_ACTIVE);
	}

	while (1) {
		if (gpio_is_ready_dt(&led)) {
			gpio_pin_toggle_dt(&led);
		}
		printk("Hello World! (Blink count: %d)\n", ++count);
		k_msleep(1000);
	}

	return 0;
}
