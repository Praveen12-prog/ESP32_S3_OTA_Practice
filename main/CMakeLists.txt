
idf_component_register(
    SRCS
        "main.c"
        "wifi_dnkk.c"
        "ota_d.c"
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
)
