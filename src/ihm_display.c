#include "ihm_state.h"
#include "ihm_params.h"
#include "ihm_display.h"
#include "ihm_comm.h"
#include "ihm_app.h"
#include "ihm_io.h"

uint8_t get_char_pattern(char c);
void update_leds(void);
void refresh_run_ready_state_from_output(void);
void update_display_logic(void);
void multiplex_timer_callback(void *arg);

uint8_t get_char_pattern(char c) {
    switch (toupper((unsigned char)c)) {
        case '0': return 0b00111111;
        case '1': return 0b00000110;
        case '2': return 0b01011011;
        case '3': return 0b01001111;
        case '4': return 0b01100110;
        case '5': return 0b01101101;
        case '6': return 0b01111101;
        case '7': return 0b00000111;
        case '8': return 0b01111111;
        case '9': return 0b01101111;
        case 'P': return 0b01110011;
        case 'E': return 0b01111001;
        case 'R': return 0b01010000;
        case 'D': return 0b01011110;
        case 'Y': return 0b01101110;
        case 'O': return 0b00111111;
        case 'F': return 0b01110001;
        case 'L': return 0b00111000;
        case 'I': return 0b00000110;
        case 'S': return 0b01101101;
        case 'C': return 0b00111001;
        case 'N': return 0b01010100;
        case ' ': return 0b00000000;
        default:  return 0b00000000;
    }
}

void update_leds(void) {
    normalize_local_modes_by_params();

    if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
        gpio_set_level(LED_SWING_PIN,    LED_ACTIVE_OFF);
        gpio_set_level(LED_DRENO_PIN,    LED_ACTIVE_ON);
        gpio_set_level(LED_CLIMA_PIN,    LED_ACTIVE_OFF);
        gpio_set_level(LED_VENT_PIN,     LED_ACTIVE_OFF);
        gpio_set_level(LED_EXAUSTAO_PIN, LED_ACTIVE_OFF);
        return;
    }

    if (!system_on) {
        for (int i = 0; i < 5; i++) {
            gpio_set_level(led_pins[i], LED_ACTIVE_OFF);
        }
        return;
    }

    bool motor_active_ui = (motor_running || output_frequency > 0.1f) && !prewet_active && !dryrun_active;
    gpio_set_level(LED_SWING_PIN,    (swing_on && motor_active_ui) ? LED_ACTIVE_ON : LED_ACTIVE_OFF);
    gpio_set_level(LED_DRENO_PIN,    LED_ACTIVE_OFF);
    gpio_set_level(LED_CLIMA_PIN,    (bomba_on && !exaustao_on) ? LED_ACTIVE_ON : LED_ACTIVE_OFF);
    gpio_set_level(LED_VENT_PIN,     (!bomba_on && !exaustao_on) ? LED_ACTIVE_ON : LED_ACTIVE_OFF);
    gpio_set_level(LED_EXAUSTAO_PIN, exaustao_on ? LED_ACTIVE_ON : LED_ACTIVE_OFF);
}

void refresh_run_ready_state_from_output(void) {
    if (current_state == STATE_ERROR || current_state == STATE_MENU_SEL || current_state == STATE_MENU_EDIT) {
        return;
    }

    if (dreno_status != DRENO_IDLE || dreno_post_wait_active || prewet_active || dryrun_active) {
        return;
    }

    if (motor_running || output_frequency > 0.1f) {
        current_state = STATE_RUN;
    } else {
        current_state = STATE_READY;
    }
}

void update_display_logic(void) {
    int val = 0;

    if (current_state != STATE_ERROR && current_state != STATE_MENU_SEL && current_state != STATE_MENU_EDIT) {
        if (prewet_active) {
            display_buffer[0] = get_char_pattern('L');
            display_buffer[1] = get_char_pattern('I');
            display_buffer[2] = get_char_pattern('P');
            return;
        }
        if (dryrun_active) {
            display_buffer[0] = get_char_pattern('S');
            display_buffer[1] = get_char_pattern('E');
            display_buffer[2] = get_char_pattern('C');
            return;
        }
        if (dreno_status != DRENO_IDLE || dreno_post_wait_active) {
            display_buffer[0] = get_char_pattern('D');
            display_buffer[1] = get_char_pattern('R');
            display_buffer[2] = get_char_pattern('N');
            return;
        }
    }

    switch (current_state) {
        case STATE_READY:
            display_buffer[0] = get_char_pattern('R');
            display_buffer[1] = get_char_pattern('D');
            display_buffer[2] = get_char_pattern('Y');
            return;

        case STATE_RUN:
            val = (int)output_frequency;
            break;

        case STATE_MENU_SEL:
            display_buffer[0] = get_char_pattern('P');
            display_buffer[1] = get_char_pattern((params[current_param_idx].id / 10) % 10 + '0');
            display_buffer[2] = get_char_pattern(params[current_param_idx].id % 10 + '0');
            return;

        case STATE_MENU_EDIT: {
            int p_id = params[current_param_idx].id;
            if (p_id == 6) {
                int e = (int)err_hist_get_by_offset(err_view_offset);
                display_buffer[0] = get_char_pattern('E');
                display_buffer[1] = get_char_pattern((e / 10) % 10 + '0');
                display_buffer[2] = get_char_pattern(e % 10 + '0');
                return;
            }
            val = temp_edit_value;
        } break;

        case STATE_ERROR:
            display_buffer[0] = get_char_pattern('E');
            display_buffer[1] = get_char_pattern((current_error_code / 10) % 10 + '0');
            display_buffer[2] = get_char_pattern(current_error_code % 10 + '0');
            return;
    }

    display_buffer[0] = (val >= 100) ? get_char_pattern((val / 100) % 10 + '0') : get_char_pattern(' ');
    display_buffer[1] = (val >= 10)  ? get_char_pattern((val / 10) % 10 + '0') : get_char_pattern(' ');
    display_buffer[2] = get_char_pattern(val % 10 + '0');

    if (val == 0) {
        display_buffer[0] = get_char_pattern(' ');
        display_buffer[1] = get_char_pattern(' ');
        display_buffer[2] = get_char_pattern('0');
    }
}

void multiplex_timer_callback(void *arg) {
    (void)arg;
    static int current_pos = 0;
    static uint32_t blink_ticks = 0;
    static uint32_t dp_ticks = 0;

    blink_ticks++;
    if (blink_ticks >= (BLINK_INTERVAL_MS * 1000 / MULTIPLEX_INTERVAL_US)) {
        blink_visible = !blink_visible;
        blink_ticks = 0;
    }

    dp_ticks++;
    if (dp_ticks >= (250000 / MULTIPLEX_INTERVAL_US)) {
        dp_blink_visible = !dp_blink_visible;
        dp_ticks = 0;
    }

    for (int i = 0; i < TOTAL_DIGITS; i++) {
        gpio_set_level(digit_pins[i], 0);
    }

    bool should_hide = false;
    if (current_state == STATE_ERROR && !blink_visible) {
        should_hide = true;
    }

    if (current_state == STATE_MENU_EDIT && !blink_visible) {
        int p_id = params[current_param_idx].id;
        bool motor_active = (motor_running || output_frequency > 0.1f);
        bool can_actually_edit = true;

        if (p_id == 6 || params[current_param_idx].read_only) {
            can_actually_edit = false;
        } else if (is_locked && p_id != 0) {
            can_actually_edit = false;
        } else if (motor_active &&
                   (p_id == 10 || p_id == 11 || p_id == 20 || p_id == 21 ||
                    p_id == 32 || p_id == 35 || p_id == 42 || p_id == 43 ||
                    p_id == 45 || p_id == 51)) {
            can_actually_edit = false;
        }

        if (can_actually_edit) {
            should_hide = true;
        }
    }

    if (!should_hide) {
        uint8_t pattern = display_buffer[current_pos];
        for (int i = 0; i < 7; i++) {
            gpio_set_level(segment_pins[i], (pattern >> i) & 0x01);
        }

        bool dp_state =
            (current_pos == 0 && water_shortage && dp_blink_visible) ||
            (current_pos == 2 && wifi_lost      && dp_blink_visible);
        gpio_set_level(SEG_DP, dp_state ? 1 : 0);

        gpio_set_level(digit_pins[current_pos], 1);
    }

    current_pos = (current_pos + 1) % TOTAL_DIGITS;
}

