#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/drivers/adc.h>

#define ADC_NODE DT_NODELABEL(adc0)
static const struct device *adc_dev = DEVICE_DT_GET(ADC_NODE);

#define ADC_CHANNEL_ID 0  /* AIN0 -> PA02 */
#define ADC_RESOLUTION 12

static int16_t sample_buffer;

static const struct adc_channel_cfg channel_cfg = {
    .gain = ADC_GAIN_1,
    .reference = ADC_REF_VDD_1, /* 3.3V VDD reference (INTVCC2) */
    .acquisition_time = ADC_ACQ_TIME_DEFAULT,
    .channel_id = ADC_CHANNEL_ID,
    .input_positive = ADC_CHANNEL_ID,
};

int main(void)
{
    printk("\n========================================\n");
    printk("PIC32CM LS00 ZEPHYR ADC TEST\n");
    printk("========================================\n");

    if (!device_is_ready(adc_dev)) {
        printk("Error: ADC device '%s' not ready!\n", adc_dev->name);
        return 0;
    }

    int ret = adc_channel_setup(adc_dev, &channel_cfg);
    if (ret != 0) {
        printk("Error: adc_channel_setup failed (%d)\n", ret);
        return 0;
    }

    const struct adc_sequence sequence = {
        .channels = BIT(ADC_CHANNEL_ID),
        .buffer = &sample_buffer,
        .buffer_size = sizeof(sample_buffer),
        .resolution = ADC_RESOLUTION,
    };

    printk("ADC ready! Connect PA02 to GND or 3.3V:\n");

    while (1) {
        ret = adc_read(adc_dev, &sequence);
        if (ret == 0) {
            int32_t mv = sample_buffer;
            /* 3300 mV full-scale for ADC_REF_VDD_1 */
            adc_raw_to_millivolts(3300, ADC_GAIN_1, ADC_RESOLUTION, &mv);
            printk("PA02 Raw: %4d / 4095 | Voltage: %4d mV\n", sample_buffer, mv);
        } else {
            printk("adc_read failed (%d)\n", ret);
        }

        k_msleep(1000);
    }

    return 0;
}