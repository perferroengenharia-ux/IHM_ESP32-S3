#include "device_state.h"

#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "legacy_integration.h"
#include "log_tags.h"

typedef struct {
    bool device_online;
    app_connection_mode_t connection_mode;
    app_last_command_status_t last_command_status;
    char last_error_code[APP_CODE_MAX_LEN + 1];
    time_t last_seen;
} device_state_overlay_t;

static device_state_overlay_t s_overlay;
static SemaphoreHandle_t s_state_lock;

static esp_err_t with_lock(void)
{
    if (s_state_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(s_state_lock, pdMS_TO_TICKS(200)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}

static void release_lock(void)
{
    xSemaphoreGive(s_state_lock);
}

static esp_err_t update_last_seen_locked(void)
{
    s_overlay.last_seen = time(NULL);
    return ESP_OK;
}

esp_err_t device_state_init(void)
{
    if (s_state_lock == NULL) {
        s_state_lock = xSemaphoreCreateMutex();
        if (s_state_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    memset(&s_overlay, 0, sizeof(s_overlay));
    s_overlay.device_online = false;
    s_overlay.connection_mode = APP_CONNECTION_MODE_LOCAL_AP;
    s_overlay.last_command_status = APP_LAST_COMMAND_IDLE;
    s_overlay.last_seen = time(NULL);

    return legacy_integration_init();
}

esp_err_t device_state_get_snapshot(device_state_t *state)
{
    if (state == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(legacy_integration_get_state(state), LOG_TAG_DEVICE_STATE, "legacy state");
    ESP_RETURN_ON_ERROR(with_lock(), LOG_TAG_DEVICE_STATE, "lock");

    state->device_online = s_overlay.device_online;
    state->connection_mode = s_overlay.connection_mode;
    state->last_command_status = s_overlay.last_command_status;
    state->last_seen = s_overlay.last_seen > 0 ? s_overlay.last_seen : time(NULL);

    if (s_overlay.last_error_code[0] != '\0' && state->last_error_code[0] == '\0') {
        strncpy(state->last_error_code, s_overlay.last_error_code, sizeof(state->last_error_code) - 1);
        state->last_error_code[sizeof(state->last_error_code) - 1] = '\0';
    }

    if (!s_overlay.device_online) {
        state->ready_state = APP_READY_STATE_OFFLINE;
    }

    release_lock();
    return ESP_OK;
}

esp_err_t device_state_set_online(bool online)
{
    ESP_RETURN_ON_ERROR(with_lock(), LOG_TAG_DEVICE_STATE, "lock");
    s_overlay.device_online = online;
    update_last_seen_locked();
    release_lock();
    return ESP_OK;
}

esp_err_t device_state_set_connection_mode(app_connection_mode_t mode)
{
    ESP_RETURN_ON_ERROR(with_lock(), LOG_TAG_DEVICE_STATE, "lock");
    s_overlay.connection_mode = mode;
    update_last_seen_locked();
    release_lock();
    return ESP_OK;
}

esp_err_t device_state_set_power(bool running)
{
    (void)running;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t device_state_set_current_frequency(int frequency_hz)
{
    (void)frequency_hz;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t device_state_set_target_frequency(int frequency_hz)
{
    (void)frequency_hz;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t device_state_set_pump_state(app_peripheral_state_t state)
{
    (void)state;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t device_state_set_swing_state(app_peripheral_state_t state)
{
    (void)state;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t device_state_set_drain_state(app_peripheral_state_t state)
{
    (void)state;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t device_state_set_water_level_state(app_water_level_state_t state)
{
    (void)state;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t device_state_set_command_status(app_last_command_status_t status)
{
    ESP_RETURN_ON_ERROR(with_lock(), LOG_TAG_DEVICE_STATE, "lock");
    s_overlay.last_command_status = status;
    update_last_seen_locked();
    release_lock();
    return ESP_OK;
}

esp_err_t device_state_set_error_code(const char *error_code)
{
    ESP_RETURN_ON_ERROR(with_lock(), LOG_TAG_DEVICE_STATE, "lock");
    if (error_code == NULL) {
        s_overlay.last_error_code[0] = '\0';
    } else {
        strncpy(s_overlay.last_error_code, error_code, sizeof(s_overlay.last_error_code) - 1);
        s_overlay.last_error_code[sizeof(s_overlay.last_error_code) - 1] = '\0';
    }
    update_last_seen_locked();
    release_lock();
    return ESP_OK;
}

esp_err_t device_state_set_ready_state(app_ready_state_t ready_state)
{
    (void)ready_state;
    ESP_RETURN_ON_ERROR(with_lock(), LOG_TAG_DEVICE_STATE, "lock");
    update_last_seen_locked();
    release_lock();
    return ESP_OK;
}

esp_err_t device_state_touch_last_seen(void)
{
    ESP_RETURN_ON_ERROR(with_lock(), LOG_TAG_DEVICE_STATE, "lock");
    update_last_seen_locked();
    release_lock();
    return ESP_OK;
}
