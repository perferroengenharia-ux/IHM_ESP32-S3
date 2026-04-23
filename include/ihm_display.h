#pragma once
#include "ihm_state.h"

uint8_t get_char_pattern(char c);
void update_leds(void);
void refresh_run_ready_state_from_output(void);
void update_display_logic(void);
void multiplex_timer_callback(void *arg);
