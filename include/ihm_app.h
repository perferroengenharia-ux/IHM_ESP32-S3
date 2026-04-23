#pragma once
#include "ihm_state.h"

void normalize_local_modes_by_params(void);
void pulse_buttons(uint8_t bits);
uint8_t consume_button_mask_for_tx(void);
void maybe_clear_button_pulse_after_tx(void);
uint8_t get_aux_flags(void);
int telemetry_current_ma_to_display_a(uint16_t ma);
bool telemetry_overload_trip(uint16_t ma);
void enter_error(int code);
void clear_error_manual_ack(void);
void clear_error_auto(void);
void apply_menu_back(void);
void apply_menu_enter_or_confirm(void);
void change_menu_or_frequency(int delta);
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
void handle_button_event(button_id_t id,bool long_press);
esp_err_t ihm_set_target_frequency_remote(int target_hz);
void ihm_app_start(void);
