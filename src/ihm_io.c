#include "ihm_state.h"
#include "ihm_params.h"
#include "ihm_display.h"
#include "ihm_comm.h"
#include "ihm_app.h"
#include "ihm_io.h"


#define BUTTON_SCAN_MS 20
#define BUTTON_LONGPRESS_MS 700

typedef struct { bool pressed_last; bool long_sent; uint32_t stable_ms; uint32_t press_ms; } button_runtime_t;
static button_runtime_t s_btn[10];

void ihm_io_init(void);
void ihm_button_task(void *arg);
void print_help(void);
void process_console_command(char *line);
void console_task(void *arg);

void ihm_io_init(void) {
    uint64_t display_mask = (1ULL << SEG_DP);
    for (int i = 0; i < 7; i++) display_mask |= (1ULL << segment_pins[i]);
    for (int i = 0; i < TOTAL_DIGITS; i++) display_mask |= (1ULL << digit_pins[i]);
    gpio_config_t io_display = {.mode=GPIO_MODE_OUTPUT,.pin_bit_mask=display_mask,.pull_down_en=GPIO_PULLDOWN_DISABLE,.pull_up_en=GPIO_PULLUP_DISABLE,.intr_type=GPIO_INTR_DISABLE};
    ESP_ERROR_CHECK(gpio_config(&io_display));
    uint64_t leds_mask = 0;
    for (int i = 0; i < 5; i++) leds_mask |= (1ULL << led_pins[i]);
    gpio_config_t io_leds = {.mode=GPIO_MODE_OUTPUT,.pin_bit_mask=leds_mask,.pull_down_en=GPIO_PULLDOWN_DISABLE,.pull_up_en=GPIO_PULLUP_DISABLE,.intr_type=GPIO_INTR_DISABLE};
    ESP_ERROR_CHECK(gpio_config(&io_leds));
    uint64_t btn_mask = 0;
    for (int i = 0; i < 10; i++) btn_mask |= (1ULL << button_pins[i]);
    gpio_config_t io_btn = {.mode=GPIO_MODE_INPUT,.pin_bit_mask=btn_mask,.pull_down_en=GPIO_PULLDOWN_DISABLE,.pull_up_en=GPIO_PULLUP_ENABLE,.intr_type=GPIO_INTR_DISABLE};
    ESP_ERROR_CHECK(gpio_config(&io_btn));
    update_leds();
}

void ihm_button_task(void *arg) {
    (void)arg;
    while (1) {
        for (int i = 0; i < 10; i++) {
            bool pressed = (gpio_get_level(button_pins[i]) == 0);
            button_runtime_t *b = &s_btn[i];
            if (pressed) {
                b->press_ms += BUTTON_SCAN_MS;
                if (!b->long_sent && b->press_ms >= BUTTON_LONGPRESS_MS) {
                    b->long_sent = true;
                    handle_button_event((button_id_t)i, true);
                }
            } else {
                if (b->press_ms >= 40 && !b->long_sent) {
                    handle_button_event((button_id_t)i, false);
                }
                b->press_ms = 0;
                b->long_sent = false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_SCAN_MS));
    }
}
void print_help(void) {
    printf("\n=== COMANDOS IHM ===\n");
    printf("ONOFF           -> liga/desliga motor\n");
    printf("ONOFFL          -> longo pressionamento do ONOFF (pula tempos)\n");
    printf("MAIS / MENOS    -> ajuste de frequência ou navegação no menu\n");
    printf("SET             -> entra/edita/confirma menu\n");
    printf("SETL            -> longo pressionamento do SET (voltar/sair)\n");
    printf("CLIMA           -> climatizar\n");
    printf("VENT            -> ventilar\n");
    printf("SWING           -> toggle swing\n");
    printf("EXAUSTAO        -> toggle exaustão\n");
    printf("DRENO           -> aciona dreno conforme P80\n");
    printf("MON / SIL       -> logs on/off\n");
    printf("SIMWL1/0        -> simula perda Wi-Fi\n");
    printf("RESETWIFI       -> apaga NVS e reinicia\n");
    printf("HELP            -> mostra ajuda\n");
}

void process_console_command(char *cmd) {
    trim_spaces(cmd);
    if (!cmd || *cmd == '\0') return;

    if (strcasecmp(cmd, "HELP") == 0) {
        print_help();
        return;
    }
    if (strcasecmp(cmd, "MON") == 0) {
        g_show_logs = true;
        printf("\n[LOGS ON]\n");
        return;
    }
    if (strcasecmp(cmd, "SIL") == 0) {
        g_show_logs = false;
        printf("\n[LOGS OFF]\n");
        return;
    }
    if (strcasecmp(cmd, "SIMWL1") == 0) { sim_wl = true;  wifi_lost = true; update_display_logic(); return; }
    if (strcasecmp(cmd, "SIMWL0") == 0) { sim_wl = false; wifi_lost = false; update_display_logic(); return; }

    if (strcasecmp(cmd, "ONOFFL") == 0) {
        handle_button_event(BTN_ONOFF, true);
        return;
    }
    if (strcasecmp(cmd, "ONOFF") == 0 || strcasecmp(cmd, "POWER") == 0) {
        handle_button_event(BTN_ONOFF, false);
        return;
    }
    if (strcasecmp(cmd, "MAIS") == 0 || strcmp(cmd, "+") == 0) {
        handle_button_event(BTN_MAIS, false);
        return;
    }
    if (strcasecmp(cmd, "MENOS") == 0 || strcmp(cmd, "-") == 0) {
        handle_button_event(BTN_MENOS, false);
        return;
    }
    if (strcasecmp(cmd, "SET") == 0) {
        handle_button_event(BTN_SET, false);
        return;
    }
    if (strcasecmp(cmd, "SETL") == 0 || strcasecmp(cmd, "M") == 0) {
        handle_button_event(BTN_SET, true);
        return;
    }
    if (strcasecmp(cmd, "CLIMA") == 0 || strcasecmp(cmd, "CLIMATIZAR") == 0) {
        handle_button_event(BTN_CLIMATIZAR, false);
        return;
    }
    if (strcasecmp(cmd, "VENT") == 0 || strcasecmp(cmd, "VENTILAR") == 0) {
        handle_button_event(BTN_VENTILAR, false);
        return;
    }
    if (strcasecmp(cmd, "SWING") == 0) {
        handle_button_event(BTN_SWING, false);
        return;
    }
    if (strcasecmp(cmd, "EXAUSTAO") == 0 || strcasecmp(cmd, "EX") == 0) {
        handle_button_event(BTN_EXAUSTAO, false);
        return;
    }
    if (strcasecmp(cmd, "DRENO") == 0) {
        handle_button_event(BTN_DRENO, false);
        return;
    }
    if (strcasecmp(cmd, "RESETWIFI") == 0) {
        handle_button_event(BTN_RESET_WIFI, false);
        return;
    }

    printf("\n[CMD] desconhecido: %s\n", cmd);
}

void console_task(void *arg) {
    (void)arg;
    char line[CONSOLE_BUF_SZ];
    int rx_pos = 0;
    setvbuf(stdin, NULL, _IONBF, 0);

    print_help();

    while (1) {
        int c = fgetc(stdin);
        if (c != EOF) {
            if (c != '\r') {
                putchar(c);
                fflush(stdout);
            }

            if (c == '\n' || c == '\r') {
                if (rx_pos > 0) {
                    line[rx_pos] = '\0';
                    process_console_command(line);
                    rx_pos = 0;
                }
            } else if ((c == 0x08 || c == 0x7F)) {
                if (rx_pos > 0) rx_pos--;
            } else if (rx_pos < (int)sizeof(line) - 1) {
                line[rx_pos++] = (char)c;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

