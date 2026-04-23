#include "legacy_integration.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "ihm_app.h"
#include "ihm_display.h"
#include "ihm_params.h"
#include "ihm_state.h"
#include "log_tags.h"

static SemaphoreHandle_t s_legacy_lock;

static esp_err_t lock_legacy(void)
{
    if (s_legacy_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(s_legacy_lock, pdMS_TO_TICKS(200)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}

static void unlock_legacy(void)
{
    xSemaphoreGive(s_legacy_lock);
}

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

static bool legacy_motor_active(void)
{
    return motor_running || output_frequency > 0.1f;
}

static bool legacy_system_engaged(void)
{
    return system_on || prewet_active || dryrun_active || legacy_motor_active();
}

static bool legacy_exaustao_lock_active(void)
{
    return exaustao_on || exaustao_restart_pending || exaustao_exit_pending;
}

static void format_fault_code(int code, char *buffer, size_t buffer_len)
{
    if (buffer == NULL || buffer_len == 0) {
        return;
    }

    if (code <= 0) {
        buffer[0] = '\0';
        return;
    }

    snprintf(buffer, buffer_len, "E%02d", code);
}

static app_drain_mode_t map_drain_mode(int value)
{
    switch (value) {
    case 2:
        return APP_DRAIN_MODE_TIMED;
    case 1:
        return APP_DRAIN_MODE_HYBRID;
    case 0:
    default:
        return APP_DRAIN_MODE_DISABLED;
    }
}

static app_pump_logic_mode_t map_pump_logic_mode(int value)
{
    switch (value) {
    case 2:
        return APP_PUMP_LOGIC_INDEPENDENT;
    case 1:
        return APP_PUMP_LOGIC_LINKED;
    case 0:
    default:
        return APP_PUMP_LOGIC_FORCED_OFF;
    }
}

static app_water_sensor_mode_t map_water_sensor_mode(int value)
{
    switch (value) {
    case 2:
        return APP_WATER_SENSOR_MODE_INVERTED;
    case 1:
        return APP_WATER_SENSOR_MODE_NORMAL;
    case 0:
    default:
        return APP_WATER_SENSOR_MODE_DISABLED;
    }
}

static app_resume_mode_t map_resume_mode(int value)
{
    return value == 1 ? APP_RESUME_LAST_STATE : APP_RESUME_ALWAYS_OFF;
}

static app_auto_reset_mode_t map_auto_reset_mode(int value)
{
    return value == 1 ? APP_AUTO_RESET_ENABLED : APP_AUTO_RESET_DISABLED;
}

static app_peripheral_state_t get_pump_state(void)
{
    if (params[IDX_P82].value == 0 || params[IDX_P85].value == 0) {
        return APP_PERIPHERAL_UNAVAILABLE;
    }
    return bomba_on ? APP_PERIPHERAL_ON : APP_PERIPHERAL_OFF;
}

static app_peripheral_state_t get_swing_state(void)
{
    if (params[IDX_P81].value == 0) {
        return APP_PERIPHERAL_UNAVAILABLE;
    }
    return swing_on ? APP_PERIPHERAL_ON : APP_PERIPHERAL_OFF;
}

static app_peripheral_state_t get_drain_state(void)
{
    if (params[IDX_P80].value == 0) {
        return APP_PERIPHERAL_UNAVAILABLE;
    }
    return (dreno_status != DRENO_IDLE || dreno_post_wait_active) ? APP_PERIPHERAL_ON : APP_PERIPHERAL_OFF;
}

static app_water_level_state_t get_water_level_state(void)
{
    if (params[IDX_P85].value == 0) {
        return APP_WATER_LEVEL_DISABLED;
    }

    if (current_state == STATE_ERROR && current_error_code == E08_COMM && last_status_rx_us == 0) {
        return APP_WATER_LEVEL_UNKNOWN;
    }

    return water_shortage ? APP_WATER_LEVEL_LOW : APP_WATER_LEVEL_OK;
}

static app_ready_state_t get_ready_state(void)
{
    if (current_state == STATE_ERROR) {
        return APP_READY_STATE_FAULT;
    }

    if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
        return APP_READY_STATE_DRAINING;
    }

    if (prewet_active || exaustao_restart_pending || dryrun_restart_pending) {
        return APP_READY_STATE_STARTING;
    }

    if (dryrun_active || exaustao_exit_pending) {
        return APP_READY_STATE_STOPPING;
    }

    if (legacy_motor_active()) {
        return APP_READY_STATE_RUNNING;
    }

    return APP_READY_STATE_READY;
}

static esp_err_t execute_power_command(bool power_on, command_result_t *result)
{
    if (current_state == STATE_ERROR && current_error_code != E08_COMM) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "fault_active", "Equipamento em falha local");
        return ESP_FAIL;
    }

    if (legacy_exaustao_lock_active()) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "exaustao_active", "Comando bloqueado durante a exaustao");
        return ESP_FAIL;
    }

    if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "drain_active", "Ciclo de dreno em andamento");
        return ESP_FAIL;
    }

    if (power_on) {
        if (legacy_system_engaged()) {
            set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Climatizador ja estava ligado");
            return ESP_OK;
        }

        handle_button_event(BTN_ONOFF, false);
        if (legacy_system_engaged()) {
            set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Climatizador ligado");
            return ESP_OK;
        }

        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "power_on_blocked", "Nao foi possivel ligar o climatizador");
        return ESP_FAIL;
    }

    if (!legacy_system_engaged()) {
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Climatizador ja estava desligado");
        return ESP_OK;
    }

    handle_button_event(BTN_ONOFF, prewet_active || dryrun_active);
    if (!legacy_system_engaged() || current_state == STATE_READY) {
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Climatizador desligado");
        return ESP_OK;
    }

    set_result(result, false, false, APP_LAST_COMMAND_FAILED, "power_off_blocked", "Nao foi possivel desligar o climatizador");
    return ESP_FAIL;
}

static esp_err_t execute_frequency_command(const app_command_t *command, command_result_t *result)
{
    int target = clamp_i(command->freq_target_hz, params[IDX_P20].value, params[IDX_P21].value);

    if (target != command->freq_target_hz) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "freq_out_of_range", "Frequencia fora de fMinHz e fMaxHz");
        return ESP_FAIL;
    }

    if (dryrun_active) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "frequency_locked", "Frequencia bloqueada durante a secagem");
        return ESP_FAIL;
    }

    if (ihm_set_target_frequency_remote(target) != ESP_OK) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "command_busy", "IHM ocupada processando outro comando");
        return ESP_FAIL;
    }

    set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Frequencia alvo atualizada");
    return ESP_OK;
}

static esp_err_t execute_pump_command(bool enabled, command_result_t *result)
{
    if (params[IDX_P82].value == 0 || params[IDX_P85].value == 0) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "pump_unavailable", "Climatizar indisponivel neste equipamento");
        return ESP_FAIL;
    }

    if (legacy_exaustao_lock_active()) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "exaustao_active", "Comando bloqueado durante a exaustao");
        return ESP_FAIL;
    }

    if (prewet_active || dryrun_active) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "timed_cycle_active", "Controle bloqueado durante ciclos temporizados");
        return ESP_FAIL;
    }

    if (!system_on) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "system_off", "Sistema desligado para controle da bomba");
        return ESP_FAIL;
    }

    if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "drain_active", "Controle bloqueado durante o dreno");
        return ESP_FAIL;
    }

    if (enabled == bomba_on) {
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", enabled ? "Bomba ja estava ligada" : "Bomba ja estava desligada");
        return ESP_OK;
    }

    handle_button_event(enabled ? BTN_CLIMATIZAR : BTN_VENTILAR, false);
    if (bomba_on == enabled) {
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", enabled ? "Bomba ligada" : "Bomba desligada");
        return ESP_OK;
    }

    set_result(result, false, false, APP_LAST_COMMAND_FAILED, "pump_blocked", "Nao foi possivel alterar a bomba");
    return ESP_FAIL;
}

static esp_err_t execute_swing_command(bool enabled, command_result_t *result)
{
    if (params[IDX_P81].value == 0) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "swing_unavailable", "Swing desabilitado neste equipamento");
        return ESP_FAIL;
    }

    if (legacy_exaustao_lock_active()) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "exaustao_active", "Comando bloqueado durante a exaustao");
        return ESP_FAIL;
    }

    if (!legacy_motor_active() || prewet_active || dryrun_active) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "swing_blocked", "Swing exige motor em funcionamento");
        return ESP_FAIL;
    }

    if (enabled == swing_on) {
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", enabled ? "Swing ja estava ligado" : "Swing ja estava desligado");
        return ESP_OK;
    }

    handle_button_event(BTN_SWING, false);
    if (swing_on == enabled) {
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", enabled ? "Swing ligado" : "Swing desligado");
        return ESP_OK;
    }

    set_result(result, false, false, APP_LAST_COMMAND_FAILED, "swing_blocked", "Nao foi possivel alterar o swing");
    return ESP_FAIL;
}

static esp_err_t execute_drain_command(bool start, command_result_t *result)
{
    bool active = (dreno_status != DRENO_IDLE || dreno_post_wait_active);

    if (params[IDX_P80].value == 0) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "drain_unavailable", "Dreno desabilitado neste equipamento");
        return ESP_FAIL;
    }

    if (legacy_exaustao_lock_active()) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "exaustao_active", "Comando bloqueado durante a exaustao");
        return ESP_FAIL;
    }

    if (prewet_active || dryrun_active) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "timed_cycle_active", "Dreno bloqueado durante ciclos temporizados");
        return ESP_FAIL;
    }

    if (start) {
        if (active) {
            set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Rotina de dreno ja estava em andamento");
            return ESP_OK;
        }

        handle_button_event(BTN_DRENO, false);
        active = (dreno_status != DRENO_IDLE || dreno_post_wait_active);
        if (active) {
            set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Rotina de dreno iniciada");
            return ESP_OK;
        }

        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "drain_start_failed", "Nao foi possivel iniciar o dreno");
        return ESP_FAIL;
    }

    if (!active) {
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Rotina de dreno ja estava parada");
        return ESP_OK;
    }

    if (params[IDX_P80].value != 1) {
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "drain_stop_unsupported", "Modo de dreno atual nao permite parada remota imediata");
        return ESP_FAIL;
    }

    handle_button_event(BTN_DRENO, false);
    active = (dreno_status != DRENO_IDLE || dreno_post_wait_active);
    if (!active) {
        set_result(result, true, true, APP_LAST_COMMAND_APPLIED, "ok", "Rotina de dreno interrompida");
        return ESP_OK;
    }

    set_result(result, false, false, APP_LAST_COMMAND_FAILED, "drain_stop_failed", "Nao foi possivel interromper o dreno");
    return ESP_FAIL;
}

esp_err_t legacy_integration_init(void)
{
    if (s_legacy_lock == NULL) {
        s_legacy_lock = xSemaphoreCreateMutex();
        if (s_legacy_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    return ESP_OK;
}

esp_err_t legacy_integration_get_capabilities(device_capabilities_t *capabilities)
{
    if (capabilities == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(legacy_integration_init(), LOG_TAG_LEGACY_INTEGRATION, "init");
    ESP_RETURN_ON_ERROR(lock_legacy(), LOG_TAG_LEGACY_INTEGRATION, "lock");

    memset(capabilities, 0, sizeof(*capabilities));
    capabilities->f_min_hz = params[IDX_P20].value;
    capabilities->f_max_hz = params[IDX_P21].value;
    capabilities->pump_available = params[IDX_P82].value != 0 && params[IDX_P85].value != 0;
    capabilities->swing_available = params[IDX_P81].value != 0;
    capabilities->drain_available = params[IDX_P80].value != 0;
    capabilities->water_sensor_enabled = params[IDX_P85].value != 0;
    capabilities->drain_mode = map_drain_mode(params[IDX_P80].value);
    capabilities->drain_time_sec = params[IDX_P83].value * 60;
    capabilities->drain_return_delay_sec = params[IDX_P84].value * 60;
    capabilities->pump_logic_mode = map_pump_logic_mode(params[IDX_P82].value);
    capabilities->water_sensor_mode = map_water_sensor_mode(params[IDX_P85].value);
    capabilities->pre_wet_sec = params[IDX_P30].value * 60;
    capabilities->dry_panel_sec = params[IDX_P31].value * 60;
    capabilities->dry_panel_freq_hz = params[IDX_P32].value;
    capabilities->resume_mode = map_resume_mode(params[IDX_P12].value);
    capabilities->auto_reset_mode = map_auto_reset_mode(params[IDX_P44].value);

    unlock_legacy();
    return ESP_OK;
}

esp_err_t legacy_integration_get_state(device_state_t *state)
{
    if (state == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(legacy_integration_init(), LOG_TAG_LEGACY_INTEGRATION, "init");
    ESP_RETURN_ON_ERROR(lock_legacy(), LOG_TAG_LEGACY_INTEGRATION, "lock");

    memset(state, 0, sizeof(*state));
    state->inverter_running = legacy_motor_active();
    state->freq_current_hz = (int)(output_frequency + 0.5f);
    state->freq_target_hz = clamp_i(target_frequency, params[IDX_P20].value, params[IDX_P21].value);
    state->pump_state = get_pump_state();
    state->swing_state = get_swing_state();
    state->drain_state = get_drain_state();
    state->water_level_state = get_water_level_state();
    state->ready_state = get_ready_state();
    state->last_command_status = APP_LAST_COMMAND_IDLE;
    state->last_seen = time(NULL);
    format_fault_code(current_error_code, state->last_error_code, sizeof(state->last_error_code));

    unlock_legacy();
    return ESP_OK;
}

esp_err_t legacy_integration_execute_command(const app_command_t *command, command_result_t *result)
{
    esp_err_t err = ESP_OK;

    if (command == NULL || result == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(legacy_integration_init(), LOG_TAG_LEGACY_INTEGRATION, "init");
    ESP_RETURN_ON_ERROR(lock_legacy(), LOG_TAG_LEGACY_INTEGRATION, "lock");

    switch (command->type) {
    case APP_COMMAND_POWER_ON:
        err = execute_power_command(true, result);
        break;
    case APP_COMMAND_POWER_OFF:
        err = execute_power_command(false, result);
        break;
    case APP_COMMAND_SET_FREQUENCY:
        err = execute_frequency_command(command, result);
        break;
    case APP_COMMAND_SET_PUMP:
        err = execute_pump_command(command->enabled, result);
        break;
    case APP_COMMAND_SET_SWING:
        err = execute_swing_command(command->enabled, result);
        break;
    case APP_COMMAND_RUN_DRAIN:
        err = execute_drain_command(true, result);
        break;
    case APP_COMMAND_STOP_DRAIN:
        err = execute_drain_command(false, result);
        break;
    default:
        set_result(result, false, false, APP_LAST_COMMAND_FAILED, "unsupported_command", "Comando nao suportado pelo legado");
        err = ESP_ERR_NOT_SUPPORTED;
        break;
    }

    unlock_legacy();
    return err;
}
