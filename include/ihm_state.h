
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/portmacro.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "ihm_pins.h"
#include "ihm_types.h"
extern const char *TAG;
extern parameter_t params[PARAM_COUNT];
extern portMUX_TYPE meas_mux,status_mux;
extern QueueHandle_t g_frame_q;
extern frame_parser_t g_parser;
extern system_state_t current_state;
extern dreno_state_t dreno_status;
extern bool dreno_post_wait_active;
extern int64_t dreno_auto_off_us,dreno_ready_release_us;
extern bool system_on,motor_running,is_locked,bomba_on,swing_on,exaustao_on,saved_bomba_on,saved_resume_bomba_on,saved_resume_swing_on,saved_resume_exaustao_on,saved_exaustao_swing_on,exaustao_restart_pending,exaustao_exit_pending,exaustao_restore_bomba_on,exaustao_restore_swing_on,wifi_lost,water_shortage,g_show_logs,sim_ws,sim_wl,prewet_active,dryrun_active,dryrun_restart_pending,dryrun_exit_restore_pending,saved_error_bomba_on,saved_error_swing_on,saved_error_exaustao_on,saved_error_system_on,fault_clear_pending_ack,motor_was_running_before_error,blink_visible,dp_blink_visible;
extern int exaustao_saved_frequency,saved_target_before_stop,current_param_idx,current_error_code,temp_edit_value,saved_frequency,target_frequency,target_before_error,err_view_offset;
extern float output_frequency;
extern int64_t exaustao_end_us,prewet_end_us,dryrun_end_us,g_button_pulse_until_us;
#define ERR_HIST_SIZE 5
extern uint8_t exaustao_pending_direction,dryrun_restore_direction,dryrun_pending_direction,display_buffer[3],err_hist[ERR_HIST_SIZE],err_head,err_count,g_button_pulse_mask,g_direction;
extern nvs_handle_t g_nvs;
extern const char *NVS_NS;
extern mi_telemetry_t g_telemetry;
extern volatile int64_t last_status_rx_us;
extern volatile uint32_t status_rx_packets;
extern volatile bool comm_good_recent;

#ifndef MI_STATUS_WATER_SHORTAGE
#define MI_STATUS_WATER_SHORTAGE (1u << 0)
#endif
