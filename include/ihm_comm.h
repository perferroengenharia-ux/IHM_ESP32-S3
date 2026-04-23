#pragma once
#include "ihm_state.h"

uint16_t crc16_ibm(const uint8_t *data, size_t len);
void parser_reset(frame_parser_t *p);
bool parser_feed(frame_parser_t *p, uint8_t byte, frame_t *out_frame);
size_t build_frame(uint8_t addr,uint8_t type,uint8_t seq,const uint8_t *payload,uint8_t len,uint8_t *out,size_t out_sz);
void rs485_set_tx(bool en);
void status_touch(void);
bool rs485_request(uint8_t type,const uint8_t *payload,uint8_t len,frame_t *reply,uint32_t timeout_ms);
bool sync_params_to_mi(bool force_all);
void request_mi_factory_reset(void);
void init_rs485_uart(void);
void rs485_rx_task(void *arg);
void sim_task(void *arg);
void ihm_sync_task(void *arg);
void status_watchdog_task(void *arg);
void mi_fault_task(void *arg);
