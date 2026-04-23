#ifndef LEGACY_COMM_H
#define LEGACY_COMM_H

#include <stdbool.h>

#include "esp_err.h"

esp_err_t legacy_comm_start(void);
bool legacy_comm_should_signal_wifi_lost(void);

#endif
