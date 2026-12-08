
#ifndef OTA_D_H
#define OTA_D_H

#include <stdbool.h>
#include <stdatomic.h>
#include "esp_err.h"

extern atomic_bool is_ota_running;

esp_err_t ota_worker_start(void);
esp_err_t ota_request_update(const char *url);

void print_current_version(void);

#endif
