#include "ihm_state.h"

const char *TAG="IHM_AXON";
parameter_t params[PARAM_COUNT]={
    { 0,0,0,0,999,false,false},{1,0,0,0,90,true,false},{2,310,310,0,410,true,false},{3,0,0,0,20,true,false},{4,0,0,0,410,true,false},{5,45,45,0,100,true,false},{6,0,0,0,99,true,false},
    {10,10,10,5,60,false,false},{11,10,10,5,60,false,false},{12,0,0,0,1,false,false},{20,1,1,1,24,false,false},{21,60,60,23,90,false,false},{30,10,10,0,240,false,false},{31,5,5,0,240,false,false},{32,30,30,0,90,false,false},{33,0,0,0,1,false,false},{35,0,0,0,9,false,false},{42,5,5,5,15,false,false},{43,5,5,1,9,false,false},{44,0,0,0,1,false,false},{45,180,180,100,200,false,false},{51,0,0,0,1,false,false},{80,0,0,0,2,false,false},{81,0,0,0,1,false,false},{82,1,1,0,2,false,false},{83,10,10,1,240,false,false},{84,5,5,1,240,false,false},{85,1,1,0,2,false,false},{86,0,0,0,240,false,false},{90,0,0,0,100,true,false},{91,5,5,0,40,false,false}};
portMUX_TYPE meas_mux=portMUX_INITIALIZER_UNLOCKED,status_mux=portMUX_INITIALIZER_UNLOCKED;
QueueHandle_t g_frame_q=NULL; frame_parser_t g_parser; system_state_t current_state=STATE_READY; dreno_state_t dreno_status=DRENO_IDLE; bool dreno_post_wait_active=false; int64_t dreno_auto_off_us=0,dreno_ready_release_us=0;
bool system_on=false,motor_running=false,is_locked=true,bomba_on=false,swing_on=false,exaustao_on=false,saved_bomba_on=false,saved_resume_bomba_on=false,saved_resume_swing_on=false,saved_resume_exaustao_on=false,saved_exaustao_swing_on=false,exaustao_restart_pending=false,exaustao_exit_pending=false,exaustao_restore_bomba_on=false,exaustao_restore_swing_on=false,wifi_lost=false,water_shortage=false,g_show_logs=false,sim_ws=false,sim_wl=false,prewet_active=false,dryrun_active=false,dryrun_restart_pending=false,dryrun_exit_restore_pending=false,saved_error_bomba_on=false,saved_error_swing_on=false,saved_error_exaustao_on=false,saved_error_system_on=false,fault_clear_pending_ack=false,motor_was_running_before_error=false,blink_visible=true,dp_blink_visible=true;
int exaustao_saved_frequency=0,saved_target_before_stop=0,current_param_idx=IDX_P00,current_error_code=0,temp_edit_value=0,saved_frequency=1,target_frequency=1,target_before_error=0,err_view_offset=0;
float output_frequency=0.0f;
int64_t exaustao_end_us=0,prewet_end_us=0,dryrun_end_us=0,g_button_pulse_until_us=0;
uint8_t exaustao_pending_direction=0,dryrun_restore_direction=0,dryrun_pending_direction=0,display_buffer[3]={0,0,0},err_hist[ERR_HIST_SIZE]={0},err_head=0,err_count=0,g_button_pulse_mask=0,g_direction=0;
nvs_handle_t g_nvs=0; const char *NVS_NS="ihm"; mi_telemetry_t g_telemetry={0}; volatile int64_t last_status_rx_us=0; volatile uint32_t status_rx_packets=0; volatile bool comm_good_recent=false;
