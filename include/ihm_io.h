#pragma once
#include "ihm_state.h"
#include "ihm_app.h"

void ihm_io_init(void);
void ihm_button_task(void *arg);
void print_help(void);
void process_console_command(char *line);
void console_task(void *arg);
