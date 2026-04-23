
#pragma once
#include "driver/gpio.h"
#include "driver/uart.h"
/* ESP32-S3 pinout avoiding GPIO0/3/45/46 (strapping), GPIO26..32 (flash/PSRAM), GPIO19/20 (USB-JTAG). */
#define SEG_A GPIO_NUM_7
#define SEG_B GPIO_NUM_15
#define SEG_C GPIO_NUM_16
#define SEG_D GPIO_NUM_17
#define SEG_E GPIO_NUM_18
#define SEG_F GPIO_NUM_8
#define SEG_G GPIO_NUM_19
#define SEG_DP GPIO_NUM_20
#define DIGIT_1 GPIO_NUM_4
#define DIGIT_2 GPIO_NUM_5
#define DIGIT_3 GPIO_NUM_6
#define RS485_UART UART_NUM_1
#define RS485_TX_PIN GPIO_NUM_37
#define RS485_RX_PIN GPIO_NUM_36
#define RS485_EN_PIN GPIO_NUM_38
#define RS485_BAUD 115200
#define LED_ACTIVE_ON 0
#define LED_ACTIVE_OFF 1
#define LED_SWING_PIN GPIO_NUM_39
#define LED_DRENO_PIN GPIO_NUM_40
#define LED_CLIMA_PIN GPIO_NUM_41
#define LED_VENT_PIN GPIO_NUM_42
#define LED_EXAUSTAO_PIN GPIO_NUM_2
#define BTN_MAIS_PIN GPIO_NUM_10
#define BTN_MENOS_PIN GPIO_NUM_11
#define BTN_CLIMA_PIN GPIO_NUM_14
#define BTN_VENT_PIN GPIO_NUM_47
#define BTN_DRENO_PIN GPIO_NUM_13
#define BTN_SWING_PIN GPIO_NUM_12
#define BTN_EXAUSTAO_PIN GPIO_NUM_21
#define BTN_ONOFF_PIN GPIO_NUM_35
#define BTN_SET_PIN GPIO_NUM_9
#define BTN_RESETWIFI_PIN GPIO_NUM_48
#define TOTAL_DIGITS 3
#define MULTIPLEX_INTERVAL_US 4000
#define BLINK_INTERVAL_MS 400
#define BUTTON_PULSE_MS 250
#define CONSOLE_BUF_SZ 128
#define HEARTBEAT_EXPECT_MS 500
#define STATUS_TIMEOUT_MS 3000
#define COMM_FAULT_HOLD_MS 3000
#define WD_CHECK_MS 100
#define COMM_STABLE_CLEAR_MS 600
#define COMM_STARTUP_GRACE_MS 4000
#define FAULT_HOLD_MS 200
#define FAULT_CLEAR_HOLD_MS 600
#define DC_OV_THRESHOLD 410
#define DC_UV_THRESHOLD 180
#define IGBT_OT_THRESHOLD 90
#define MAX_PAYLOAD 128
#define MAX_FRAME_RAW (1 + 4 + MAX_PAYLOAD + 2)
#define MAX_FRAME_ESC (MAX_FRAME_RAW * 2)
#define SOF 0x7E
#define ESC 0x7D
#define ESC_XOR 0x20
#define ADDR_STM32 0x01
#define TYPE_READ_STATUS 0x04
#define TYPE_WRITE_PARAM 0x05
#define BTN_BIT_START (1u << 0)
#define BTN_BIT_STOP (1u << 1)
#define BTN_BIT_UP (1u << 2)
#define BTN_BIT_DOWN (1u << 3)
#define AUX_BIT_BOMBA (1u << 0)
#define AUX_BIT_SWING (1u << 1)
#define AUX_BIT_EXAUSTAO (1u << 2)
#define AUX_BIT_DRENO (1u << 3)
#define AUX_BIT_SYSTEM_ON (1u << 4)
#define E02_DC_OV 2
#define E03_DC_UV 3
#define E04_IGBT_OT 4
#define E05_OVL 5
#define E07_LINE_UV 7
#define E08_COMM 8
extern const gpio_num_t segment_pins[7];
extern const gpio_num_t digit_pins[TOTAL_DIGITS];
extern const gpio_num_t led_pins[5];
extern const gpio_num_t button_pins[10];
