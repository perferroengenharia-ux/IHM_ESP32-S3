#include "ihm_state.h"
#include "ihm_params.h"
#include "ihm_display.h"
#include "ihm_comm.h"
#include "ihm_app.h"
#include "ihm_io.h"
#include "legacy_comm.h"
#include "freertos/semphr.h"

void normalize_local_modes_by_params(void);
void pulse_buttons(uint8_t bits);
uint8_t consume_button_mask_for_tx(void);
void maybe_clear_button_pulse_after_tx(void);
uint8_t get_aux_flags(void);
int telemetry_current_ma_to_display_a(uint16_t current_ma);
bool telemetry_overload_trip(uint16_t current_ma);
void enter_error(int code);
void clear_error_manual_ack(void);
void clear_error_auto(void);
void apply_menu_back(void);
void apply_menu_enter_or_confirm(void);
void change_menu_or_frequency(int dir);
void finish_prewet_now(void);
void finish_dryrun_now(bool immediate_stop);
void force_finish_all_timed_cycles(void);
void phase_service(void);
void exaustao_service(void);
void set_motor_running_ex(bool run, bool skip_timers);
void set_motor_running(bool run);
void handle_dreno_led(void);
void request_exaustao_stop(void);
void handle_dreno_end(void);
void dreno_service(void);
static void handle_button_event_impl(button_id_t id, bool long_press);
void ihm_app_start(void);

static SemaphoreHandle_t s_command_dispatch_lock = NULL;

static bool lock_command_dispatch(TickType_t timeout_ticks) {
    if (s_command_dispatch_lock == NULL) {
        s_command_dispatch_lock = xSemaphoreCreateMutex();
        if (s_command_dispatch_lock == NULL) {
            ESP_LOGE(TAG, "Falha ao criar mutex de comandos");
            return false;
        }
    }

    if (xSemaphoreTake(s_command_dispatch_lock, timeout_ticks) != pdTRUE) {
        ESP_LOGW(TAG, "Timeout aguardando mutex de comandos");
        return false;
    }

    return true;
}

static void unlock_command_dispatch(void) {
    if (s_command_dispatch_lock != NULL) {
        xSemaphoreGive(s_command_dispatch_lock);
    }
}

void normalize_local_modes_by_params(void) {
    /* P81: 0=desabilitado, 1=NA, 2=NF.\n     * Na IHM, 1 e 2 significam 'swing habilitado'; a polaridade real\n     * é aplicada no MI. Só P81=0 força desligado. */
    if (params[IDX_P81].value == 0) {
        swing_on = false;
    }

    if (params[IDX_P82].value == 0 || params[IDX_P85].value == 0) {
        bomba_on = false;
        saved_bomba_on = false;
        saved_resume_bomba_on = false;
    }
}

void pulse_buttons(uint8_t bits) {
    g_button_pulse_mask |= bits;
    g_button_pulse_until_us = esp_timer_get_time() + ((int64_t)BUTTON_PULSE_MS * 1000LL);
}

uint8_t consume_button_mask_for_tx(void) {
    if (g_button_pulse_mask == 0) {
        return 0;
    }

    if (esp_timer_get_time() > g_button_pulse_until_us) {
        g_button_pulse_mask = 0;
        return 0;
    }

    return g_button_pulse_mask;
}

void maybe_clear_button_pulse_after_tx(void) {
    if (esp_timer_get_time() > g_button_pulse_until_us) {
        g_button_pulse_mask = 0;
    }
}

uint8_t get_aux_flags(void) {
    normalize_local_modes_by_params();

    bool motor_active_ui = (motor_running || output_frequency > 0.1f) && !prewet_active && !dryrun_active;

    uint8_t f = 0;
    if (bomba_on)      f |= AUX_BIT_BOMBA;
    if (swing_on && motor_active_ui) f |= AUX_BIT_SWING;
    if (exaustao_on)   f |= AUX_BIT_EXAUSTAO;
    if (dreno_status != DRENO_IDLE) f |= AUX_BIT_DRENO;
    if (system_on)     f |= AUX_BIT_SYSTEM_ON;
    return f;
}

int telemetry_current_ma_to_display_a(uint16_t current_ma) {
    return (int)((current_ma + 500U) / 1000U);
}

bool telemetry_overload_trip(uint16_t current_ma) {
    int threshold_a = clamp_i(params[IDX_P43].value, params[IDX_P43].min_val, params[IDX_P43].max_val);
    uint32_t threshold_ma = (uint32_t)threshold_a * 1000U;
    return (uint32_t)current_ma > threshold_ma;
}

void enter_error(int code) {
    if (current_state == STATE_ERROR && current_error_code != E08_COMM) {
        return;
    }

    if (current_state != STATE_ERROR) {
        motor_was_running_before_error = motor_running;
        target_before_error = target_frequency;
        saved_error_bomba_on = bomba_on;
        saved_error_swing_on = swing_on;
        saved_error_exaustao_on = exaustao_on;
        saved_error_system_on = system_on;
    }

    prewet_active = false;
    prewet_end_us = 0;
    dryrun_active = false;
    dryrun_restart_pending = false;
    dryrun_exit_restore_pending = false;
    dryrun_end_us = 0;

    current_error_code = code;
    fault_clear_pending_ack = false;
    params[IDX_P06].value = code;
    error_history_push((uint8_t)code);

    current_state = STATE_ERROR;
    motor_running = false;
    system_on = false;
    pulse_buttons(BTN_BIT_STOP);
    update_display_logic();
    update_leds();
}

void clear_error_manual_ack(void) {
    current_error_code = 0;
    fault_clear_pending_ack = false;
    prewet_active = false;
    prewet_end_us = 0;
    dryrun_active = false;
    dryrun_restart_pending = false;
    dryrun_exit_restore_pending = false;
    dryrun_end_us = 0;
    motor_running = false;

    /* Com P44=0, reconhecer o erro NÃO deve religar o sistema nem periféricos.
     * Apenas memoriza o estado anterior para o próximo comando de partida. */
    saved_resume_bomba_on = saved_error_bomba_on;
    saved_resume_swing_on = saved_error_swing_on;
    saved_resume_exaustao_on = saved_error_exaustao_on;
    saved_bomba_on = saved_error_bomba_on;

    system_on = false;
    bomba_on = false;
    swing_on = false;
    exaustao_on = false;
    exaustao_restart_pending = false;
    exaustao_exit_pending = false;
    g_direction = (uint8_t)params[IDX_P51].value;
    current_state = STATE_READY;

    normalize_local_modes_by_params();
    refresh_run_ready_state_from_output();
    update_display_logic();
    update_leds();
}

void clear_error_auto(void) {
    current_error_code = 0;
    fault_clear_pending_ack = false;
    prewet_active = false;
    prewet_end_us = 0;
    dryrun_active = false;
    dryrun_restart_pending = false;
    dryrun_exit_restore_pending = false;
    dryrun_end_us = 0;

    bomba_on = saved_error_bomba_on;
    swing_on = saved_error_swing_on;
    exaustao_on = saved_error_exaustao_on;
    saved_resume_bomba_on = bomba_on;
    saved_resume_swing_on = swing_on;
    saved_resume_exaustao_on = exaustao_on;
    normalize_local_modes_by_params();
    g_direction = exaustao_on ? (uint8_t)(params[IDX_P51].value ? 0 : 1) : (uint8_t)params[IDX_P51].value;

    if (params[IDX_P44].value == 1 && motor_was_running_before_error) {
        motor_running = true;
        system_on = true;
        current_state = STATE_RUN;
        target_frequency = (params[IDX_P12].value == 1)
            ? clamp_i(target_before_error, params[IDX_P20].value, params[IDX_P21].value)
            : params[IDX_P20].value;
        pulse_buttons(BTN_BIT_START);
    } else {
        motor_running = false;
        system_on = saved_error_system_on;
        current_state = STATE_READY;
        refresh_run_ready_state_from_output();
    }

    update_display_logic();
    update_leds();
}

void apply_menu_back(void) {
    if (current_state == STATE_ERROR) return;

    if (current_state == STATE_MENU_EDIT) {
        if (params[current_param_idx].id == 0) params[IDX_P00].value = 0;
        current_state = STATE_MENU_SEL;
    } else if (current_state == STATE_MENU_SEL) {
        current_state = (motor_running || output_frequency > 0.1f) ? STATE_RUN : STATE_READY;
    } else {
        current_param_idx = IDX_P00;
        current_state = STATE_MENU_SEL;
    }
}

void apply_menu_enter_or_confirm(void) {
    if (current_state == STATE_ERROR) return;

    if (current_state == STATE_MENU_SEL) {
        if (params[current_param_idx].id == 6) err_view_offset = 0;
        temp_edit_value = params[current_param_idx].value;
        current_state = STATE_MENU_EDIT;
        return;
    }

    if (current_state == STATE_MENU_EDIT) {
        int p_id = params[current_param_idx].id;
        bool motor_active = (motor_running || output_frequency > 0.1f);

        if (p_id == 6) {
            current_state = STATE_MENU_SEL;
            return;
        }

        if (p_id == 0) {
            if (temp_edit_value == 7) {
                is_locked = !is_locked;
                nvs_save_lock();
            } else if (temp_edit_value == 101 && !motor_active) {
                request_mi_factory_reset();
                for (int i = 0; i < PARAM_COUNT; i++) {
                    if (!params[i].read_only) {
                        params[i].value = params[i].def_val;
                    }
                }
                saved_frequency = params[IDX_P20].value;
                target_frequency = params[IDX_P20].value;
                is_locked = true;
                enforce_param_coherence();

                /* Factory reset must restore the default startup mode:
                 * CLIMATIZAR enabled for the next start, with swing/exaustao off.
                 */
                system_on = false;
                motor_running = false;
                bomba_on = (params[IDX_P82].value != 0 && params[IDX_P85].value != 0);
                swing_on = false;
                exaustao_on = false;
                saved_bomba_on = bomba_on;
                saved_resume_bomba_on = bomba_on;
                saved_resume_swing_on = false;
                saved_resume_exaustao_on = false;
                prewet_active = false;
                dryrun_active = false;
                dreno_status = DRENO_IDLE;
                dreno_post_wait_active = false;
                exaustao_restart_pending = false;
                exaustao_exit_pending = false;
                current_state = STATE_READY;
                g_direction = (uint8_t)params[IDX_P51].value;
                update_leds();
                update_display_logic();

                for (int i = 0; i < PARAM_COUNT; i++) {
                    if (!params[i].read_only) nvs_save_param_by_index(i);
                    if (is_mi_synced_index(i)) params[i].pending_sync = true;
                }
                nvs_save_saved_frequency();
                nvs_save_lock();
            }
            params[IDX_P00].value = 0;
        } else if (!is_locked && !params[current_param_idx].read_only) {
            bool blocked = motor_active &&
                           (p_id == 10 || p_id == 11 || p_id == 20 || p_id == 21 ||
                            p_id == 32 || p_id == 35 || p_id == 42 || p_id == 43 ||
                            p_id == 45 || p_id == 51);
            if (!blocked) {
                int max_limit = (p_id == 32) ? params[IDX_P21].value : params[current_param_idx].max_val;
                if (temp_edit_value >= params[current_param_idx].min_val && temp_edit_value <= max_limit) {
                    if (!(p_id == 20 && temp_edit_value >= params[IDX_P21].value) &&
                        !(p_id == 21 && temp_edit_value <= params[IDX_P20].value)) {
                        params[current_param_idx].value = temp_edit_value;
                        enforce_param_coherence();
                        if (current_param_idx == IDX_P51) {
                            g_direction = exaustao_on ? (uint8_t)(params[IDX_P51].value ? 0 : 1) : (uint8_t)params[IDX_P51].value;
                        }
                        nvs_save_param_by_index(current_param_idx);
                        mark_param_pending_if_synced_to_mi(current_param_idx);
                    }
                }
            }
        }

        current_state = STATE_MENU_SEL;
        return;
    }

    current_param_idx = IDX_P00;
    current_state = STATE_MENU_SEL;
}

void change_menu_or_frequency(int dir) {
    if (current_state == STATE_RUN || current_state == STATE_READY) {
        if (dir > 0) {
            if (target_frequency < params[IDX_P21].value) target_frequency++;
            pulse_buttons(BTN_BIT_UP);
        } else {
            if (target_frequency > params[IDX_P20].value) target_frequency--;
            pulse_buttons(BTN_BIT_DOWN);
        }
        if (params[IDX_P12].value == 1) {
            saved_frequency = target_frequency;
            nvs_save_saved_frequency();
        }
        return;
    }

    if (current_state == STATE_MENU_SEL) {
        if (dir > 0) current_param_idx = (current_param_idx + 1) % PARAM_COUNT;
        else current_param_idx = (current_param_idx - 1 + PARAM_COUNT) % PARAM_COUNT;
        return;
    }

    if (current_state == STATE_MENU_EDIT) {
        int p_id = params[current_param_idx].id;
        if (p_id == 6) {
            if (dir > 0) {
                if (err_count > 0 && err_view_offset < (int)err_count - 1) err_view_offset++;
            } else {
                if (err_count > 0 && err_view_offset > 0) err_view_offset--;
            }
            return;
        }

        bool motor_active = (motor_running || output_frequency > 0.1f);
        bool can_change = true;
        if (params[current_param_idx].read_only || (is_locked && p_id != 0)) can_change = false;
        if (motor_active &&
            (p_id == 10 || p_id == 11 || p_id == 20 || p_id == 21 ||
             p_id == 32 || p_id == 35 || p_id == 42 || p_id == 43 ||
             p_id == 45 || p_id == 51)) {
            can_change = false;
        }

        if (!can_change) return;

        if (p_id == 42) {
            if (dir > 0 && temp_edit_value < 15) temp_edit_value += 5;
            if (dir < 0 && temp_edit_value > 5) temp_edit_value -= 5;
        } else {
            int max_limit = (p_id == 32) ? params[IDX_P21].value : params[current_param_idx].max_val;
            if (dir > 0 && temp_edit_value < max_limit) temp_edit_value++;
            if (dir < 0 && temp_edit_value > params[current_param_idx].min_val) temp_edit_value--;
        }
    }
}

void finish_prewet_now(void) {
    if (!prewet_active) return;
    prewet_active = false;
    prewet_end_us = 0;
    motor_running = true;
    system_on = true;
    current_state = STATE_RUN;
    pulse_buttons(BTN_BIT_START);
    update_display_logic();
    update_leds();
}

void finish_dryrun_now(bool immediate_stop) {
    if (!dryrun_active) return;
    dryrun_active = false;
    dryrun_restart_pending = false;
    dryrun_end_us = 0;

    if (params[IDX_P33].value == 1 && (motor_running || output_frequency > 0.1f)) {
        motor_running = false;
        system_on = false;
        dryrun_exit_restore_pending = true;
        pulse_buttons(BTN_BIT_STOP);
        current_state = (output_frequency > 0.1f) ? STATE_RUN : STATE_READY;
        update_display_logic();
        update_leds();
        ESP_LOGW(TAG, "Secagem P31: aguardando motor parar para restaurar o sentido.");
        return;
    }

    motor_running = false;
    system_on = false;
    dryrun_exit_restore_pending = false;
    g_direction = dryrun_restore_direction;
    if (params[IDX_P12].value == 1) {
        saved_frequency = clamp_i(saved_target_before_stop, params[IDX_P20].value, params[IDX_P21].value);
        nvs_save_saved_frequency();
    }
    pulse_buttons(BTN_BIT_STOP);
    if (immediate_stop) {
        current_state = STATE_READY;
    } else {
        refresh_run_ready_state_from_output();
        current_state = STATE_READY;
    }
    update_display_logic();
    update_leds();
}

void force_finish_all_timed_cycles(void) {
    if (prewet_active) {
        finish_prewet_now();
        return;
    }
    if (dryrun_active) {
        finish_dryrun_now(true);
        return;
    }
    if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
        handle_dreno_end();
    }
}

void phase_service(void) {
    int64_t now = esp_timer_get_time();

    if (prewet_active) {
        if (water_shortage) {
            ESP_LOGW(TAG, "P30 interrompido por falta de água: ligando motor imediatamente.");
            finish_prewet_now();
        } else if (prewet_end_us > 0 && now >= prewet_end_us) {
            finish_prewet_now();
        }
    }

    if (dryrun_restart_pending && output_frequency <= 0.1f) {
        dryrun_restart_pending = false;
        g_direction = dryrun_pending_direction;
        motor_running = true;
        system_on = true;
        current_state = STATE_RUN;
        pulse_buttons(BTN_BIT_START);
        update_display_logic();
        update_leds();
        ESP_LOGW(TAG, "Secagem P31: motor religado em sentido invertido.");
        return;
    }

    if (dryrun_exit_restore_pending && output_frequency <= 0.1f) {
        dryrun_exit_restore_pending = false;
        g_direction = dryrun_restore_direction;
        if (params[IDX_P12].value == 1) {
            saved_frequency = clamp_i(saved_target_before_stop, params[IDX_P20].value, params[IDX_P21].value);
            nvs_save_saved_frequency();
        }
        current_state = STATE_READY;
        update_display_logic();
        update_leds();
        ESP_LOGW(TAG, "Secagem P31: sentido restaurado com o motor parado.");
        return;
    }

    if (dryrun_active && dryrun_end_us > 0 && now >= dryrun_end_us) {
        finish_dryrun_now(false);
    }

    exaustao_service();
}

void exaustao_service(void) {
    int64_t now = esp_timer_get_time();

    if (current_state == STATE_ERROR) return;

    if (exaustao_restart_pending && output_frequency <= 0.1f) {
        exaustao_restart_pending = false;
        g_direction = exaustao_pending_direction;
        motor_running = true;
        system_on = true;
        current_state = STATE_RUN;
        pulse_buttons(BTN_BIT_START);
        if (params[IDX_P86].value > 0) {
            exaustao_end_us = now + ((int64_t)params[IDX_P86].value * 60LL * 1000000LL);
        } else {
            exaustao_end_us = 0;
        }
        update_display_logic();
        update_leds();
        ESP_LOGW(TAG, "Exaustão: motor religado em sentido invertido.");
        return;
    }

    if (exaustao_on && !exaustao_restart_pending && !exaustao_exit_pending && exaustao_end_us > 0 && now >= exaustao_end_us) {
        ESP_LOGW(TAG, "Tempo de exaustão P86 concluído.");
        request_exaustao_stop();
        return;
    }

    if (exaustao_exit_pending && output_frequency <= 0.1f) {
        exaustao_exit_pending = false;
        exaustao_on = false;
        exaustao_end_us = 0;
        bomba_on = false;
        swing_on = false;
        g_direction = (uint8_t)params[IDX_P51].value;
        target_frequency = (params[IDX_P12].value == 1)
            ? clamp_i(saved_frequency, params[IDX_P20].value, params[IDX_P21].value)
            : params[IDX_P20].value;
        motor_running = false;
        system_on = false;
        current_state = STATE_READY;
        saved_resume_exaustao_on = false;
        exaustao_pending_direction = (uint8_t)params[IDX_P51].value;
        update_display_logic();
        update_leds();
        ESP_LOGW(TAG, "Exaustão finalizada: sistema voltou para pronto.");
    }
}

void set_motor_running_ex(bool run, bool skip_timers) {
    if (run) {
        system_on = true;
        bomba_on = saved_resume_bomba_on;
        swing_on = saved_resume_swing_on;
        exaustao_on = saved_resume_exaustao_on;
        saved_bomba_on = saved_resume_bomba_on;
        g_direction = exaustao_on ? (uint8_t)(params[IDX_P51].value ? 0 : 1) : (uint8_t)params[IDX_P51].value;
        normalize_local_modes_by_params();
        target_frequency = (params[IDX_P12].value == 1) ? saved_frequency : params[IDX_P20].value;

        dryrun_active = false;
        dryrun_restart_pending = false;
        dryrun_exit_restore_pending = false;
        dryrun_restore_direction = g_direction;
        dryrun_pending_direction = g_direction;
        dryrun_end_us = 0;
        exaustao_end_us = 0;

        if (!skip_timers && bomba_on && !exaustao_on && params[IDX_P30].value > 0) {
            prewet_active = true;
            prewet_end_us = esp_timer_get_time() + ((int64_t)params[IDX_P30].value * 60LL * 1000000LL);
            motor_running = false;
            current_state = STATE_RUN;
        } else {
            prewet_active = false;
            prewet_end_us = 0;
            motor_running = true;
            current_state = STATE_RUN;
            pulse_buttons(BTN_BIT_START);
        }
    } else {
        saved_resume_bomba_on = exaustao_on ? saved_bomba_on : bomba_on;
        exaustao_end_us = 0;
        saved_resume_swing_on = swing_on;
        saved_resume_exaustao_on = exaustao_on;
        saved_target_before_stop = clamp_i(target_frequency, params[IDX_P20].value, params[IDX_P21].value);

        if (!skip_timers && motor_running && bomba_on && !exaustao_on && params[IDX_P31].value > 0) {
            prewet_active = false;
            prewet_end_us = 0;
            dryrun_active = true;
            dryrun_restart_pending = false;
            dryrun_exit_restore_pending = false;
            dryrun_restore_direction = g_direction;
            dryrun_pending_direction = (uint8_t)(g_direction ? 0 : 1);
            dryrun_end_us = esp_timer_get_time() + ((int64_t)params[IDX_P31].value * 60LL * 1000000LL);
            bomba_on = false;
            current_state = STATE_RUN;
            if (params[IDX_P32].value == 0) {
                float hold_src = (output_frequency > 0.1f) ? output_frequency : (float)target_frequency;
                int hold_freq = (int)(hold_src + 0.5f);
                target_frequency = clamp_i(hold_freq, params[IDX_P20].value, params[IDX_P21].value);
            } else {
                target_frequency = clamp_i(params[IDX_P32].value, params[IDX_P20].value, params[IDX_P21].value);
            }
            if (params[IDX_P33].value == 1) {
                motor_running = false;
                system_on = true;
                dryrun_restart_pending = true;
                pulse_buttons(BTN_BIT_STOP);
                ESP_LOGW(TAG, "Secagem P31: parando motor para inverter o sentido.");
            }
        } else {
            prewet_active = false;
            prewet_end_us = 0;
            dryrun_active = false;
            dryrun_restart_pending = false;
            dryrun_exit_restore_pending = false;
            dryrun_end_us = 0;
            motor_running = false;
            system_on = false;
            refresh_run_ready_state_from_output();
            if (params[IDX_P12].value == 1) {
                saved_frequency = clamp_i(saved_target_before_stop, params[IDX_P20].value, params[IDX_P21].value);
                nvs_save_saved_frequency();
            }
            pulse_buttons(BTN_BIT_STOP);
        }
    }
    update_display_logic();
    update_leds();
}

void set_motor_running(bool run) {
    set_motor_running_ex(run, false);
}

void handle_dreno_led(void) {
    if (dreno_status == DRENO_AGUARDANDO_LED) {
        dreno_status = DRENO_EM_CURSO;
        ESP_LOGW(TAG, "MI confirmou início do dreno.");
        update_leds();
    }
}

void request_exaustao_stop(void) {
    int held_freq = (output_frequency > 0.1f) ? (int)(output_frequency + 0.5f) : target_frequency;
    held_freq = clamp_i(held_freq, params[IDX_P20].value, params[IDX_P21].value);

    exaustao_saved_frequency = held_freq;
    exaustao_restart_pending = false;
    exaustao_end_us = 0;

    if (motor_running || output_frequency > 0.1f) {
        motor_running = false;
        system_on = true;
        current_state = STATE_RUN;
        exaustao_exit_pending = true;
        pulse_buttons(BTN_BIT_STOP);
        ESP_LOGW(TAG, "Saindo da exaustão: parando motor para voltar ao pronto.");
    } else {
        exaustao_exit_pending = false;
        exaustao_on = false;
        g_direction = (uint8_t)params[IDX_P51].value;
        target_frequency = (params[IDX_P12].value == 1)
            ? clamp_i(saved_frequency, params[IDX_P20].value, params[IDX_P21].value)
            : params[IDX_P20].value;
        motor_running = false;
        system_on = false;
        current_state = STATE_READY;
        saved_resume_exaustao_on = false;
        exaustao_pending_direction = (uint8_t)params[IDX_P51].value;
        ESP_LOGW(TAG, "Saindo da exaustão: sistema voltou ao pronto.");
    }
    update_display_logic();
    update_leds();
}

void handle_dreno_end(void) {
    if (dreno_status == DRENO_EM_CURSO || dreno_status == DRENO_AGUARDANDO_LED || dreno_post_wait_active) {
        /* Preserve the peripheral state that existed before dreno started.
         * set_motor_running_ex(false, ...) normally snapshots the CURRENT states,
         * but during dreno they are intentionally forced off. If we do not preserve
         * them here, the next start will forget climatizar/swing/exaustao. */
        bool resume_bomba = saved_resume_bomba_on;
        bool resume_swing = saved_resume_swing_on;
        bool resume_exaustao = saved_resume_exaustao_on;

        dreno_status = DRENO_IDLE;
        dreno_post_wait_active = false;
        dreno_auto_off_us = 0;
        dreno_ready_release_us = 0;
        bomba_on = false;
        swing_on = false;
        exaustao_on = false;
        prewet_active = false;
        prewet_end_us = 0;
        dryrun_active = false;
        dryrun_restart_pending = false;
        dryrun_exit_restore_pending = false;
        dryrun_restore_direction = g_direction;
        dryrun_pending_direction = g_direction;
        dryrun_end_us = 0;
        exaustao_end_us = 0;
        set_motor_running_ex(false, true);

        saved_resume_bomba_on = resume_bomba;
        saved_resume_swing_on = resume_swing;
        saved_resume_exaustao_on = resume_exaustao;
        saved_bomba_on = resume_bomba;

        current_state = STATE_READY;
        ESP_LOGW(TAG, "MI informou fim do dreno.");
        update_leds();
        update_display_logic();
    }
}

void dreno_service(void) {
    int p80 = params[IDX_P80].value;
    int64_t now = esp_timer_get_time();

    if (dreno_status == DRENO_EM_CURSO && p80 == 2 && dreno_auto_off_us > 0 && now >= dreno_auto_off_us) {
        dreno_status = DRENO_IDLE; /* desliga saída no MI */
        dreno_auto_off_us = 0;
        dreno_post_wait_active = true;
        dreno_ready_release_us = now + ((int64_t)params[IDX_P84].value * 60LL * 1000000LL);
        ESP_LOGW(TAG, "Tempo de dreno P83 concluído. Aguardando P84 para voltar ao pronto...");
        update_leds();
        update_display_logic();
    }

    if (dreno_post_wait_active && dreno_ready_release_us > 0 && now >= dreno_ready_release_us) {
        dreno_post_wait_active = false;
        dreno_ready_release_us = 0;
        current_state = STATE_READY;
        system_on = false;
        motor_running = false;
        bomba_on = false;
        swing_on = false;
        exaustao_on = false;
        refresh_run_ready_state_from_output();
        update_leds();
        update_display_logic();
        ESP_LOGW(TAG, "Ciclo de dreno concluído. Estado pronto liberado.");
    }
}

void handle_button_event(button_id_t id, bool long_press) {
    if (!lock_command_dispatch(pdMS_TO_TICKS(200))) {
        return;
    }

    handle_button_event_impl(id, long_press);
    unlock_command_dispatch();
}

esp_err_t ihm_set_target_frequency_remote(int target_hz) {
    if (!lock_command_dispatch(pdMS_TO_TICKS(200))) {
        return ESP_ERR_TIMEOUT;
    }

    target_frequency = clamp_i(target_hz, params[IDX_P20].value, params[IDX_P21].value);
    if (params[IDX_P12].value == 1) {
        saved_frequency = target_frequency;
        nvs_save_saved_frequency();
    }

    update_display_logic();
    update_leds();
    unlock_command_dispatch();
    return ESP_OK;
}

static void handle_button_event_impl(button_id_t id, bool long_press) {
    if (id == BTN_RESET_WIFI) {
        ESP_LOGW(TAG, "Apagando NVS e reiniciando...");
        nvs_flash_erase();
        esp_restart();
        return;
    }

    if ((exaustao_on || exaustao_restart_pending || exaustao_exit_pending) && id != BTN_EXAUSTAO && id != BTN_MAIS && id != BTN_MENOS) {
        ESP_LOGW(TAG, "Comando bloqueado: durante a exaustão, somente EXAUSTAO e ajuste de frequência podem atuar.");
        return;
    }

    if (id == BTN_SET) {
        bool base_set_allowed = (!prewet_active && !dryrun_active &&
                                 dreno_status == DRENO_IDLE && !dreno_post_wait_active &&
                                 !exaustao_on && !exaustao_restart_pending && !exaustao_exit_pending);

        bool state_set_allowed = ((current_state == STATE_READY && !motor_running && output_frequency <= 0.1f) ||
                                  (current_state == STATE_RUN && motor_running) ||
                                  current_state == STATE_MENU_SEL ||
                                  current_state == STATE_MENU_EDIT);

        bool set_allowed = base_set_allowed && state_set_allowed;

        if (!set_allowed) {
            ESP_LOGW(TAG, "SET bloqueado: menu só pode ser acessado em rdy, em funcionamento normal, ou durante a própria edição do menu.");
            return;
        }
        if (long_press) apply_menu_back();
        else apply_menu_enter_or_confirm();
        update_display_logic();
        return;
    }

    if (id == BTN_MAIS) {
        if (dryrun_active) {
            ESP_LOGW(TAG, "Comando bloqueado: durante o tempo de secagem P31, a frequencia nao pode ser alterada.");
            return;
        }
        change_menu_or_frequency(+1);
        update_display_logic();
        return;
    }
    if (id == BTN_MENOS) {
        if (dryrun_active) {
            ESP_LOGW(TAG, "Comando bloqueado: durante o tempo de secagem P31, a frequencia nao pode ser alterada.");
            return;
        }
        change_menu_or_frequency(-1);
        update_display_logic();
        return;
    }

    if (id == BTN_ONOFF) {
        if (long_press && (prewet_active || dryrun_active || dreno_status != DRENO_IDLE || dreno_post_wait_active)) {
            force_finish_all_timed_cycles();
            return;
        }

        if (current_state == STATE_ERROR && current_error_code != E08_COMM) {
            if (params[IDX_P44].value == 0 && fault_clear_pending_ack) {
                clear_error_manual_ack();
            }
            return;
        }

        if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
            ESP_LOGW(TAG, "Comando ONOFF ignorado: ciclo de dreno em andamento.");
            return;
        }

        if (prewet_active) {
            if (long_press) {
                finish_prewet_now();
            } else {
                ESP_LOGW(TAG, "Aguardando fim do tempo de molhamento P30. Use ONOFFL para pular.");
            }
            return;
        }

        if (dryrun_active) {
            if (long_press) {
                finish_dryrun_now(true);
            } else {
                ESP_LOGW(TAG, "Aguardando fim do tempo de desligamento P31. Use ONOFFL para pular.");
            }
            return;
        }

        set_motor_running_ex(!motor_running, long_press);
        dreno_status = DRENO_IDLE;
        dreno_post_wait_active = false;
        dreno_auto_off_us = 0;
        dreno_ready_release_us = 0;
        update_leds();
        return;
    }

    if (prewet_active) {
        ESP_LOGW(TAG, "Comando bloqueado: durante o tempo de molhamento P30, somente ONOFFL pode pular o ciclo.");
        return;
    }

    if (dryrun_active) {
        ESP_LOGW(TAG, "Comando bloqueado: durante o tempo de secagem P31, somente ONOFFL pode pular o ciclo.");
        return;
    }

    if (!system_on && id != BTN_DRENO && id != BTN_EXAUSTAO) {
        ESP_LOGW(TAG, "Comando ignorado: sistema desligado.");
        return;
    }

    if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
        bool manual_dreno_toggle = (id == BTN_DRENO && params[IDX_P80].value == 1 && dreno_status != DRENO_IDLE && !dreno_post_wait_active);
        if (!manual_dreno_toggle) {
            ESP_LOGW(TAG, "Comando bloqueado: dreno ativo.");
            return;
        }
    }

    switch (id) {
        case BTN_CLIMATIZAR:
            if (params[IDX_P82].value == 0 || params[IDX_P85].value == 0) {
                bomba_on = false;
                ESP_LOGW(TAG, "Climatizar indisponível: P82=0 ou P85=0.");
            } else {
                bomba_on = true;
            }
            break;
        case BTN_VENTILAR:
            bomba_on = false;
            break;
        case BTN_SWING:
            if (params[IDX_P81].value == 0) {
                swing_on = false;
                ESP_LOGW(TAG, "Swing desabilitado: P81=0.");
            } else if (!(motor_running || output_frequency > 0.1f) || prewet_active || dryrun_active) {
                ESP_LOGW(TAG, "Swing só pode ser acionado com o motor ligado.");
            } else {
                swing_on = !swing_on;
            }
            break;
        case BTN_EXAUSTAO: {
            int normal_ready_freq = (params[IDX_P12].value == 1)
                ? clamp_i(saved_frequency, params[IDX_P20].value, params[IDX_P21].value)
                : params[IDX_P20].value;
            int held_freq = (output_frequency > 0.1f)
                ? (int)(output_frequency + 0.5f)
                : ((motor_running || system_on) ? target_frequency : normal_ready_freq);
            held_freq = clamp_i(held_freq, params[IDX_P20].value, params[IDX_P21].value);

            if (!exaustao_on && !exaustao_restart_pending && !exaustao_exit_pending) {
                if (params[IDX_P86].value == 0) {
                    ESP_LOGW(TAG, "Exaustão desabilitada por P86=0.");
                    break;
                }

                /* Save a resume snapshot only from NORMAL operation.
                 * If EXAUSTAO is triggered again from READY right after a prior exaustao cycle,
                 * keep the last normal snapshot instead of overwriting it with the exaustao snapshot. */
                if (motor_running || system_on || prewet_active || dryrun_active) {
                    saved_resume_bomba_on = bomba_on;
                    saved_resume_swing_on = swing_on;
                    saved_resume_exaustao_on = false;
                    saved_bomba_on = bomba_on;
                    if (params[IDX_P12].value == 1) {
                        saved_frequency = held_freq;
                        nvs_save_saved_frequency();
                    }
                }
                saved_exaustao_swing_on = swing_on;
                exaustao_saved_frequency = held_freq;

                exaustao_on = true;
                bomba_on = false;
                swing_on = false;
                target_frequency = exaustao_saved_frequency;
                exaustao_pending_direction = (uint8_t)(params[IDX_P51].value ? 0 : 1);

                if (motor_running || output_frequency > 0.1f) {
                    motor_running = false;
                    system_on = true;
                    current_state = STATE_RUN;
                    exaustao_restart_pending = true;
                    exaustao_end_us = 0;
                    pulse_buttons(BTN_BIT_STOP);
                    ESP_LOGW(TAG, "Exaustão iniciada: parando motor para reiniciar em sentido invertido.");
                } else {
                    g_direction = exaustao_pending_direction;
                    motor_running = true;
                    system_on = true;
                    current_state = STATE_RUN;
                    exaustao_restart_pending = false;
                    exaustao_end_us = esp_timer_get_time() + ((int64_t)params[IDX_P86].value * 60LL * 1000000LL);
                    pulse_buttons(BTN_BIT_START);
                    ESP_LOGW(TAG, "Exaustão iniciada: motor ligado em sentido invertido.");
                }
            } else {
                request_exaustao_stop();
            }
            break;
        }
        case BTN_DRENO: {
            int mode = params[IDX_P80].value;
            if (mode == 0) {
                ESP_LOGW(TAG, "Dreno desabilitado por P80=0.");
                return;
            }

            if (mode == 1 && dreno_status != DRENO_IDLE) {
                dreno_status = DRENO_IDLE;
                dreno_post_wait_active = false;
                dreno_auto_off_us = 0;
                dreno_ready_release_us = 0;
                system_on = false;
                motor_running = false;
                current_state = STATE_READY;
                saved_bomba_on = saved_resume_bomba_on;
                pulse_buttons(BTN_BIT_STOP);
                ESP_LOGW(TAG, "Dreno desligado manualmente por BTN_DRENO.");
                break;
            }

            if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
                ESP_LOGW(TAG, "Dreno já está em andamento.");
                return;
            }

            /* Save a resume snapshot only from NORMAL operation.
             * If DRENO is triggered again from READY right after a prior dreno cycle,
             * keep the last normal snapshot instead of overwriting it with the dreno snapshot.
             */
            int normal_ready_freq = (params[IDX_P12].value == 1)
                ? clamp_i(saved_frequency, params[IDX_P20].value, params[IDX_P21].value)
                : params[IDX_P20].value;
            int held_freq = (output_frequency > 0.1f)
                ? (int)(output_frequency + 0.5f)
                : ((motor_running || system_on || prewet_active || dryrun_active) ? target_frequency : normal_ready_freq);
            held_freq = clamp_i(held_freq, params[IDX_P20].value, params[IDX_P21].value);

            if (motor_running || system_on || prewet_active || dryrun_active) {
                saved_resume_bomba_on = bomba_on;
                saved_resume_swing_on = swing_on;
                saved_resume_exaustao_on = exaustao_on;
                saved_bomba_on = bomba_on;
                if (params[IDX_P12].value == 1) {
                    saved_frequency = held_freq;
                    nvs_save_saved_frequency();
                }
            }
            bomba_on = false;
            swing_on = false;
            exaustao_on = false;
            motor_running = false;
            system_on = true;
            current_state = STATE_RUN; /* evita mostrar rdy durante o ciclo */
            pulse_buttons(BTN_BIT_STOP);
            dreno_status = DRENO_EM_CURSO;
            dreno_post_wait_active = false;
            dreno_ready_release_us = 0;

            if (mode == 2) {
                dreno_auto_off_us = esp_timer_get_time() + ((int64_t)params[IDX_P83].value * 60LL * 1000000LL);
                ESP_LOGW(TAG, "Dreno temporizado iniciado por BTN_DRENO. P83=%d min, P84=%d min.", params[IDX_P83].value, params[IDX_P84].value);
            } else {
                dreno_auto_off_us = 0;
                ESP_LOGW(TAG, "Dreno manual iniciado por BTN_DRENO.");
            }
            break;
        }
        default:
            break;
    }

    update_leds();
    update_display_logic();
}

void ihm_app_start(void) {
    if (s_command_dispatch_lock == NULL) {
        s_command_dispatch_lock = xSemaphoreCreateMutex();
        if (s_command_dispatch_lock == NULL) {
            ESP_LOGE(TAG, "Falha ao criar mutex de comandos no boot");
        }
    }

    ihm_io_init();
    nvs_init_and_open();
    nvs_load_all();

    for (int i = 0; i < PARAM_COUNT; i++) {
        if (is_mi_synced_index(i)) {
            params[i].pending_sync = true;
        }
    }

    g_frame_q = xQueueCreate(10, sizeof(frame_t));
    init_rs485_uart();

    current_state = STATE_READY;
    current_error_code = 0;
    system_on = false;
    motor_running = false;
    g_direction = (uint8_t)params[IDX_P51].value;
    bomba_on = (params[IDX_P82].value != 0 && params[IDX_P85].value != 0);
    saved_bomba_on = bomba_on;
    saved_resume_bomba_on = bomba_on;
    saved_resume_swing_on = swing_on;
    saved_resume_exaustao_on = exaustao_on;
    exaustao_restart_pending = false;
    exaustao_exit_pending = false;
    target_frequency = clamp_i(saved_frequency, params[IDX_P20].value, params[IDX_P21].value);
    output_frequency = 0.0f;
    prewet_active = false;
    dryrun_active = false;
    prewet_end_us = 0;
    dryrun_end_us = 0;
    g_telemetry.status_flags = 0;
    update_display_logic();

    const esp_timer_create_args_t timer_args = {
        .callback = &multiplex_timer_callback,
        .name = "mux7seg"
    };
    esp_timer_handle_t timer_handle;
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &timer_handle));
    ESP_ERROR_CHECK(esp_timer_start_periodic(timer_handle, MULTIPLEX_INTERVAL_US));

    xTaskCreate(rs485_rx_task,       "rs485_rx",   4096, NULL, 10, NULL);
    xTaskCreate(ihm_sync_task,       "ihm_sync",   4096, NULL,  8, NULL);
    xTaskCreate(status_watchdog_task,"wd_status",  3072, NULL,  7, NULL);
    xTaskCreate(mi_fault_task,       "mi_fault",   3072, NULL,  6, NULL);
    xTaskCreate(console_task,        "console",    4096, NULL,  5, NULL);
    xTaskCreate(sim_task,            "sim_task",   3072, NULL,  4, NULL);
    xTaskCreate(ihm_button_task,     "buttons",    3072, NULL,  5, NULL);

    esp_err_t comm_err = legacy_comm_start();
    if (comm_err != ESP_OK) {
        ESP_LOGW(TAG, "Camada de comunicacao iniciou com pendencias: %s", esp_err_to_name(comm_err));
    }
}
