/*
 * Copyright (c) 2016 Intel Corporation
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

/* 1000 msec = 1 sec */


#define SLEEP_TIME_MS 100

/* The devicetree node identifiers for the "led0" and "led1" aliases. */
#define LED0_NODE DT_ALIAS(led0)
#define LED1_NODE DT_ALIAS(led1)

static const struct gpio_dt_spec led0 = GPIO_DT_SPEC_GET(LED0_NODE, gpios);
#if DT_NODE_HAS_STATUS_OKAY(LED1_NODE)
static const struct gpio_dt_spec led1 = GPIO_DT_SPEC_GET(LED1_NODE, gpios);
#endif

int main(void)
{
	bool led_state = true;

	/* Configure led0 (PA15) */
	if (gpio_is_ready_dt(&led0)) {
		gpio_pin_configure_dt(&led0, GPIO_OUTPUT_ACTIVE);
	}

#if DT_NODE_HAS_STATUS_OKAY(LED1_NODE)
	/* Configure led1 (PB02) */
	if (gpio_is_ready_dt(&led1)) {
		gpio_pin_configure_dt(&led1, GPIO_OUTPUT_ACTIVE);
	}
#endif

	while (1) {
		if (gpio_is_ready_dt(&led0)) {
			gpio_pin_toggle_dt(&led0);
		}
#if DT_NODE_HAS_STATUS_OKAY(LED1_NODE)
		if (gpio_is_ready_dt(&led1)) {
			gpio_pin_toggle_dt(&led1);
		}
#endif

		led_state = !led_state;
		printf("LED state: %s\n", led_state ? "ON" : "OFF");
		k_msleep(SLEEP_TIME_MS);
	}
	return 0;
}
