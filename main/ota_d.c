#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdlib.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_err.h"
#include "esp_system.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"

#include "mqtt_ota.h"
#include "ota_d.h"
#include "wifi_dnkk.h"
#define TAG "OTA_D"
#define OTA_URL_MAX_LENGTH 2047
#define OTA_HTTP_TX_BUFFER_SIZE 4096

atomic_bool is_ota_running = false;
static QueueHandle_t ota_requests;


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
                     "Header: %s",
                     evt->header_key);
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

static esp_err_t check_and_update_firmware(const char *url)
{
    esp_err_t ret;

    esp_https_ota_handle_t ota_handle = NULL;

    esp_app_desc_t new_app_info;

    const esp_app_desc_t *running_app_info =
        esp_app_get_description();


    // HTTP configuration

    esp_http_client_config_t http_config = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = http_event_handler,
        // The request line includes the full presigned URL path and query.
        .buffer_size_tx = OTA_HTTP_TX_BUFFER_SIZE,
        .timeout_ms = 10000,
        .keep_alive_enable = true,
    };


    // OTA configuration

    esp_https_ota_config_t ota_config = {
        .http_config = &http_config,
    };

    ESP_LOGI(TAG, "Checking firmware from the MQTT command");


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

        return ESP_ERR_HTTP_NOT_MODIFIED;
    }


    // STEP 5: New firmware detected

    ESP_LOGI(TAG, "New firmware detected");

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

        return ret;
    }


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

    return ESP_OK;


    // OTA error handling

ota_abort:

    if (ota_handle != NULL)
    {
        esp_https_ota_abort(ota_handle);
    }

    return ret;
}


// =====================================
// FreeRTOS OTA task
// =====================================

static void ota_worker_task(void *parameter)
{
    ESP_LOGI(TAG, "Waiting for MQTT OTA commands");

    while (1)
    {
        char *url;
        if (xQueueReceive(ota_requests, &url, portMAX_DELAY) != pdPASS)
        {
            continue;
        }
        wifi_wait_connected();
        esp_err_t err = check_and_update_firmware(url);
        free(url);

        if (err == ESP_OK)
        {
            mqtt_ota_report("OTA Update Success! Rebooting...");
            ESP_LOGI(TAG, "Restarting ESP32-S3...");
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
        }
        else if (err == ESP_ERR_HTTP_NOT_MODIFIED)
        {
            mqtt_ota_report("Already running the same firmware version");
        }
        else
        {
            ESP_LOGW(TAG, "OTA command failed: %s", esp_err_to_name(err));
            mqtt_ota_report("OTA Update Failed");
        }

        atomic_store(&is_ota_running, false);
    }
}

esp_err_t ota_worker_start(void)
{
    ota_requests = xQueueCreate(1, sizeof(char *));
    if (!ota_requests)
    {
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(ota_worker_task, "ota_task", 8192, NULL, 6, NULL) != pdPASS)
    {
        vQueueDelete(ota_requests);
        ota_requests = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t ota_request_update(const char *url)
{
    if (!url || strnlen(url, OTA_URL_MAX_LENGTH + 1) > OTA_URL_MAX_LENGTH ||
        strncmp(url, "https://", sizeof("https://") - 1) != 0 ||
        url[sizeof("https://") - 1] == '\0' || strpbrk(url, " \t\r\n"))
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (!ota_requests || atomic_exchange(&is_ota_running, true))
    {
        return ESP_ERR_INVALID_STATE;
    }

    char *request = strdup(url);
    if (!request)
    {
        atomic_store(&is_ota_running, false);
        return ESP_ERR_NO_MEM;
    }
    if (xQueueSend(ota_requests, &request, 0) != pdPASS)
    {
        free(request);
        atomic_store(&is_ota_running, false);
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}
