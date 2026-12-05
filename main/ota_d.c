#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "sdkconfig.h"

#include "ota_d.h"
#include "wifi_dnkk.h"
#define TAG "OTA_D"
#define OTA_URL "https://praveen-karbanbucket.s3.us-east-1.amazonaws.com/ESP32_S3_OTA_Practice.bin"

atomic_bool is_ota_running = false;


// =====================================
// HTTP event handler
// =====================================

static esp_err_t http_event_handler(
    esp_http_client_event_t *evt
)
{
    switch (evt->event_id)
    {
        case HTTP_EVENT_ERROR:
            ESP_LOGD(TAG, "HTTP Error");
            break;

        case HTTP_EVENT_ON_CONNECTED:
            ESP_LOGD(TAG, "HTTP Connected");
            break;

        case HTTP_EVENT_HEADER_SENT:
            ESP_LOGD(TAG, "HTTP Header Sent");
            break;

        case HTTP_EVENT_ON_HEADER:
            ESP_LOGD(TAG,
                     "Header: %s = %s",
                     evt->header_key,
                     evt->header_value);
            break;

        case HTTP_EVENT_ON_DATA:
            ESP_LOGD(TAG,
                     "Received %d bytes",
                     evt->data_len);
            break;

        case HTTP_EVENT_ON_FINISH:
            ESP_LOGD(TAG, "HTTP Finished");
            break;

        case HTTP_EVENT_DISCONNECTED:
            ESP_LOGD(TAG, "HTTP Disconnected");
            break;

        case HTTP_EVENT_REDIRECT:
            ESP_LOGD(TAG, "HTTP Redirect");
            break;

        default:
            break;
    }

    return ESP_OK;
}


// =====================================
// Print running firmware version
// =====================================

void print_current_version(void)
{
    const esp_app_desc_t *app_desc =
        esp_app_get_description();

    ESP_LOGI(TAG,
             "Current firmware version: %s",
             app_desc->version);
}


// =====================================
// Check and perform OTA update
// =====================================

static esp_err_t check_and_update_firmware(void)
{
    esp_err_t ret;

    esp_https_ota_handle_t ota_handle = NULL;

    esp_app_desc_t new_app_info;

    const esp_app_desc_t *running_app_info =
        esp_app_get_description();


    // HTTP configuration

    // esp_http_client_config_t http_config = {
    //     .url = CONFIG_PRACTICE_OTA_URL,
    //     .event_handler = http_event_handler,
    //     .timeout_ms = 10000,
    //     .keep_alive_enable = true,
    // };
    esp_http_client_config_t http_config = {
        .url = OTA_URL,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = http_event_handler,
        .timeout_ms = 10000,
        .keep_alive_enable = true,
    };


    // OTA configuration

    esp_https_ota_config_t ota_config = {
        .http_config = &http_config,
    };

    ESP_LOGI(TAG, "Checking for firmware update");

    ESP_LOGI(TAG,
             "Firmware URL: %s",
             http_config.url);


    // STEP 1: Begin OTA session

    ret = esp_https_ota_begin(
        &ota_config,
        &ota_handle
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "OTA begin failed: %s",
                 esp_err_to_name(ret));

        return ret;
    }


    // STEP 2: Get new firmware description

    ret = esp_https_ota_get_img_desc(
        ota_handle,
        &new_app_info
    );

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "Failed to read firmware description");

        goto ota_abort;
    }

    ESP_LOGI(TAG,
             "Running firmware: %s",
             running_app_info->version);

    ESP_LOGI(TAG,
             "Server firmware: %s",
             new_app_info.version);


    // STEP 3: Check project name

    if (strcmp(
            running_app_info->project_name,
            new_app_info.project_name
        ) != 0)
    {
        ESP_LOGE(TAG,
                 "Firmware project name mismatch");

        ret = ESP_ERR_INVALID_ARG;

        goto ota_abort;
    }


    // STEP 4: Compare firmware versions

    if (strcmp(
            running_app_info->version,
            new_app_info.version
        ) == 0)
    {
        ESP_LOGI(TAG,
                 "Already running the same version");

        esp_https_ota_abort(ota_handle);

        return ESP_OK;
    }


    // STEP 5: New firmware detected

    ESP_LOGI(TAG, "New firmware detected");

    atomic_store(&is_ota_running, true);

    const esp_partition_t *update_partition =
        esp_ota_get_next_update_partition(NULL);

    if (update_partition == NULL)
    {
        ESP_LOGE(TAG,
                 "No OTA partition available");

        ret = ESP_ERR_NOT_FOUND;

        goto ota_abort;
    }

    ESP_LOGI(TAG,
             "Updating partition: %s",
             update_partition->label);

    // Allow RGB task to show OTA indication

    vTaskDelay(pdMS_TO_TICKS(1100));

    ESP_LOGI(TAG, "Starting OTA download");


    // STEP 6: Download firmware

    int last_percent = -1;

    do
    {
        ret = esp_https_ota_perform(
            ota_handle
        );

        int received =
            esp_https_ota_get_image_len_read(
                ota_handle
            );

        int total =
            esp_https_ota_get_image_size(
                ota_handle
            );

        if (total > 0)
        {
            int percent =
                (int)(((int64_t)received * 100)
                      / total);

            if (percent != last_percent)
            {
                ESP_LOGI(TAG,
                         "OTA Progress: %d%%",
                         percent);

                last_percent = percent;
            }
        }

    } while (
        ret == ESP_ERR_HTTPS_OTA_IN_PROGRESS
    );


    // Check download result

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "OTA download failed: %s",
                 esp_err_to_name(ret));

        goto ota_abort;
    }


    // STEP 7: Check complete firmware

    if (!esp_https_ota_is_complete_data_received(
            ota_handle))
    {
        ESP_LOGE(TAG,
                 "Incomplete firmware download");

        ret = ESP_FAIL;

        goto ota_abort;
    }


    // STEP 8: Finish OTA

    ret = esp_https_ota_finish(
        ota_handle
    );

    // Finish releases the OTA handle

    ota_handle = NULL;

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "OTA finish failed: %s",
                 esp_err_to_name(ret));

        atomic_store(&is_ota_running, false);

        return ret;
    }


    // STEP 9: Restart ESP32

    ESP_LOGI(TAG, "OTA update successful");

    const esp_partition_t *boot_partition = esp_ota_get_boot_partition();
    esp_ota_img_states_t boot_state;
    esp_err_t state_result = esp_ota_get_state_partition(boot_partition, &boot_state);
    if (state_result == ESP_OK)
    {
        ESP_LOGI(TAG, "Next boot OTA state for %s: 0x%08x",
                 boot_partition->label, (unsigned int)boot_state);
    }
    else
    {
        ESP_LOGW(TAG, "Next boot OTA state unavailable: %s",
                 esp_err_to_name(state_result));
    }

    ESP_LOGI(TAG,
             "New firmware version: %s",
             new_app_info.version);

    ESP_LOGI(TAG,
             "Restarting ESP32-S3...");

    vTaskDelay(pdMS_TO_TICKS(1000));

    esp_restart();

    return ESP_OK;


    // OTA error handling

ota_abort:

    if (ota_handle != NULL)
    {
        esp_https_ota_abort(ota_handle);
    }

    atomic_store(&is_ota_running, false);

    return ret;
}


// =====================================
// FreeRTOS OTA task
// =====================================

void simple_ota_example_task(void *pvParameter)
{
    ESP_LOGI(TAG, "OTA task started");

    while (1)
    {
        // Wait for WiFi if disconnected

        wifi_wait_connected();

        esp_err_t ret =
            check_and_update_firmware();

        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG,
                     "OTA failed. Retrying later");
        }

        atomic_store(&is_ota_running, false);

        ESP_LOGI(TAG,
                 "Next OTA check after %d seconds",
                 CONFIG_PRACTICE_OTA_INTERVAL);

        vTaskDelay(
            pdMS_TO_TICKS(
                CONFIG_PRACTICE_OTA_INTERVAL * 1000
            )
        );
    }
}
