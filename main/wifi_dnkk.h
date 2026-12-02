
#ifndef WIFI_DNKK_H
#define WIFI_DNKK_H

#include <stdbool.h>
#include "esp_err.h"

esp_err_t wifi_init_sta(void);

bool wifi_is_connected(void);

void wifi_wait_connected(void);

#endif
