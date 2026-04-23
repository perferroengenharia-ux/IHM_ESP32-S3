
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "driver/gpio.h"
#include "ihm_pins.h"
typedef enum { BTN_MAIS=0,BTN_MENOS,BTN_CLIMATIZAR,BTN_VENTILAR,BTN_DRENO,BTN_SWING,BTN_EXAUSTAO,BTN_ONOFF,BTN_SET,BTN_RESET_WIFI } button_id_t;
typedef enum { DRENO_IDLE=0,DRENO_AGUARDANDO_LED,DRENO_EM_CURSO } dreno_state_t;
typedef enum { STATE_READY=0,STATE_RUN,STATE_MENU_SEL,STATE_MENU_EDIT,STATE_ERROR } system_state_t;
typedef struct { int id,value,def_val,min_val,max_val; bool read_only,pending_sync; } parameter_t;
typedef struct { uint8_t addr,type,seq,len; uint8_t payload[MAX_PAYLOAD]; } frame_t;
typedef enum { PS_WAIT_SOF=0,PS_HDR_ADDR,PS_HDR_TYPE,PS_HDR_SEQ,PS_HDR_LEN,PS_PAYLOAD,PS_CRC_L,PS_CRC_H } parse_state_t;
typedef struct { parse_state_t st; bool esc_next; uint8_t addr,type,seq,len; uint8_t payload[MAX_PAYLOAD]; uint8_t pay_i,crc_l,crc_h; } frame_parser_t;
typedef struct { uint16_t current_freq_centi_hz,v_bus,i_out,v_out; uint8_t temp_igbt,status_flags; } mi_telemetry_t;
enum { IDX_P00=0,IDX_P01,IDX_P02,IDX_P03,IDX_P04,IDX_P05,IDX_P06,IDX_P10,IDX_P11,IDX_P12,IDX_P20,IDX_P21,IDX_P30,IDX_P31,IDX_P32,IDX_P33,IDX_P35,IDX_P42,IDX_P43,IDX_P44,IDX_P45,IDX_P51,IDX_P80,IDX_P81,IDX_P82,IDX_P83,IDX_P84,IDX_P85,IDX_P86,IDX_P90,IDX_P91,PARAM_COUNT };
