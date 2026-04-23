#ifndef LEGACY_INTEGRATION_H
#define LEGACY_INTEGRATION_H

#include "esp_err.h"

#include "app_types.h"

esp_err_t legacy_integration_init(void);
esp_err_t legacy_integration_get_capabilities(device_capabilities_t *capabilities);
esp_err_t legacy_integration_get_state(device_state_t *state);
esp_err_t legacy_integration_execute_command(const app_command_t *command, command_result_t *result);

#endif
