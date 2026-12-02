
#ifndef OTA_D_H
#define OTA_D_H

#include <stdbool.h>
#include <stdatomic.h>

extern atomic_bool is_ota_running;

void simple_ota_example_task(void *pvParameter);

void print_current_version(void);

#endif
