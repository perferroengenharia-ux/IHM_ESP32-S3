#include "capabilities.h"

#include "legacy_integration.h"

esp_err_t capabilities_init(void)
{
    return legacy_integration_init();
}

esp_err_t capabilities_get_snapshot(device_capabilities_t *capabilities)
{
    return legacy_integration_get_capabilities(capabilities);
}

esp_err_t capabilities_set_snapshot(const device_capabilities_t *capabilities)
{
    (void)capabilities;
    return ESP_ERR_NOT_SUPPORTED;
}
