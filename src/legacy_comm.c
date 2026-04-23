#include "legacy_comm.h"

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_state.h"
#include "capabilities.h"
#include "commands.h"
#include "device_state.h"
#include "diagnostics.h"
#include "local_server.h"
#include "log_tags.h"
#include "mqtt_manager.h"
#include "ota.h"
#include "protocol.h"
#include "schedules.h"
#include "storage.h"
#include "wifi_manager.h"

static bool s_legacy_comm_started;
static TaskHandle_t s_telemetry_task_handle;

static void log_init_result(const char *step, esp_err_t err)
{
    if (err == ESP_OK) {
        ESP_LOGI(LOG_TAG_LEGACY_COMM, "Etapa %s pronta", step);
        return;
    }

    ESP_LOGE(LOG_TAG_LEGACY_COMM, "Falha em %s: %s", step, esp_err_to_name(err));
}

static void telemetry_task(void *arg)
{
    TickType_t last_wake = xTaskGetTickCount();
    uint32_t diagnostics_elapsed_ms = 0;
    char last_error_code[APP_CODE_MAX_LEN + 1] = {0};
    (void)arg;

    while (true) {
        device_state_t state = {0};

        diagnostics_update_uptime();
        app_state_refresh_device_connection_mode();
        device_state_touch_last_seen();
        device_state_get_snapshot(&state);

        if (strcmp(last_error_code, state.last_error_code) != 0) {
            if (state.last_error_code[0] != '\0') {
                diagnostics_record_error(
                    state.last_error_code,
                    "Falha local detectada pela IHM legado",
                    true);
            } else if (last_error_code[0] != '\0') {
                diagnostics_record_event(
                    "fault_cleared",
                    APP_EVENT_LEVEL_INFO,
                    "Falha liberada",
                    "A IHM legado liberou a ultima falha ativa");
            }

            strncpy(last_error_code, state.last_error_code, sizeof(last_error_code) - 1);
            last_error_code[sizeof(last_error_code) - 1] = '\0';
        }

        protocol_publish_status();
        protocol_publish_state();

        diagnostics_elapsed_ms += APP_STATUS_PUBLISH_INTERVAL_MS;
        if (diagnostics_elapsed_ms >= APP_DIAGNOSTICS_PUBLISH_INTERVAL_MS) {
            diagnostics_elapsed_ms = 0;
            protocol_publish_capabilities();
            protocol_publish_schedules();
            protocol_publish_events();
            protocol_publish_errors();
        }

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(APP_STATUS_PUBLISH_INTERVAL_MS));
    }
}

esp_err_t legacy_comm_start(void)
{
    esp_err_t first_error = ESP_OK;
    esp_err_t err = ESP_OK;

    if (s_legacy_comm_started) {
        return ESP_OK;
    }

    err = storage_init();
    log_init_result("storage_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = device_state_init();
    log_init_result("device_state_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = app_state_init();
    log_init_result("app_state_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = capabilities_init();
    log_init_result("capabilities_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = diagnostics_init();
    log_init_result("diagnostics_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = commands_init();
    log_init_result("commands_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = ota_init();
    log_init_result("ota_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = schedules_init();
    log_init_result("schedules_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = protocol_init();
    log_init_result("protocol_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = schedules_start();
    log_init_result("schedules_start", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = wifi_manager_init();
    log_init_result("wifi_manager_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = wifi_manager_start();
    log_init_result("wifi_manager_start", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = local_server_init();
    log_init_result("local_server_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = local_server_start();
    log_init_result("local_server_start", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = mqtt_manager_init();
    log_init_result("mqtt_manager_init", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    err = mqtt_manager_start();
    log_init_result("mqtt_manager_start", err);
    if (first_error == ESP_OK && err != ESP_OK) first_error = err;

    if (s_telemetry_task_handle == NULL) {
        BaseType_t task_ok = xTaskCreate(
            telemetry_task,
            "legacy_comm_tlm",
            APP_MAIN_TASK_STACK_SIZE,
            NULL,
            3,
            &s_telemetry_task_handle);

        if (task_ok != pdPASS) {
            ESP_LOGE(LOG_TAG_LEGACY_COMM, "Falha ao criar task de telemetria");
            if (first_error == ESP_OK) {
                first_error = ESP_ERR_NO_MEM;
            }
        }
    }

    diagnostics_record_event(
        "legacy_comm_boot",
        APP_EVENT_LEVEL_INFO,
        "Comunicacao integrada",
        "Camada de comunicacao do app integrada ao firmware legado");

    s_legacy_comm_started = true;
    return first_error;
}

bool legacy_comm_should_signal_wifi_lost(void)
{
    app_runtime_context_t *runtime = app_state_get_context();

    if (runtime == NULL || !s_legacy_comm_started) {
        return false;
    }

    return !(runtime->mqtt_connected || runtime->wifi_sta_connected || runtime->wifi_ap_active);
}
