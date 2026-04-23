#pragma once
#include "ihm_state.h"

int clamp_i(int v,int lo,int hi);
bool is_mi_synced_index(int idx);
void mark_param_pending_if_synced_to_mi(int idx);
uint8_t err_hist_get_by_offset(int off);
void trim_spaces(char *s);
void enforce_param_coherence(void);
void nvs_save_param_by_index(int idx);
void nvs_save_saved_frequency(void);
void nvs_save_lock(void);
void nvs_save_error_history(void);
void nvs_init_and_open(void);
void nvs_load_all(void);
void error_history_push(uint8_t code);
