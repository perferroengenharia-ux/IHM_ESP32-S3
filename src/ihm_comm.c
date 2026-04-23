#include "ihm_state.h"
#include "ihm_params.h"
#include "ihm_display.h"
#include "ihm_comm.h"
#include "ihm_app.h"
#include "ihm_io.h"
#include "legacy_comm.h"

static void refresh_wifi_lost_indicator(void) {
    wifi_lost = sim_wl || legacy_comm_should_signal_wifi_lost();
}

uint16_t crc16_ibm(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 1) crc = (crc >> 1) ^ 0xA001;
            else crc >>= 1;
        }
    }
    return crc;
}

void parser_reset(frame_parser_t *p) {
    p->st = PS_WAIT_SOF;
    p->esc_next = false;
    p->pay_i = 0;
}

bool parser_feed(frame_parser_t *p, uint8_t byte, frame_t *out_frame) {
    if (byte == SOF) {
        parser_reset(p);
        p->st = PS_HDR_ADDR;
        return false;
    }
    if (p->st == PS_WAIT_SOF) {
        return false;
    }
    if (p->esc_next) {
        byte ^= ESC_XOR;
        p->esc_next = false;
    } else if (byte == ESC) {
        p->esc_next = true;
        return false;
    }

    switch (p->st) {
        case PS_HDR_ADDR:
            p->addr = byte;
            p->st = PS_HDR_TYPE;
            break;
        case PS_HDR_TYPE:
            p->type = byte;
            p->st = PS_HDR_SEQ;
            break;
        case PS_HDR_SEQ:
            p->seq = byte;
            p->st = PS_HDR_LEN;
            break;
        case PS_HDR_LEN:
            if (byte > MAX_PAYLOAD) {
                parser_reset(p);
                return false;
            }
            p->len = byte;
            p->st = (p->len == 0) ? PS_CRC_L : PS_PAYLOAD;
            break;
        case PS_PAYLOAD:
            p->payload[p->pay_i++] = byte;
            if (p->pay_i >= p->len) {
                p->st = PS_CRC_L;
            }
            break;
        case PS_CRC_L:
            p->crc_l = byte;
            p->st = PS_CRC_H;
            break;
        case PS_CRC_H: {
            p->crc_h = byte;
            uint8_t tmp[4 + MAX_PAYLOAD];
            tmp[0] = p->addr;
            tmp[1] = p->type;
            tmp[2] = p->seq;
            tmp[3] = p->len;
            if (p->len) memcpy(&tmp[4], p->payload, p->len);
            uint16_t calc = crc16_ibm(tmp, 4 + p->len);
            uint16_t recv = (uint16_t)p->crc_l | ((uint16_t)p->crc_h << 8);
            if (calc == recv) {
                out_frame->addr = p->addr;
                out_frame->type = p->type;
                out_frame->seq = p->seq;
                out_frame->len = p->len;
                if (p->len) memcpy(out_frame->payload, p->payload, p->len);
                parser_reset(p);
                return true;
            }
            parser_reset(p);
        } break;
        default:
            parser_reset(p);
            break;
    }

    return false;
}

size_t build_frame(uint8_t addr, uint8_t type, uint8_t seq,
                          const uint8_t *payload, uint8_t len,
                          uint8_t *out_esc, size_t out_max) {
    uint8_t raw[MAX_FRAME_RAW];
    size_t r_idx = 0;

    (void)out_max;
    raw[r_idx++] = SOF;
    raw[r_idx++] = addr;
    raw[r_idx++] = type;
    raw[r_idx++] = seq;
    raw[r_idx++] = len;
    if (len && payload) {
        memcpy(&raw[r_idx], payload, len);
        r_idx += len;
    }

    uint16_t crc = crc16_ibm(&raw[1], r_idx - 1);
    raw[r_idx++] = (uint8_t)(crc & 0xFF);
    raw[r_idx++] = (uint8_t)((crc >> 8) & 0xFF);

    size_t e_idx = 0;
    out_esc[e_idx++] = SOF;
    for (size_t i = 1; i < r_idx; i++) {
        if (raw[i] == SOF || raw[i] == ESC) {
            out_esc[e_idx++] = ESC;
            out_esc[e_idx++] = raw[i] ^ ESC_XOR;
        } else {
            out_esc[e_idx++] = raw[i];
        }
    }

    return e_idx;
}

void rs485_set_tx(bool en) {
    gpio_set_level(RS485_EN_PIN, en ? 1 : 0);
}

void status_touch(void) {
    portENTER_CRITICAL(&status_mux);
    last_status_rx_us = esp_timer_get_time();
    status_rx_packets++;
    comm_good_recent = true;
    portEXIT_CRITICAL(&status_mux);
}

bool rs485_request(uint8_t type, const uint8_t *payload, uint8_t len,
                          frame_t *reply, uint32_t timeout_ms) {
    static uint8_t seq = 0;
    seq++;

    uint8_t txbuf[MAX_FRAME_ESC];
    size_t txlen = build_frame(ADDR_STM32, type, seq, payload, len, txbuf, sizeof(txbuf));

    frame_t dump;
    while (xQueueReceive(g_frame_q, &dump, 0) == pdTRUE) {
        /* flush */
    }

    rs485_set_tx(true);
    esp_rom_delay_us(50);
    uart_write_bytes(RS485_UART, (const char *)txbuf, txlen);
    uart_wait_tx_done(RS485_UART, pdMS_TO_TICKS(100));
    rs485_set_tx(false);

    frame_t fr;
    if (xQueueReceive(g_frame_q, &fr, pdMS_TO_TICKS(timeout_ms)) == pdTRUE) {
        if (fr.seq == seq) {
            if (reply) *reply = fr;
            return true;
        }
    }

    return false;
}

bool sync_params_to_mi(bool force_all) {
    uint8_t tx_payload[3];
    frame_t rep;

    for (int i = 0; i < PARAM_COUNT; i++) {
        if (!is_mi_synced_index(i)) continue;
        if (!(force_all || params[i].pending_sync)) continue;

        tx_payload[0] = (uint8_t)params[i].id;
        tx_payload[1] = (uint8_t)((uint16_t)params[i].value >> 8);
        tx_payload[2] = (uint8_t)((uint16_t)params[i].value & 0xFF);

        if (!rs485_request(TYPE_WRITE_PARAM, tx_payload, 3, &rep, 200)) {
            return false;
        }

        params[i].pending_sync = false;
        ESP_LOGI(TAG, "Sync MI: P%02d=%d", params[i].id, params[i].value);
    }

    return true;
}

void request_mi_factory_reset(void) {
    uint8_t tx_payload[3];
    frame_t rep;
    tx_payload[0] = 0u;
    tx_payload[1] = 0u;
    tx_payload[2] = 101u;

    if (!rs485_request(TYPE_WRITE_PARAM, tx_payload, 3, &rep, 200)) {
        ESP_LOGW(TAG, "MI factory reset command failed.");
    } else {
        ESP_LOGI(TAG, "MI factory reset command sent.");
    }
}

void init_rs485_uart(void) {
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << RS485_EN_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    rs485_set_tx(false);

    uart_config_t cfg = {
        .baud_rate = RS485_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_EVEN,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT
    };

    ESP_ERROR_CHECK(uart_driver_install(RS485_UART, 1024, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(RS485_UART, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(RS485_UART, RS485_TX_PIN, RS485_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
}

void rs485_rx_task(void *arg) {
    (void)arg;
    uint8_t buf[128];
    parser_reset(&g_parser);

    while (1) {
        int n = uart_read_bytes(RS485_UART, buf, sizeof(buf), pdMS_TO_TICKS(10));
        if (n > 0) {
            for (int i = 0; i < n; i++) {
                frame_t fr;
                if (parser_feed(&g_parser, buf[i], &fr)) {
                    if (g_frame_q) {
                        xQueueSend(g_frame_q, &fr, 0);
                    }
                }
            }
        }
    }
}

void sim_task(void *arg) {
    (void)arg;

    while (1) {
        refresh_wifi_lost_indicator();
        water_shortage = sim_ws || ((g_telemetry.status_flags & MI_STATUS_WATER_SHORTAGE) != 0u);
        dreno_service();
        phase_service();
        update_display_logic();
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void ihm_sync_task(void *arg) {
    (void)arg;
    frame_t rep;
    uint8_t tx_payload[9];

    vTaskDelay(pdMS_TO_TICKS(1500));

    ESP_LOGI(TAG, "Iniciando handshake MI...");
    while (!sync_params_to_mi(true)) {
        ESP_LOGW(TAG, "Falha no handshake, tentando novamente...");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(TAG, "Handshake MI concluído.");

    while (1) {

        tx_payload[0] = consume_button_mask_for_tx();
        tx_payload[1] = (uint8_t)(((uint16_t)(target_frequency * 100)) >> 8);
        tx_payload[2] = (uint8_t)(((uint16_t)(target_frequency * 100)) & 0xFF);
        tx_payload[3] = g_direction;
        tx_payload[4] = get_aux_flags();
        tx_payload[5] = (uint8_t)dreno_status;
        tx_payload[6] = (uint8_t)params[IDX_P90].value;
        tx_payload[7] = (uint8_t)params[IDX_P91].value;
        tx_payload[8] = (uint8_t)(current_state == STATE_ERROR && current_error_code == E08_COMM);

        if (g_show_logs) {
            ESP_LOGI(TAG, "TX BTN=0x%02X FREQ=%d DIR=%u AUX=0x%02X DRENO=%d",
                     tx_payload[0], target_frequency * 100, g_direction, tx_payload[4], dreno_status);
        }

        if (rs485_request(TYPE_READ_STATUS, tx_payload, 9, &rep, 120)) {
            status_touch();
            maybe_clear_button_pulse_after_tx();

            if (rep.len >= 9) {
                portENTER_CRITICAL(&meas_mux);
                g_telemetry.current_freq_centi_hz = (uint16_t)((rep.payload[0] << 8) | rep.payload[1]);
                g_telemetry.i_out = (uint16_t)((rep.payload[2] << 8) | rep.payload[3]);
                g_telemetry.v_bus = (uint16_t)((rep.payload[4] << 8) | rep.payload[5]);
                g_telemetry.v_out = (uint16_t)((rep.payload[6] << 8) | rep.payload[7]);
                g_telemetry.temp_igbt = rep.payload[8];
                g_telemetry.status_flags = (rep.len >= 10) ? rep.payload[9] : 0u;
                portEXIT_CRITICAL(&meas_mux);

                output_frequency = ((float)g_telemetry.current_freq_centi_hz) / 100.0f;
                params[IDX_P01].value = (int)output_frequency;
                params[IDX_P02].value = g_telemetry.v_bus;
                params[IDX_P03].value = clamp_i(telemetry_current_ma_to_display_a(g_telemetry.i_out), 0, params[IDX_P03].max_val);
                params[IDX_P04].value = g_telemetry.v_out;
                params[IDX_P05].value = g_telemetry.temp_igbt;
                water_shortage = sim_ws || ((g_telemetry.status_flags & MI_STATUS_WATER_SHORTAGE) != 0u);
                refresh_wifi_lost_indicator();
                refresh_run_ready_state_from_output();

                if (g_show_logs) {
                    ESP_LOGI(TAG, "RX Freq=%.2fHz I=%umA Vbus=%u Vout=%u Temp=%u",
                             output_frequency, g_telemetry.i_out, g_telemetry.v_bus,
                             g_telemetry.v_out, g_telemetry.temp_igbt);
                }

                bool needs_sync = false;
                for (int i = 0; i < PARAM_COUNT; i++) {
                    if (params[i].pending_sync) {
                        needs_sync = true;
                        break;
                    }
                }
                if (needs_sync) {
                    ESP_LOGI(TAG, "Sincronizando pendências com o MI...");
                    sync_params_to_mi(false);
                }
            }
        } else if (g_show_logs) {
            ESP_LOGW(TAG, "Timeout MI");
        }

        update_display_logic();
        update_leds();
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void status_watchdog_task(void *arg) {
    (void)arg;
    const int64_t hb_us = (int64_t)HEARTBEAT_EXPECT_MS * 1000LL;
    int64_t expected_acc_us = 0;
    int64_t last_loop_us = esp_timer_get_time();
    int64_t boot_us = last_loop_us;
    uint32_t last_rx_total = 0;

    /* P90 has two layers:
     * - raw_loss_ema: fast estimate used by the E08 logic
     * - display_loss_ema: slower estimate shown in the menu
     *
     * The display filter is intentionally close to a ~3 s horizon, which matches
     * COMM_FAULT_HOLD_MS. This makes P90 more visually stable while keeping the
     * same units as P91 (% loss). In practice, if the displayed P90 stays above
     * P91 for a while, that now correlates much better with an upcoming E08.
     */
    float raw_loss_ema = 0.0f;
    float display_loss_ema = 0.0f;
    const float alpha_raw = 0.20f;
    const float alpha_display = 0.06f; /* ~3 s smoothing at WD_CHECK_MS=100 ms */
    int fault_hold_ms = 0;
    int stable_ms = 0;

    while (1) {
        int64_t now = esp_timer_get_time();
        int64_t dt = now - last_loop_us;
        last_loop_us = now;
        bool in_grace = ((now - boot_us) < (int64_t)COMM_STARTUP_GRACE_MS * 1000LL);

        expected_acc_us += dt;
        uint32_t expected_pkts = 0;
        while (expected_acc_us >= hb_us) {
            expected_pkts++;
            expected_acc_us -= hb_us;
        }

        int64_t last_rx_us_local;
        uint32_t rx_total;
        bool good_pulse;
        portENTER_CRITICAL(&status_mux);
        last_rx_us_local = last_status_rx_us;
        rx_total = status_rx_packets;
        good_pulse = comm_good_recent;
        comm_good_recent = false;
        portEXIT_CRITICAL(&status_mux);

        uint32_t rx_delta = rx_total - last_rx_total;
        last_rx_total = rx_total;

        bool timed_out = (last_rx_us_local == 0) || ((now - last_rx_us_local) > (int64_t)STATUS_TIMEOUT_MS * 1000LL);

        float inst_loss = raw_loss_ema;
        if (expected_pkts > 0) {
            float r = (float)rx_delta / (float)expected_pkts;
            if (r > 1.0f) r = 1.0f;
            if (r < 0.0f) r = 0.0f;
            inst_loss = 1.0f - r;
        }

        if (good_pulse && !timed_out) {
            raw_loss_ema *= 0.5f;
        }
        raw_loss_ema = (1.0f - alpha_raw) * raw_loss_ema + alpha_raw * inst_loss;
        display_loss_ema = (1.0f - alpha_display) * display_loss_ema + alpha_display * raw_loss_ema;

        int p90_raw = clamp_i((int)(raw_loss_ema * 100.0f + 0.5f), 0, 100);
        int p90_display = clamp_i((int)(display_loss_ema * 100.0f + 0.5f), 0, 100);
        params[IDX_P90].value = p90_display;

        bool comm_bad = timed_out || (p90_raw > params[IDX_P91].value);

        if (in_grace) {
            fault_hold_ms = 0;
            stable_ms = 0;
        } else {
            if (comm_bad) {
                fault_hold_ms += WD_CHECK_MS;
                stable_ms = 0;
            } else {
                fault_hold_ms = 0;
                stable_ms += WD_CHECK_MS;
            }

            if (fault_hold_ms >= COMM_FAULT_HOLD_MS) {
                if (!(current_state == STATE_ERROR && current_error_code != E08_COMM)) {
                    enter_error(E08_COMM);
                }
            }

            if (current_state == STATE_ERROR && current_error_code == E08_COMM) {
                if (stable_ms >= COMM_STABLE_CLEAR_MS) {
                    if (params[IDX_P44].value == 1) {
                        clear_error_auto();
                    } else {
                        clear_error_manual_ack();
                    }
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(WD_CHECK_MS));
    }
}

void mi_fault_task(void *arg) {
    (void)arg;
    int hold_e02 = 0, hold_e03 = 0, hold_e04 = 0, hold_e05 = 0, hold_e07 = 0;
    int clr_e02 = 0,  clr_e03 = 0,  clr_e04 = 0,  clr_e05 = 0,  clr_e07 = 0;
    int mi_line_voltage_local = 220;

    while (1) {
        int dc, tmp, cur_a, line, outv;
        uint16_t cur_ma;
        portENTER_CRITICAL(&meas_mux);
        dc   = g_telemetry.v_bus;
        tmp  = g_telemetry.temp_igbt;
        cur_ma = g_telemetry.i_out;
        cur_a = telemetry_current_ma_to_display_a(cur_ma);
        outv = g_telemetry.v_out;
        line = mi_line_voltage_local;
        portEXIT_CRITICAL(&meas_mux);

        params[IDX_P02].value = clamp_i(dc,  params[IDX_P02].min_val, params[IDX_P02].max_val);
        params[IDX_P03].value = clamp_i(cur_a, params[IDX_P03].min_val, params[IDX_P03].max_val);
        params[IDX_P04].value = clamp_i(outv, params[IDX_P04].min_val, params[IDX_P04].max_val);
        params[IDX_P05].value = clamp_i(tmp, params[IDX_P05].min_val, params[IDX_P05].max_val);

        bool allow_override = (current_state != STATE_ERROR) || (current_error_code == E08_COMM);

        bool e02 = (dc > DC_OV_THRESHOLD);
        hold_e02 = e02 ? (hold_e02 + WD_CHECK_MS) : 0;
        if (allow_override && hold_e02 >= FAULT_HOLD_MS) enter_error(E02_DC_OV);
        if (current_state == STATE_ERROR && current_error_code == E02_DC_OV) {
            clr_e02 = (!e02) ? (clr_e02 + WD_CHECK_MS) : 0;
            if (clr_e02 >= FAULT_CLEAR_HOLD_MS) {
                if (params[IDX_P44].value == 1) clear_error_auto();
                else clear_error_manual_ack();
            }
        } else clr_e02 = 0;

        bool e03 = (dc > 0 && dc < DC_UV_THRESHOLD);
        hold_e03 = e03 ? (hold_e03 + WD_CHECK_MS) : 0;
        if (allow_override && hold_e03 >= FAULT_HOLD_MS) enter_error(E03_DC_UV);
        if (current_state == STATE_ERROR && current_error_code == E03_DC_UV) {
            clr_e03 = (!e03) ? (clr_e03 + WD_CHECK_MS) : 0;
            if (clr_e03 >= FAULT_CLEAR_HOLD_MS) {
                if (params[IDX_P44].value == 1) clear_error_auto();
                else clear_error_manual_ack();
            }
        } else clr_e03 = 0;

        bool e04 = (tmp > IGBT_OT_THRESHOLD);
        hold_e04 = e04 ? (hold_e04 + WD_CHECK_MS) : 0;
        if (allow_override && hold_e04 >= FAULT_HOLD_MS) enter_error(E04_IGBT_OT);
        if (current_state == STATE_ERROR && current_error_code == E04_IGBT_OT) {
            clr_e04 = (!e04) ? (clr_e04 + WD_CHECK_MS) : 0;
            if (clr_e04 >= FAULT_CLEAR_HOLD_MS) {
                if (params[IDX_P44].value == 1) clear_error_auto();
                else clear_error_manual_ack();
            }
        } else clr_e04 = 0;

        bool e05 = telemetry_overload_trip(cur_ma);
        hold_e05 = e05 ? (hold_e05 + WD_CHECK_MS) : 0;
        if (allow_override && hold_e05 >= FAULT_HOLD_MS) enter_error(E05_OVL);
        if (current_state == STATE_ERROR && current_error_code == E05_OVL) {
            clr_e05 = (!e05) ? (clr_e05 + WD_CHECK_MS) : 0;
            if (clr_e05 >= FAULT_CLEAR_HOLD_MS) {
                if (params[IDX_P44].value == 1) clear_error_auto();
                else clear_error_manual_ack();
            }
        } else clr_e05 = 0;

        bool e07 = (line > 0 && line < params[IDX_P45].value);
        hold_e07 = e07 ? (hold_e07 + WD_CHECK_MS) : 0;
        if (allow_override && hold_e07 >= FAULT_HOLD_MS) enter_error(E07_LINE_UV);
        if (current_state == STATE_ERROR && current_error_code == E07_LINE_UV) {
            clr_e07 = (!e07) ? (clr_e07 + WD_CHECK_MS) : 0;
            if (clr_e07 >= FAULT_CLEAR_HOLD_MS) {
                if (params[IDX_P44].value == 1) clear_error_auto();
                else clear_error_manual_ack();
            }
        } else clr_e07 = 0;

        update_display_logic();
        vTaskDelay(pdMS_TO_TICKS(WD_CHECK_MS));
    }
}
