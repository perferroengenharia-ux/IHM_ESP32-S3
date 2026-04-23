#include "ihm_state.h"
#include "ihm_params.h"
#include "ihm_display.h"
#include "ihm_comm.h"
#include "ihm_app.h"
#include "ihm_io.h"

int clamp_i(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

bool is_mi_synced_index(int idx) {
    switch (idx) {
        case IDX_P10:
        case IDX_P11:
        case IDX_P20:
        case IDX_P21:
        case IDX_P35:
        case IDX_P42:
        case IDX_P43:
        case IDX_P44:
        case IDX_P45:
        case IDX_P51:
        case IDX_P80:
        case IDX_P81:
        case IDX_P82:
        case IDX_P83:
        case IDX_P84:
        case IDX_P85:
            return true;
        default:
            return false;
    }
}

void mark_param_pending_if_synced_to_mi(int idx) {
    if (idx >= 0 && idx < PARAM_COUNT && is_mi_synced_index(idx)) {
        params[idx].pending_sync = true;
    }
}

uint8_t err_hist_get_by_offset(int offset_from_newest) {
    if (err_count == 0) return 0;
    if (offset_from_newest < 0) offset_from_newest = 0;
    if (offset_from_newest >= err_count) offset_from_newest = err_count - 1;

    int idx = (int)err_head - 1 - offset_from_newest;
    while (idx < 0) idx += ERR_HIST_SIZE;
    return err_hist[idx % ERR_HIST_SIZE];
}

void trim_spaces(char *s) {
    if (!s) return;
    while (*s && isspace((unsigned char)*s)) {
        memmove(s, s + 1, strlen(s));
    }
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) {
        s[--n] = '\0';
    }
}

void enforce_param_coherence(void) {
    int fmin = clamp_i(params[IDX_P20].value, params[IDX_P20].min_val, params[IDX_P20].max_val);
    int fmax = clamp_i(params[IDX_P21].value, params[IDX_P21].min_val, params[IDX_P21].max_val);

    if (fmin >= fmax) {
        fmin = fmax - 1;
        if (fmin < params[IDX_P20].min_val) {
            fmin = params[IDX_P20].min_val;
        }
    }

    params[IDX_P20].value = fmin;
    params[IDX_P21].value = fmax;

    params[IDX_P32].value = clamp_i(params[IDX_P32].value, params[IDX_P32].min_val, params[IDX_P21].value);
    params[IDX_P12].value = clamp_i(params[IDX_P12].value, params[IDX_P12].min_val, params[IDX_P12].max_val);
    params[IDX_P91].value = clamp_i(params[IDX_P91].value, 0, 40);
    params[IDX_P90].value = clamp_i(params[IDX_P90].value, 0, 100);

    saved_frequency = clamp_i(saved_frequency, params[IDX_P20].value, params[IDX_P21].value);
    target_frequency = clamp_i(target_frequency, params[IDX_P20].value, params[IDX_P21].value);
}

void nvs_save_param_by_index(int idx) {
    if (!g_nvs || idx < 0 || idx >= PARAM_COUNT || params[idx].read_only) {
        return;
    }
    char key[8];
    snprintf(key, sizeof(key), "P%02d", params[idx].id);
    nvs_set_i32(g_nvs, key, (int32_t)params[idx].value);
    nvs_commit(g_nvs);
}

void nvs_save_saved_frequency(void) {
    if (!g_nvs) return;
    nvs_set_i32(g_nvs, "saveF", (int32_t)saved_frequency);
    nvs_commit(g_nvs);
}

void nvs_save_lock(void) {
    if (!g_nvs) return;
    nvs_set_u8(g_nvs, "locked", (uint8_t)(is_locked ? 1 : 0));
    nvs_commit(g_nvs);
}

void nvs_save_error_history(void) {
    if (!g_nvs) return;
    nvs_set_blob(g_nvs, "err5", err_hist, sizeof(err_hist));
    nvs_set_u8(g_nvs, "eh", err_head);
    nvs_set_u8(g_nvs, "ec", err_count);
    nvs_commit(g_nvs);
}

void nvs_init_and_open(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(nvs_open(NVS_NS, NVS_READWRITE, &g_nvs));
}

void nvs_load_all(void) {
    if (!g_nvs) return;

    for (int i = 0; i < PARAM_COUNT; i++) {
        if (params[i].read_only) continue;
        char key[8];
        snprintf(key, sizeof(key), "P%02d", params[i].id);
        int32_t v = 0;
        if (nvs_get_i32(g_nvs, key, &v) == ESP_OK) {
            params[i].value = (int)v;
        }
    }

    int32_t sf = 0;
    if (nvs_get_i32(g_nvs, "saveF", &sf) == ESP_OK) {
        saved_frequency = (int)sf;
    }

    uint8_t lk = 1;
    if (nvs_get_u8(g_nvs, "locked", &lk) == ESP_OK) {
        is_locked = (lk != 0);
    }

    size_t sz = sizeof(err_hist);
    if (nvs_get_blob(g_nvs, "err5", err_hist, &sz) != ESP_OK || sz != sizeof(err_hist)) {
        memset(err_hist, 0, sizeof(err_hist));
        err_head = 0;
        err_count = 0;
    } else {
        uint8_t eh = 0;
        uint8_t ec = 0;
        if (nvs_get_u8(g_nvs, "eh", &eh) == ESP_OK) err_head = eh % ERR_HIST_SIZE;
        if (nvs_get_u8(g_nvs, "ec", &ec) == ESP_OK) err_count = (ec > ERR_HIST_SIZE) ? ERR_HIST_SIZE : ec;
    }

    enforce_param_coherence();
    err_view_offset = 0;
    params[IDX_P06].value = (int)err_hist_get_by_offset(0);
}

void error_history_push(uint8_t code) {
    err_hist[err_head] = code;
    err_head = (err_head + 1) % ERR_HIST_SIZE;
    if (err_count < ERR_HIST_SIZE) err_count++;
    err_view_offset = 0;
    params[IDX_P06].value = (int)err_hist_get_by_offset(0);
    nvs_save_error_history();
}

