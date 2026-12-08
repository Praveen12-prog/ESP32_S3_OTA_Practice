#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_err.h"
#include "esp_wifi.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "wifi_dnkk.h"
#include "ota_d.h"
#include "mqtt_ota.h"
#include "rgb_led.h"

#define TAG "MAIN_TASK"


// =====================================
// Firmware V1.0.0 configuration
// =====================================

#define BRIGHTNESS CONFIG_PRACTICE_RGB_BRIGHTNESS

#define LED_RED         0
#define LED_GREEN       BRIGHTNESS
#define LED_BLUE        0

#define LED_BLINK_DELAY 100
#ifdef CONFIG_PRACTICE_PERIODIC_LOGS
#define LED_LOG_INTERVAL_MS 2000
#endif

#define NVS_SAVE_INTERVAL \
    (CONFIG_PRACTICE_NVS_INTERVAL * 1000)


// =====================================
// RGB LED application task
// =====================================

void while_main_task(void *pvParameter)
{
    bool led_state = false;

#ifdef CONFIG_PRACTICE_PERIODIC_LOGS
    uint32_t counter = 0;
    const TickType_t log_interval = pdMS_TO_TICKS(LED_LOG_INTERVAL_MS);
    TickType_t last_log_tick = xTaskGetTickCount() - log_interval;
#endif

    while (1)
    {
        // Yellow indicates OTA update

        if (atomic_load(&is_ota_running))
        {
            rgb_led_set_color(
                BRIGHTNESS,
                BRIGHTNESS,
                0
            );

            vTaskDelay(pdMS_TO_TICKS(100));

            continue;
        }


        // Red indicates WiFi disconnected

        if (!wifi_is_connected())
        {
            rgb_led_set_color(
                BRIGHTNESS,
                0,
                0
            );

            vTaskDelay(pdMS_TO_TICKS(100));

            continue;
        }


        // Normal RGB blinking

        led_state = !led_state;

        if (led_state)
        {
            rgb_led_set_color(
                LED_RED,
                LED_GREEN,
                LED_BLUE
            );
        }
        else
        {
            rgb_led_off();
        }

#ifdef CONFIG_PRACTICE_PERIODIC_LOGS
        counter++;
        TickType_t now = xTaskGetTickCount();
        if ((TickType_t)(now - last_log_tick) >= log_interval)
        {
            ESP_LOGI(TAG,
                     "RGB LED %s | Count: %" PRIu32,
                     led_state ? "ON" : "OFF",
                     counter);
            print_current_version();
            last_log_tick = now;
        }
#endif

        vTaskDelay(
            pdMS_TO_TICKS(LED_BLINK_DELAY)
        );
    }
}


// =====================================
// NVS persistent counter task
// =====================================

void hour_counter(void *pvParameter)
{
    nvs_handle_t handle;

    int32_t counter = 0;

    esp_err_t err;


    // Open NVS storage

    err = nvs_open(
        "storage",
        NVS_READWRITE,
        &handle
    );

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "NVS open failed: %s",
                 esp_err_to_name(err));

        vTaskDelete(NULL);

        return;
    }


    // Read previously saved counter

    err = nvs_get_i32(
        handle,
        "restart_counter",
        &counter
    );

    if (err == ESP_ERR_NVS_NOT_FOUND)
    {
        counter = 0;

        ESP_LOGI(TAG,
                 "NVS counter not initialized");
    }

    else if (err != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "NVS read failed: %s",
                 esp_err_to_name(err));

        nvs_close(handle);

        vTaskDelete(NULL);

        return;
    }

    ESP_LOGI(TAG,
             "Previous NVS counter: %" PRId32,
             counter);


    // Update persistent counter

    while (1)
    {
        vTaskDelay(
            pdMS_TO_TICKS(NVS_SAVE_INTERVAL)
        );


        // Pause new NVS writes during OTA

        if (atomic_load(&is_ota_running))
        {
            ESP_LOGD(TAG,
                     "NVS task paused for OTA");

            continue;
        }


        // Prevent integer overflow

        int32_t next_counter;

        if (counter == INT32_MAX)
        {
            next_counter = 0;
        }
        else
        {
            next_counter = counter + 1;
        }


        // Save new counter

        err = nvs_set_i32(
            handle,
            "restart_counter",
            next_counter
        );

        if (err == ESP_OK)
        {
            err = nvs_commit(handle);
        }


        // Check NVS write result

        if (err == ESP_OK)
        {
            counter = next_counter;

#ifdef CONFIG_PRACTICE_PERIODIC_LOGS
            ESP_LOGI(TAG,
                     "NVS counter saved: %" PRId32,
                     counter);
#endif
        }
        else
        {
            ESP_LOGE(TAG,
                     "NVS save failed: %s",
                     esp_err_to_name(err));
        }
    }
}


// =====================================
// Initialize NVS
// =====================================

static void initialize_nvs(void)
{
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(
            nvs_flash_erase()
        );

        ret = nvs_flash_init();
    }

    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG, "NVS initialized");
}


// =====================================
// Print firmware and partition info
// =====================================

static void print_firmware_info(void)
{
    const esp_app_desc_t *app_desc =
        esp_app_get_description();

    const esp_partition_t *running =
        esp_ota_get_running_partition();

    ESP_LOGI(TAG,
             "================================");

    ESP_LOGI(TAG,
             "ESP32-S3 OTA PRACTICE");

    ESP_LOGI(TAG,
             "Project: %s",
             app_desc->project_name);

    ESP_LOGI(TAG,
             "Firmware version: %s",
             app_desc->version);

    ESP_LOGI(TAG,
             "ESP-IDF version: %s",
             app_desc->idf_ver);

    ESP_LOGI(TAG,
             "Running partition: %s",
             running->label);

    ESP_LOGI(TAG,
             "Partition address: 0x%" PRIx32,
             running->address);

    ESP_LOGI(TAG,
             "Partition size: %" PRIu32 " bytes",
             running->size);

    ESP_LOGI(TAG,
             "================================");
}


static int read_ota_test_number(void)
{
    char input[3];
    size_t length = 0;

    printf("Enter a number from 1 to 10, then press Enter: ");
    fflush(stdout);

    while (true)
    {
        char character;
        if (read(STDIN_FILENO, &character, 1) != 1)
        {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        if (character == '\r' || character == '\n')
        {
            if (length == 0)
            {
                continue;
            }
            if (length == 1 && input[0] >= '1' && input[0] <= '9')
            {
                return input[0] - '0';
            }
            if (length == 2 && input[0] == '1' && input[1] == '0')
            {
                return 10;
            }

            printf("\nInvalid input. Enter a number from 1 to 10: ");
            fflush(stdout);
            length = 0;
        }
        else if (length < sizeof(input))
        {
            input[length++] = character;
        }
    }
}

static void check_ota_rollback(void)
{
    const char *tag = "ROLLBACK";

    const esp_partition_t *running_partition = esp_ota_get_running_partition();
    esp_ota_img_states_t ota_state;
    esp_err_t err = esp_ota_get_state_partition(running_partition, &ota_state);
    if (err != ESP_OK)
    {
        ESP_LOGW(tag, "Cannot get OTA state: %s", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(tag, "Current OTA state for %s: 0x%08x",
             running_partition->label, (unsigned int)ota_state);
    if (ota_state != ESP_OTA_IMG_PENDING_VERIFY)
    {
        ESP_LOGI(tag, "No pending firmware validation");
        return;
    }

    ESP_LOGI(tag, "New firmware requires validation");
    int number = read_ota_test_number();
    printf("\n");
    ESP_LOGI(tag, "Entered number: %d", number);

    if (number % 2 != 0)
    {
        ESP_LOGW(tag, "Odd number detected. Rejecting new firmware and rolling back");
        err = esp_ota_mark_app_invalid_rollback_and_reboot();

        // Reached only if rollback fails.
        ESP_LOGE(tag, "Rollback failed: %s", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(tag, "Even number detected");
    err = esp_ota_mark_app_valid_cancel_rollback();
    if (err == ESP_OK)
    {
        ESP_LOGI(tag, "Firmware permanently accepted");
    }
    else
    {
        ESP_LOGE(tag, "Validation failed: %s", esp_err_to_name(err));
    }
}


// =====================================
// Main application
// =====================================

void app_main(void)
{
    ESP_LOGI(TAG, "Application starting");
    check_ota_rollback();

    // STEP 1: Initialize RGB LED

    rgb_led_init();


    // Purple indicates startup

    rgb_led_set_color(
        BRIGHTNESS,
        0,
        BRIGHTNESS
    );

    vTaskDelay(pdMS_TO_TICKS(500));


    // STEP 2: Initialize NVS

    initialize_nvs();


    // STEP 3: Print firmware information

    print_firmware_info();


    // STEP 4: Red indicates WiFi connecting

    rgb_led_set_color(
        BRIGHTNESS,
        0,
        0
    );

    ESP_ERROR_CHECK(wifi_init_sta());

    // Disable WiFi power saving
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));


    // Cyan indicates WiFi connected

    rgb_led_set_color(
        0,
        BRIGHTNESS,
        BRIGHTNESS
    );

    vTaskDelay(pdMS_TO_TICKS(1000));


    // STEP 5: Create RGB LED task

    BaseType_t task_result;

    task_result = xTaskCreate(
        while_main_task,
        "rgb_task",
        4096,
        NULL,
        5,
        NULL
    );

    configASSERT(task_result == pdPASS);


    // STEP 6: Create NVS task

    task_result = xTaskCreate(
        hour_counter,
        "nvs_task",
        4096,
        NULL,
        5,
        NULL
    );

    configASSERT(task_result == pdPASS);


    // STEP 7: Start the OTA worker before MQTT can receive a command
    ESP_ERROR_CHECK(ota_worker_start());
    if (xTaskCreate(mqtt_ota_task, "aws_mqtt_start", 4096, NULL, 5, NULL) != pdPASS)
    {
        ESP_LOGE(TAG, "Could not create MQTT startup task");
    }


    ESP_LOGI(TAG,
             "All FreeRTOS tasks created");
}
