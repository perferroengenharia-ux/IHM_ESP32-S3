#include "commands.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"

#include "app_state.h"
#include "device_state.h"
#include "diagnostics.h"
#include "legacy_integration.h"
#include "log_tags.h"
#include "ota.h"
#include "schedules.h"

static void set_result(
    command_result_t *result,
    bool accepted,
    bool applied,
    app_last_command_status_t status,
    const char *code,
    const char *message)
{
    if (result == NULL) {
        return;
    }

    memset(result, 0, sizeof(*result));
    result->accepted = accepted;
    result->applied = applied;
    result->status = status;
    if (code != NULL) {
        strncpy(result->code, code, sizeof(result->code) - 1);
    }
    if (message != NULL) {
        strncpy(result->message, message, sizeof(result->message) - 1);
    }
}

static void ensure_command_identity(app_command_t *command)
{
    app_runtime_context_t *runtime = app_state_get_context();

    if (command->id[0] == '\0') {
        snprintf(command->id, sizeof(command->id), "cmd-%08" PRIx32, esp_random());
    }

    if (command->device_id[0] == '\0' && runtime != NULL) {
        strncpy(command->device_id, runtime->mqtt_config.device_id, sizeof(command->device_id) - 1);
    }

    if (command->timestamp == 0) {
        command->timestamp = time(NULL);
    }
}

static esp_err_t reject(
    const app_command_t *command,
    command_result_t *result,
    const char *code,
    const char *message)
{
    set_result(result, false, false, APP_LAST_COMMAND_FAILED, code, message);
    ESP_ERROR_CHECK_WITHOUT_ABORT(device_state_set_command_status(APP_LAST_COMMAND_FAILED));
    ESP_ERROR_CHECK_WITHOUT_ABORT(device_state_set_error_code(code));
    ESP_ERROR_CHECK_WITHOUT_ABORT(diagnostics_record_error(code, message, true));
    if (command != NULL) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(diagnostics_record_command(command, result));
    }
    return ESP_ERR_INVALID_ARG;
}

static esp_err_t finalize_success(const app_command_t *command, const command_result_t *result)
{
    ESP_ERROR_CHECK_WITHOUT_ABORT(device_state_set_command_status(result->status));
    ESP_ERROR_CHECK_WITHOUT_ABORT(device_state_touch_last_seen());
    ESP_ERROR_CHECK_WITHOUT_ABORT(diagnostics_record_command(command, result));

    if (result->message[0] != '\0') {
        ESP_ERROR_CHECK_WITHOUT_ABORT(diagnostics_record_event(
            "command_applied",
            APP_EVENT_LEVEL_INFO,
            "Comando aplicado",
            result->message));
    }

    return ESP_OK;
}

static esp_err_t finalize_failure(app_command_t *command, command_result_t *result, esp_err_t err)
{
    if (result->code[0] == '\0') {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "command_failed", "Falha ao aplicar comando");
    }

    ESP_ERROR_CHECK_WITHOUT_ABORT(device_state_set_command_status(APP_LAST_COMMAND_FAILED));
    ESP_ERROR_CHECK_WITHOUT_ABORT(device_state_set_error_code(result->code));
    ESP_ERROR_CHECK_WITHOUT_ABORT(diagnostics_record_error(result->code, result->message, true));
    ESP_ERROR_CHECK_WITHOUT_ABORT(diagnostics_record_command(command, result));
    return err;
}

esp_err_t commands_init(void)
{
    return legacy_integration_init();
}

esp_err_t commands_execute(const app_command_t *command, command_result_t *result)
{
    app_command_t mutable_command = {0};
    esp_err_t err = ESP_OK;

    if (command == NULL || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memcpy(&mutable_command, command, sizeof(mutable_command));
    ensure_command_identity(&mutable_command);

    ESP_ERROR_CHECK_WITHOUT_ABORT(device_state_set_command_status(APP_LAST_COMMAND_SENDING));
    ESP_ERROR_CHECK_WITHOUT_ABORT(device_state_set_error_code(NULL));

    switch (mutable_command.type) {
    case APP_COMMAND_POWER_ON:
    case APP_COMMAND_POWER_OFF:
    case APP_COMMAND_SET_FREQUENCY:
    case APP_COMMAND_SET_PUMP:
    case APP_COMMAND_SET_SWING:
    case APP_COMMAND_RUN_DRAIN:
    case APP_COMMAND_STOP_DRAIN:
        err = legacy_integration_execute_command(&mutable_command, result);
        break;
    case APP_COMMAND_REQUEST_STATUS:
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Status solicitado");
        err = ESP_OK;
        break;
    case APP_COMMAND_REQUEST_CAPABILITIES:
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Capacidades solicitadas");
        err = ESP_OK;
        break;
    case APP_COMMAND_SYNC_SCHEDULES:
        err = schedules_set_table(&mutable_command.schedules);
        if (err == ESP_OK) {
            set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Agendamentos atualizados");
        } else {
            return reject(
                &mutable_command,
                result,
                "schedule_update_failed",
                "Falha ao salvar agendamentos");
        }
        break;
    case APP_COMMAND_START_OTA:
        err = ota_start(&mutable_command.ota_request);
        if (err == ESP_OK) {
            set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "OTA iniciada");
        } else {
            return reject(&mutable_command, result, "ota_start_failed", "Falha ao iniciar OTA");
        }
        break;
    default:
        return reject(
            &mutable_command,
            result,
            "unsupported_command",
            "Tipo de comando nao suportado");
    }

    if (err == ESP_OK) {
        return finalize_success(&mutable_command, result);
    }

    return finalize_failure(&mutable_command, result, err);
}

esp_err_t commands_execute_schedule(app_schedule_type_t type)
{
    app_command_t command = {0};
    command_result_t result = {0};
    app_runtime_context_t *runtime = app_state_get_context();

    if (runtime != NULL) {
        strncpy(command.device_id, runtime->mqtt_config.device_id, sizeof(command.device_id) - 1);
    }
    command.source = APP_COMMAND_SOURCE_SCHEDULE;
    command.timestamp = time(NULL);

    switch (type) {
    case APP_SCHEDULE_POWER_ON:
        command.type = APP_COMMAND_POWER_ON;
        break;
    case APP_SCHEDULE_POWER_OFF:
        command.type = APP_COMMAND_POWER_OFF;
        break;
    case APP_SCHEDULE_DRAIN_CYCLE:
        command.type = APP_COMMAND_RUN_DRAIN;
        strncpy(command.reason, "schedule", sizeof(command.reason) - 1);
        break;
    default:
        return ESP_ERR_INVALID_ARG;
    }

    return commands_execute(&command, &result);
}
