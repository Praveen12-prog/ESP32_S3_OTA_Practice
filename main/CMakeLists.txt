
idf_component_register(
    SRCS
        "main.c"
        "wifi_dnkk.c"
        "ota_d.c"
        "mqtt_ota.c"
        "rgb_led.c"

    INCLUDE_DIRS
        "."

    REQUIRES
        esp_wifi
        esp_event
        esp_netif
        nvs_flash
        esp_http_client
        esp_https_ota
        app_update
        esp_app_format
        led_strip

    PRIV_REQUIRES
        mbedtls
        mqtt
        json
)

set(device_certificate "${CMAKE_CURRENT_SOURCE_DIR}/certs/certificate_pem_crt")
set(device_private_key "${CMAKE_CURRENT_SOURCE_DIR}/certs/private_pem_key")
set(aws_root_ca "${CMAKE_CURRENT_SOURCE_DIR}/certs/aws_root_ca_pem")

if(EXISTS "${device_certificate}" AND EXISTS "${device_private_key}")
    target_add_binary_data(${COMPONENT_LIB} "${device_certificate}" TEXT)
    target_add_binary_data(${COMPONENT_LIB} "${device_private_key}" TEXT)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PRACTICE_MQTT_DEVICE_CREDENTIALS)
endif()

if(EXISTS "${aws_root_ca}")
    target_add_binary_data(${COMPONENT_LIB} "${aws_root_ca}" TEXT)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PRACTICE_MQTT_ROOT_CA)
endif()
