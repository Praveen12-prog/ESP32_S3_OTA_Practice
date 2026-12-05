
#include <stddef.h>

#include "rgb_led.h"
#include "led_strip.h"
#include "esp_log.h"
#include "esp_err.h"
#include "sdkconfig.h"

#define TAG "RGB_LED"

#define RGB_LED_GPIO CONFIG_PRACTICE_RGB_GPIO
#define RGB_LED_COUNT 6

static led_strip_handle_t led_strip = NULL;


// =====================================
// Initialize onboard RGB LED strip
// =====================================

void rgb_led_init(void)
{
    led_strip_config_t strip_config = {
        .strip_gpio_num = RGB_LED_GPIO,
        .max_leds = RGB_LED_COUNT,
        .led_model = LED_MODEL_WS2812,
        .color_component_format =
            LED_STRIP_COLOR_COMPONENT_FMT_GRB,
        .flags.invert_out = false,
    };

    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 0,
        .flags.with_dma = false,
    };

    ESP_ERROR_CHECK(
        led_strip_new_rmt_device(
            &strip_config,
            &rmt_config,
            &led_strip
        )
    );

    ESP_ERROR_CHECK(
        led_strip_clear(led_strip)
    );

    ESP_LOGI(TAG,
             "RGB strip initialized with %d LEDs on GPIO %d",
             RGB_LED_COUNT, RGB_LED_GPIO);
}


// =====================================
// Set RGB color
// =====================================

void rgb_led_set_color(
    uint8_t red,
    uint8_t green,
    uint8_t blue
)
{
    for (uint32_t index = 0; index < RGB_LED_COUNT; index++)
    {
        ESP_ERROR_CHECK(led_strip_set_pixel(led_strip, index, red, green, blue));
    }

    ESP_ERROR_CHECK(
        led_strip_refresh(led_strip)
    );
}


// =====================================
// Turn OFF RGB LED
// =====================================

void rgb_led_off(void)
{
    ESP_ERROR_CHECK(
        led_strip_clear(led_strip)
    );
}
