#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "mqtt_client.h"
#include "sdkconfig.h"

#include "mqtt_ota.h"
#include "ota_d.h"
#include "wifi_dnkk.h"

#define TAG "MQTT_OTA"
#define THING_NAME_MAX 128
#define MQTT_PAYLOAD_MAX 4096

#ifdef PRACTICE_MQTT_DEVICE_CREDENTIALS
extern const char certificate_pem_crt[] asm("_binary_certificate_pem_crt_start");
extern const char private_pem_key[] asm("_binary_private_pem_key_start");
#endif
#ifdef PRACTICE_MQTT_ROOT_CA
extern const char aws_root_ca_pem[] asm("_binary_aws_root_ca_pem_start");
#endif

static esp_mqtt_client_handle_t client;
static char command_topic[THING_NAME_MAX + sizeof("/pub/update")];
static char publish_topic[THING_NAME_MAX + sizeof("/pub")];
static char status_topic[sizeof("$aws/rules/rule_airzone_hardware_update/"
                                "Airzone-00:00:00:00:00:00/hardware_status")];
static char payload[MQTT_PAYLOAD_MAX + 1];
static int expected_bytes;
static int received_bytes;

static void handle_update_command(void)
{
    if (memchr(payload, '\0', expected_bytes))
    {
        ESP_LOGW(TAG, "Invalid JSON payload");
        return;
    }

    cJSON *json = cJSON_ParseWithLengthOpts(payload, expected_bytes + 1, NULL, true);
    const cJSON *key = cJSON_GetObjectItemCaseSensitive(json, "key");
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(json, "value");
    if (cJSON_IsString(key) && strcmp(key->valuestring, "OTA_UPDATE") == 0 &&
        cJSON_IsString(value))
    {
        esp_err_t err = ota_request_update(value->valuestring);
        if (err == ESP_OK)
        {
            ESP_LOGI(TAG, "OTA_UPDATE command queued");
        }
        else
        {
            ESP_LOGW(TAG, "OTA_UPDATE rejected: %s", esp_err_to_name(err));
        }
    }
    else
    {
        ESP_LOGW(TAG, "Expected an OTA_UPDATE command with a URL in value");
    }
    cJSON_Delete(json);
}

static void receive_update_command(esp_mqtt_event_handle_t event)
{
    if (event->current_data_offset == 0)
    {
        expected_bytes = 0;
        received_bytes = 0;
        if (event->retain || event->topic_len != (int)strlen(command_topic) ||
            memcmp(event->topic, command_topic, event->topic_len) != 0)
        {
            return;
        }
        if (event->total_data_len <= 0 || event->total_data_len > MQTT_PAYLOAD_MAX)
        {
            ESP_LOGW(TAG, "OTA command payload size is invalid");
            return;
        }
        expected_bytes = event->total_data_len;
    }

    if (expected_bytes == 0 || event->current_data_offset != received_bytes ||
        event->data_len <= 0 || event->data_len > expected_bytes - received_bytes)
    {
        expected_bytes = 0;
        return;
    }

    memcpy(payload + received_bytes, event->data, event->data_len);
    received_bytes += event->data_len;
    if (received_bytes == expected_bytes)
    {
        payload[received_bytes] = '\0';
        handle_update_command();
        expected_bytes = 0;
    }
}

static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t event = data;

    switch (id)
    {
        case MQTT_EVENT_BEFORE_CONNECT:
            ESP_LOGI(TAG, "Connecting to %s as %s", CONFIG_PRACTICE_MQTT_BROKER_URI,
                     CONFIG_PRACTICE_MQTT_THING_NAME);
            break;
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "Connected to AWS IoT as %s", CONFIG_PRACTICE_MQTT_THING_NAME);
            if (esp_mqtt_client_subscribe(event->client, command_topic, 0) < 0)
            {
                ESP_LOGE(TAG, "Could not subscribe to %s", command_topic);
            }
            break;
        case MQTT_EVENT_SUBSCRIBED:
        {
            if (event->error_handle &&
                event->error_handle->error_type == MQTT_ERROR_TYPE_SUBSCRIBE_FAILED)
            {
                ESP_LOGE(TAG, "Broker denied subscription to %s", command_topic);
                break;
            }

            ESP_LOGI(TAG, "Listening for OTA commands on %s", command_topic);
            int msg_id = esp_mqtt_client_enqueue(event->client, publish_topic, "Hello from Karban",
                                                 0, 1, 0, false);
            if (msg_id < 0)
            {
                ESP_LOGW(TAG, "Could not queue MQTT greeting on %s", publish_topic);
            }
            else
            {
                ESP_LOGI(TAG, "Greeting queued on %s (msg_id=%d)", publish_topic, msg_id);
            }
            break;
        }
        case MQTT_EVENT_PUBLISHED:
            ESP_LOGI(TAG, "Broker acknowledged MQTT publish (msg_id=%d)", event->msg_id);
            break;
        case MQTT_EVENT_DATA:
            receive_update_command(event);
            break;
        case MQTT_EVENT_DISCONNECTED:
            expected_bytes = 0;
            ESP_LOGW(TAG, "Disconnected from AWS IoT");
            break;
        case MQTT_EVENT_ERROR:
            if (event->error_handle)
            {
                ESP_LOGE(TAG, "MQTT error type=%d tls=0x%x socket=%d connection=%d",
                         event->error_handle->error_type,
                         (unsigned int)event->error_handle->esp_tls_last_esp_err,
                         event->error_handle->esp_transport_sock_errno,
                         event->error_handle->connect_return_code);
            }
            break;
        default:
            break;
    }
}

static esp_err_t mqtt_ota_start(void)
{
    const char *thing_name = CONFIG_PRACTICE_MQTT_THING_NAME;
    const char *broker = CONFIG_PRACTICE_MQTT_BROKER_URI;
    size_t thing_name_len = strlen(thing_name);
    if (thing_name_len == 0 || thing_name_len > THING_NAME_MAX ||
        strspn(thing_name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:_-") != thing_name_len ||
        strncmp(broker, "mqtts://", sizeof("mqtts://") - 1) != 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    const char *certificate = NULL;
    const char *key = NULL;
#ifdef PRACTICE_MQTT_DEVICE_CREDENTIALS
    certificate = certificate_pem_crt;
    key = private_pem_key;
#endif
    if (!certificate || !key)
    {
        ESP_LOGW(TAG, "Add the device certificate and private key to main/certs and reconfigure the build");
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t mac[6];
    esp_err_t err = esp_read_mac(mac, ESP_MAC_WIFI_STA);
    if (err != ESP_OK)
    {
        return err;
    }

    snprintf(command_topic, sizeof(command_topic), "%s/pub/update", thing_name);
    snprintf(publish_topic, sizeof(publish_topic), "%s/pub", thing_name);
    snprintf(status_topic, sizeof(status_topic),
             "$aws/rules/rule_airzone_hardware_update/Airzone-%02X:%02X:%02X:%02X:%02X:%02X/hardware_status",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    const esp_mqtt_client_config_t config = {
        .broker.address.uri = broker,
#ifdef PRACTICE_MQTT_ROOT_CA
        .broker.verification.certificate = aws_root_ca_pem,
#else
        .broker.verification.crt_bundle_attach = esp_crt_bundle_attach,
#endif
        .credentials.client_id = thing_name,
        .credentials.authentication.certificate = certificate,
        .credentials.authentication.key = key,
        .network.timeout_ms = 10000,
        .network.reconnect_timeout_ms = 10000,
        .session.keepalive = 60,
    };
    client = esp_mqtt_client_init(&config);
    if (!client)
    {
        return ESP_ERR_NO_MEM;
    }

    err = esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    if (err == ESP_OK)
    {
        err = esp_mqtt_client_start(client);
    }
    if (err != ESP_OK)
    {
        esp_mqtt_client_destroy(client);
        client = NULL;
    }
    return err;
}

void mqtt_ota_task(void *parameter)
{
    ESP_LOGI(TAG, "MQTT startup task waiting for Wi-Fi");
    wifi_wait_connected();

    esp_err_t err = mqtt_ota_start();
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Could not start MQTT: %s", esp_err_to_name(err));
    }
    else
    {
        ESP_LOGI(TAG, "MQTT client started");
    }

    vTaskDelete(NULL);
}

void mqtt_ota_report(const char *message)
{
    if (client && esp_mqtt_client_enqueue(client, status_topic, message, 0, 1, 0, false) < 0)
    {
        ESP_LOGW(TAG, "Could not queue OTA status");
    }
}
