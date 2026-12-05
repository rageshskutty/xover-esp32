/*
 * V1-21 APP-CORE: product boot path, transactions, mute pin, status inputs
 * (ADR 0023 D4-D7, HLD 3.2-3.4). Core 0 only; nothing here runs in the DSP task.
 * Fail closed (AGENTS S2): the mute pin is driven by xomute_pin_high from atomics
 * every 10 ms and directly after every state change. This file never calls
 * dspengine_clear_fault (ADR 0011). Runtime behaviour is UNVERIFIED.
 */
#include "xoapp.h"

#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_bt.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "adminwin_idf.h"
#include "appsm.h"
#include "audiosrc.h"
#include "board_config.h"
#include "cfgstore.h"
#include "cfgstore_part.h"
#include "dspchain.h"
#include "dsptask.h"
#include "pcm5122_boot.h"
#include "prot_store.h"
#include "prot_store_nvs.h"
#include "tdmout.h"
#include "xoapp_priv.h"
#include "xoaudit_nvs.h"
#include "xoprov.h"
#include "xocfg_build.h"
#include "xocfg_resp.h"
#include "xocons.h"
#include "xomute.h"
#include "xosrc.h"
#include "xouser.h"
#include "xouserap.h"
#if CONFIG_XOVER_USB_AUDIO
#include "xousb.h"
#endif
#include "xonet.h"
#include "xoweb_srv.h"
#include "xosec.h"
#include "xosec_nvs.h"

#define APP_TASK_STACK        8192U
#define APP_TASK_PRIO         5U
#define APP_TASK_CORE         0
#define MUTE_TICK_US          10000
#define UNMUTE_DELAY_MS       10U      /* ADR 0023 D4: pin high, then activate */
#define ACK_TIMEOUT_MS        250U     /* ADR 0023 D6 */
#define STOP_TIMEOUT_MS       100U     /* ADR 0023 D4 */
#define POLL_MS               5U
#define LOOP_MS               100U
#define WEB_RETRY_TICKS       10U      /* xoweb_start retry every 1 s (V1-22) */
#define LOCK_WAIT_MS          1500U
#define DSP_START_WAIT_MS     500U
#define TOKEN_LIMIT_MS        1000
#define US_PER_MS             1000
#define LANE0_BCK             ((uint16_t)(XOVER_TDM_SLOT_BITS * XOVER_TDM_SLOTS_PER_FRAME))
#define LANE1_BCK             ((uint16_t)(XOVER_I2S1_SLOT_BITS * XOVER_I2S1_SLOTS_PER_FRAME))

/* Audit reason byte for FAULT events (ADR 0023 D12). */
enum { REASON_NONE = 0, REASON_DAC_INIT = 1, REASON_DSP_START = 2, REASON_ACTIVATE_TIMEOUT = 3,
       REASON_ENGINE_FAULT = 4, REASON_RELEASE = 5, REASON_STOP_TIMEOUT = 6, REASON_AUDIO_INIT = 7,
       REASON_MUTE_GPIO = 8, REASON_INIT = 9, REASON_NVS = 10 };

static const char *TAG = "xoapp";

/* ---- state, all core 0 except the atomics ---- */
static appsm_t s_sm;
static SemaphoreHandle_t s_tx;
static SemaphoreHandle_t s_tok_mx;
static dspengine_t s_engine;
static xocfg_arenas_t s_arenas;
static xocfg_candidate_t s_cand;
static void eq_config_changed_locked(const dspchain_cfg_t *c);   /* listener EQ section below */
static prot_store_scratch_t s_scratch;
static prot_store_io_t s_prot_io;
static cfgstore_io_t s_cfg_io;
static xoaudit_t s_audit;
static prot_block_t s_prot;                 /* committed protection block (P1 reference) */
/* Active document, NUL terminated. Core 0 only (never read by the DSP task), so it lives in PSRAM
 * like the xoweb upload buffer: internal RAM is needed by the Wi-Fi soft-AP (V2-28, V2-07d). */
EXT_RAM_BSS_ATTR static char s_active[XOAPP_DOC_MAX + 1U];
static size_t s_active_len;
static bool s_have_active;
static uint32_t s_active_crc;
static bool s_have_committed;
static uint32_t s_committed_crc;
static size_t s_committed_len;
static uint32_t s_committed_seq;
static uint8_t s_token[XOSEC_TOKEN_BYTES];
static bool s_have_token;
static bool s_prot_installed;               /* dedicated protection instance built and hooked */
static bool s_dac_ok;                       /* DAC init succeeded: activation allowed */
static bool s_have_fail;
static int64_t s_last_fail_us;

static _Atomic uint32_t s_state_pub = (uint32_t)APP_BOOT;
static _Atomic bool s_prot_loaded;
static _Atomic bool s_cfg_valid;
static _Atomic bool s_activating;
static _Atomic bool s_fault;
static _Atomic bool s_peak_warn; /* ADR 0017, see note_peak_warn */
static _Atomic bool s_pin;
static _Atomic bool s_pub_committed;
static _Atomic bool s_pub_dirty;
static _Atomic uint32_t s_pub_seq;
static _Atomic uint32_t s_app_faults;
static portMUX_TYPE s_pin_mux = portMUX_INITIALIZER_UNLOCKED;

/* ---- helpers ---- */
static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / US_PER_MS);
}

/* At least ms long: one extra tick covers the partial first tick. */
static void delay_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1U);
}

static uint32_t doc_crc(const char *doc, size_t len)
{
    return cfgstore_crc32_update(0U, (const uint8_t *)doc, len);
}

static void publish_state(void)
{
    atomic_store(&s_state_pub, (uint32_t)s_sm.state);
    const bool dirty = s_have_active &&
        (!s_have_committed || s_active_crc != s_committed_crc || s_active_len != s_committed_len);
    atomic_store(&s_pub_dirty, dirty);
    atomic_store(&s_pub_seq, s_committed_seq);
    atomic_store(&s_pub_committed, s_have_committed);
}

static void sm_event(appsm_event_t ev)
{
    const appsm_err_t rc = appsm_event(&s_sm, ev);
    if (rc != APPSM_OK) {
        ESP_LOGD(TAG, "event %d refused in %s", (int)ev, appsm_state_str(s_sm.state));
    }
    publish_state();
}

/* ---- mute pin (ADR 0023 D4, AGENTS S2) ---- */
static void mute_tick(void *arg)
{
    (void)arg;
    esp_err_t rc = ESP_OK;
    /* Inputs are loaded inside the critical section so that a preempted caller can never write
     * a stale "high" after a later caller wrote "low". */
    portENTER_CRITICAL(&s_pin_mux);
    const xomute_in_t in = {
        .prot_loaded = atomic_load(&s_prot_loaded),
        .cfg_valid = atomic_load(&s_cfg_valid),
        .engine = dspengine_state(&s_engine),
        .activating = atomic_load(&s_activating),
        .admin_mute = adminwin_idf_mute_required(),
        .fault = atomic_load(&s_fault),
    };
    const bool high = xomute_pin_high(&in);
    if (high != atomic_load(&s_pin)) {
        rc = gpio_set_level((gpio_num_t)XOVER_PIN_DAC_MUTE_N, high ? 1U : 0U);
        if (rc == ESP_OK) {
            atomic_store(&s_pin, high);
        }
    }
    portEXIT_CRITICAL(&s_pin_mux);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "mute pin write failed: %s", esp_err_to_name(rc));
    }
}

static void latch_fault(unsigned reason)
{
    if (atomic_exchange(&s_fault, true)) {
        return;
    }
    if (reason != REASON_ENGINE_FAULT) {
        atomic_fetch_add(&s_app_faults, 1U);
    }
    mute_tick(NULL);
    sm_event(APPSM_EV_FAULT);
    xoaudit_nvs_log((uint8_t)XOAUDIT_EV_FAULT, (uint8_t)reason, 0U);
    ESP_LOGE(TAG, "FAULT latched (reason %u), outputs muted until reboot", reason);
}

/* Best effort stop request; a refusal other than "already muted" is logged. */
static void request_stop_logged(const char *why)
{
    const dspchain_err_t rc = dspengine_request_stop(&s_engine);
    if (rc != DSPCHAIN_OK && rc != DSPCHAIN_E_STATE) {
        ESP_LOGW(TAG, "stop request (%s) refused: %d", why, (int)rc);
    }
}

/* Frees the arena of a chain the engine has given back. */
static void reclaim_retired(void)
{
    const dspchain_t *r = dspengine_take_retired(&s_engine);
    if (r != NULL && xocfg_release(&s_arenas, r) != XO_OK) {
        latch_fault(REASON_RELEASE);
    }
}

/* Asks the engine to stop and waits for MUTED (at most STOP_TIMEOUT_MS). */
static bool stop_engine_wait(void)
{
    if (dspengine_state(&s_engine) != DSPENGINE_MUTED) {
        request_stop_logged("window close");
    }
    const int64_t t0 = esp_timer_get_time();
    while (dspengine_state(&s_engine) != DSPENGINE_MUTED) {
        if (dspengine_state(&s_engine) == DSPENGINE_FAULT ||
            (esp_timer_get_time() - t0) > ((int64_t)STOP_TIMEOUT_MS * US_PER_MS)) {
            return false;
        }
        delay_ms(POLL_MS);
    }
    return true;
}

/*
 * D4/D6 activation of the chain in arena idx. Idle engine: pin high, 10 ms, request; the ack is
 * RAMP_UP or RUN. Running engine (swap): the ack is the old chain coming back from the engine.
 * XO_E_BUSY = nothing was requested (arena discarded), XO_E_FAULT = no ack in 250 ms (caller latches).
 */
static xo_err_t activate_chain(uint8_t idx)
{
    const bool idle = (dspengine_state(&s_engine) == DSPENGINE_MUTED);
    if (idle) {
        atomic_store(&s_activating, true);
        mute_tick(NULL);
        delay_ms(UNMUTE_DELAY_MS);
        if (!atomic_load(&s_pin)) {
            atomic_store(&s_activating, false);
            (void)xocfg_discard(&s_arenas, idx);
            return XO_E_BUSY;
        }
    }
    const dspchain_err_t req = dspengine_request_activate(&s_engine, s_arenas.chain[idx]);
    if (req != DSPCHAIN_OK) {
        atomic_store(&s_activating, false);
        mute_tick(NULL);
        (void)xocfg_discard(&s_arenas, idx);
        return (req == DSPCHAIN_E_PROTECT) ? XO_E_PROTECT : XO_E_BUSY;
    }
    bool ack = false;
    const int64_t t0 = esp_timer_get_time();
    while (!ack && (esp_timer_get_time() - t0) <= ((int64_t)ACK_TIMEOUT_MS * US_PER_MS)) {
        if (idle) {
            const dspengine_state_t st = dspengine_state(&s_engine);
            ack = (st == DSPENGINE_RAMP_UP) || (st == DSPENGINE_RUN);
        } else {
            const dspchain_t *r = dspengine_take_retired(&s_engine);
            if (r != NULL) {
                ack = (xocfg_release(&s_arenas, r) == XO_OK);
                if (!ack) {
                    break;
                }
            }
        }
        if (!ack) {
            delay_ms(POLL_MS);
        }
    }
    atomic_store(&s_activating, false);
    if (ack) {
        eq_config_changed_locked(&s_cand.chain);   /* every caller validated s_cand just before */
    }
    return ack ? XO_OK : XO_E_FAULT;
}

static void doc_set_active(const char *json, size_t len)
{
    (void)memcpy(s_active, json, len);
    s_active[len] = '\0';
    s_active_len = len;
    s_active_crc = doc_crc(json, len);
    s_have_active = true;
}

/* Builds and installs the dedicated protection instance from the validated candidate (ADR 0025).
 * Only while the engine is MUTED; a no-op once installed. The candidate carries the committed
 * protection (P1), so this installs exactly what the committed record says. */
static xo_err_t ensure_protect(void)
{
    if (s_prot_installed) {
        return XO_OK;
    }
    if (dspengine_state(&s_engine) != DSPENGINE_MUTED) {
        return XO_E_BUSY;
    }
    xo_err_t rc = xocfg_build_protect(&s_arenas, &s_cand);
    if (rc == XO_OK) {
        rc = xocfg_install_protect(&s_arenas, &s_engine);
    }
    s_prot_installed = (rc == XO_OK);
    return rc;
}

/* Validates the committed document in s_active (BOOT mode), installs protection if needed and
 * builds its chain. On success *idx is the busy arena. */
static xo_err_t build_committed(uint8_t *idx)
{
    xo_err_t rc = xocfg_validate(s_active, s_active_len, &s_prot, XOCFG_MODE_BOOT, &s_cand);
    if (rc == XO_OK) {
        rc = ensure_protect();
    }
    if (rc == XO_OK) {
        rc = xocfg_build(&s_arenas, &s_cand, idx);
    }
    return rc;
}

/* Activation of the committed config while appsm is MUTED. */
static void run_activation(uint8_t idx)
{
    const xo_err_t rc = activate_chain(idx);
    if (rc == XO_OK) {
        sm_event(APPSM_EV_ACTIVATE_ACK);
        ESP_LOGI(TAG, "step 8: activation acknowledged, RUN");
    } else if (rc == XO_E_BUSY && adminwin_idf_mute_required()) {
        ESP_LOGW(TAG, "step 8: activation held, admin window requires mute");
    } else {
        sm_event(APPSM_EV_ACTIVATE_TIMEOUT);
        latch_fault((rc == XO_E_FAULT) ? REASON_ACTIVATE_TIMEOUT : REASON_MUTE_GPIO);
        request_stop_logged("activation failed");
    }
}

/* HLD 3.2 steps 7-8 (appsm must be in BOOT). */
static void boot_evaluate(void)
{
    atomic_store(&s_prot_loaded, false);
    atomic_store(&s_cfg_valid, false);
    s_prot_installed = false;
    s_have_active = false;
    s_have_committed = false;
    const prot_store_err_t pr = prot_store_load(&s_prot_io, &s_scratch, &s_prot, NULL);
    if (pr != PROT_STORE_OK) {
        ESP_LOGW(TAG, "step 7: no protection record (%s), UNPROVISIONED, outputs stay muted",
                 prot_store_err_str(pr));
        sm_event(APPSM_EV_PROT_NONE);
        return;
    }
    atomic_store(&s_prot_loaded, true);
    sm_event(APPSM_EV_PROT_OK);
    ESP_LOGI(TAG, "step 7: protection record loaded");

    cfgstore_info_t info;
    const cfgstore_err_t cr = cfgstore_load(&s_cfg_io, (uint8_t *)s_active, XOAPP_DOC_MAX, &info);
    if (cr != CFGSTORE_OK) {
        ESP_LOGW(TAG, "step 8: no committed config (%s), NO_CONFIG", cfgstore_err_str(cr));
        sm_event(APPSM_EV_CFG_NONE);
        return;
    }
    s_active[info.len] = '\0';
    s_active_len = info.len;
    uint8_t idx = 0U;
    const xo_err_t rc = build_committed(&idx);
    if (rc != XO_OK) {
        ESP_LOGE(TAG, "step 8: committed config rejected: %s, NO_CONFIG", xo_err_str(rc));
        sm_event(APPSM_EV_CFG_INVALID);
        return;
    }
    s_have_committed = true;
    s_committed_seq = info.seq;
    s_committed_len = info.len;
    s_committed_crc = doc_crc(s_active, info.len);
    s_active_crc = s_committed_crc;
    s_have_active = true;
    atomic_store(&s_cfg_valid, true);
    sm_event(APPSM_EV_CFG_OK);
    ESP_LOGI(TAG, "step 8: committed config seq %lu valid, protection installed, built arena %u",
             (unsigned long)info.seq, (unsigned)idx);
    if (s_dac_ok) {
        run_activation(idx);
    } else {
        (void)xocfg_discard(&s_arenas, idx);
    }
}

/* App loop: a held boot activation is retried once per loop (100 ms) while every condition of
 * ADR 0023 D4 holds. A failure other than "held" latches FAULT, so this cannot spin. */
static void retry_activation(void)
{
    if (s_sm.state != APP_MUTED || !s_dac_ok || !atomic_load(&s_cfg_valid) || atomic_load(&s_fault) ||
        adminwin_idf_mute_required() || dspengine_state(&s_engine) != DSPENGINE_MUTED) {
        return;
    }
    uint8_t idx = 0U;
    const xo_err_t rc = build_committed(&idx);
    if (rc != XO_OK) {
        ESP_LOGE(TAG, "activation retry: build failed: %s", xo_err_str(rc));
        return;
    }
    run_activation(idx);
}

/* ---- admin window tracking (every LOOP_MS and at the start of a transaction) ---- */
static void admin_sync_open(void)
{
    if (!adminwin_idf_window_open() || s_sm.state == APP_ADMIN || s_sm.state == APP_FAULT ||
        s_sm.state == APP_BOOT) {
        return;
    }
    sm_event(APPSM_EV_ADMIN_OPEN);
    request_stop_logged("window open"); /* the pin is already low */
    ESP_LOGW(TAG, "admin window open: outputs muted");
}

static void admin_sync_closed(void)
{
    if (s_sm.state != APP_ADMIN || adminwin_idf_window_open()) {
        return;
    }
    sm_event(APPSM_EV_ADMIN_CLOSED);
    atomic_store(&s_prot_loaded, false);
    atomic_store(&s_cfg_valid, false);
    mute_tick(NULL);
    if (!stop_engine_wait()) {
        latch_fault(REASON_STOP_TIMEOUT);
        return;
    }
    reclaim_retired();
    ESP_LOGI(TAG, "admin window closed: boot steps 7-8 rerun");
    boot_evaluate();
}

static void fault_check(void)
{
    if (dspengine_state(&s_engine) == DSPENGINE_FAULT) {
        latch_fault(REASON_ENGINE_FAULT);
    }
}

/* ---- transactions ---- */
static bool lock_tx(TickType_t wait)
{
    return (s_tx != NULL) && (xSemaphoreTake(s_tx, wait) == pdTRUE);
}

static xo_err_t begin_tx(appsm_tx_t tx)
{
    admin_sync_open();
    if (s_sm.state == APP_FAULT) {
        return XO_E_FAULT;
    }
    if (tx != APPSM_TX_ADMIN_COMMIT && s_sm.state == APP_UNPROVISIONED) {
        return XO_E_UNPROVISIONED;
    }
    if (tx != APPSM_TX_ADMIN_COMMIT && (s_sm.state == APP_ADMIN || adminwin_idf_mute_required())) {
        return XO_E_BUSY;
    }
    const appsm_err_t rc = appsm_tx_begin(&s_sm, tx, now_ms());
    publish_state();
    if (rc == APPSM_OK) {
        return XO_OK;
    }
    if (rc == APPSM_E_STATE) {
        if (tx == APPSM_TX_ADMIN_COMMIT) {
            return XO_E_PROTECT_LOCKED;
        }
        return (tx == APPSM_TX_COMMIT && !s_have_active) ? XO_E_NONE : XO_E_BUSY;
    }
    return (rc == APPSM_E_BUSY) ? XO_E_BUSY : XO_E_PARAM;
}

static void end_tx(appsm_tx_t tx, appsm_outcome_t out)
{
    if (appsm_tx_end(&s_sm, tx, out, now_ms()) != APPSM_OK) {
        ESP_LOGW(TAG, "tx end refused in %s", appsm_state_str(s_sm.state));
    }
    publish_state();
}

/* ADR 0017: a static peak above +18 dB is accepted but reported to the uploader and logged. */
static void note_peak_warn(void)
{
    const bool warn = xocfg_peak_warn(&s_cand);
    atomic_store(&s_peak_warn, warn);
    if (warn) {
        ESP_LOGW(TAG, "W_PEAK_GAIN_HIGH: an output's static peak gain is above +18 dB");
    }
}

bool xoapp_peak_warn(void)
{
    return atomic_load(&s_peak_warn);
}

static xo_err_t apply_locked(const char *json, size_t len)
{
    xo_err_t rc = begin_tx(APPSM_TX_APPLY);
    if (rc != XO_OK) {
        return rc;
    }
    reclaim_retired();
    uint8_t idx = 0U;
    rc = xocfg_validate(json, len, &s_prot, XOCFG_MODE_NETWORK, &s_cand);
    if (rc == XO_OK) {
        note_peak_warn();
        rc = ensure_protect();
    }
    if (rc == XO_OK) {
        rc = xocfg_build(&s_arenas, &s_cand, &idx);
    }
    if (rc != XO_OK) {
        end_tx(APPSM_TX_APPLY, APPSM_OUT_REJECTED);
        return rc;
    }
    const bool prev_valid = atomic_load(&s_cfg_valid);
    atomic_store(&s_cfg_valid, true);
    rc = activate_chain(idx);
    if (rc == XO_E_FAULT) {
        end_tx(APPSM_TX_APPLY, APPSM_OUT_TIMEOUT);
        latch_fault(REASON_ACTIVATE_TIMEOUT);
        request_stop_logged("activation timeout");
        return XO_E_FAULT;
    }
    if (rc != XO_OK) {
        atomic_store(&s_cfg_valid, prev_valid);
        mute_tick(NULL);
        end_tx(APPSM_TX_APPLY, APPSM_OUT_REJECTED);
        return rc;
    }
    doc_set_active(json, len);
    xoaudit_nvs_log((uint8_t)XOAUDIT_EV_CFG_APPLY, REASON_NONE, s_active_crc);
    end_tx(APPSM_TX_APPLY, APPSM_OUT_ACKED);
    return XO_OK;
}

xo_err_t xoapp_apply(const char *json, size_t len)
{
    if (json == NULL || len == 0U || len > XOAPP_DOC_MAX) {
        return XO_E_PARAM;
    }
    if (!lock_tx(0)) {
        return XO_E_BUSY;
    }
    const xo_err_t rc = apply_locked(json, len);
    (void)xSemaphoreGive(s_tx);
    return rc;
}

static xo_err_t commit_locked(uint32_t *seq)
{
    xo_err_t rc = begin_tx(APPSM_TX_COMMIT);
    if (rc != XO_OK) {
        return rc;
    }
    cfgstore_info_t info;
    const cfgstore_err_t cr = cfgstore_save(&s_cfg_io, (const uint8_t *)s_active, s_active_len, &info);
    if (cr != CFGSTORE_OK) {
        ESP_LOGE(TAG, "commit failed: %s", cfgstore_err_str(cr));
        end_tx(APPSM_TX_COMMIT, APPSM_OUT_FAILED);
        return XO_E_IO;
    }
    s_have_committed = true;
    s_committed_seq = info.seq;
    s_committed_len = s_active_len;
    s_committed_crc = s_active_crc;
    xoaudit_nvs_log((uint8_t)XOAUDIT_EV_CFG_COMMIT, REASON_NONE, info.crc32);
    end_tx(APPSM_TX_COMMIT, APPSM_OUT_DONE);
    if (seq != NULL) {
        *seq = info.seq;
    }
    return XO_OK;
}

/* ---- source selection (ADR 0028 decision 3, V2-05); the change runs inside a transaction ---- */
#define SRC_NVS_NS  "xover_app"
#define SRC_NVS_KEY "src"

static xosrc_t s_src;
static bool s_src_ramped;     /* the last change reactivated the engine */
static bool s_src_faulted;    /* the reactivation got no ack */

static bool src_load(void *ctx, uint8_t *id)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open(SRC_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    const esp_err_t rc = nvs_get_u8(h, SRC_NVS_KEY, id);
    nvs_close(h);
    return rc == ESP_OK;
}

static bool src_save(void *ctx, uint8_t id)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open(SRC_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = (nvs_set_u8(h, SRC_NVS_KEY, id) == ESP_OK);
    ok = ok && (nvs_commit(h) == ESP_OK);
    nvs_close(h);
    return ok;
}

/* Ramp down (S7), switch, ramp up: the engine is stopped to MUTED, then the active document is
 * rebuilt and activated again, so both ramps are the engine's own. A muted engine plays nothing,
 * so there is nothing to ramp. Called with the transaction lock held and appsm in APPLYING. */
/* V2-10a (ADR 0031): the input the audiosrc producer feeds to the DSP. Changed only while the
 * engine is stopped or muted. */
static void src_input(uint8_t id)
{
#if CONFIG_XOVER_USB_AUDIO
    audiosrc_set_pull((id == XOSRC_ID_USB) ? xousb_pull : NULL);
#else
    (void)id;
    audiosrc_set_pull(NULL);
#endif
}

static bool src_change(void *ctx, uint8_t id)
{
    (void)ctx;
    if (dspengine_state(&s_engine) == DSPENGINE_MUTED || !s_have_active) {
        src_input(id);
        return true;
    }
    reclaim_retired();
    request_stop_logged("source change");
    if (!stop_engine_wait()) {
        latch_fault(REASON_STOP_TIMEOUT);
        return false;
    }
    reclaim_retired();
    src_input(id);
    uint8_t idx = 0U;
    xo_err_t rc = xocfg_validate(s_active, s_active_len, &s_prot, XOCFG_MODE_NETWORK, &s_cand);
    if (rc == XO_OK) {
        rc = xocfg_build(&s_arenas, &s_cand, &idx);
    }
    if (rc == XO_OK) {
        rc = activate_chain(idx);
    }
    s_src_ramped = true;
    if (rc != XO_OK) {
        s_src_faulted = (rc == XO_E_FAULT);
        ESP_LOGE(TAG, "source change: reactivation failed: %s, outputs stay muted", xo_err_str(rc));
        uint8_t prev = XOSRC_ID_AUX;
        (void)xosrc_current(&s_src, &prev);
        src_input(prev);   /* the selection did not change, so neither does the input */
        return false;
    }
    return true;
}

static xo_err_t src_map(xosrc_err_t e)
{
    switch (e) {
    case XOSRC_OK:
        return XO_OK;
    case XOSRC_E_RANGE:
        return XO_E_RANGE;
    case XOSRC_E_IO:
        return XO_E_IO;
    default:
        return XO_E_PARAM;
    }
}

static void src_boot_restore(void)
{
    size_t n = 0U;
    const xosrc_entry_t *tbl = xosrc_default_table(&n);
    const xosrc_hooks_t hooks = { src_load, src_save, src_change, NULL };
    if (xosrc_init(&s_src, tbl, n, &hooks) != XOSRC_OK || xosrc_restore(&s_src) != XOSRC_OK) {
        ESP_LOGE(TAG, "no input source available");
        latch_fault(REASON_INIT);
        return;
    }
    uint8_t id = 0U;
    if (xosrc_current(&s_src, &id)) {
        src_input(id);
        ESP_LOGI(TAG, "source: %s", xosrc_name(&s_src, id));
    }
}

xo_err_t xoapp_src_apply(const char *name)
{
    if (name == NULL) {
        return XO_E_PARAM;
    }
    if (!lock_tx(0)) {
        return XO_E_BUSY;
    }
    xo_err_t rc = begin_tx(APPSM_TX_APPLY);
    if (rc != XO_OK) {
        (void)xSemaphoreGive(s_tx);
        return rc;
    }
    s_src_ramped = false;
    s_src_faulted = false;
    rc = src_map(xosrc_apply_name(&s_src, name));
    appsm_outcome_t out = APPSM_OUT_REJECTED;
    if (s_src_faulted) {
        out = APPSM_OUT_TIMEOUT;
    } else if (s_src_ramped && rc == XO_OK) {
        out = APPSM_OUT_ACKED;
    }
    end_tx(APPSM_TX_APPLY, out);
    if (s_src_faulted) {
        latch_fault(REASON_ACTIVATE_TIMEOUT);
        rc = XO_E_FAULT;
    }
    (void)xSemaphoreGive(s_tx);
    return rc;
}

/* ---- listener volume (V2-07v): engine gain before protection, kept in NVS ---- */
#define VOL_NVS_KEY       "vol_db"
#define VOL_SAVE_DELAY_MS 2000U   /* one flash write after the knob stops, not one per step */

static int8_t s_vol_db = XOUSER_VOL_DEFAULT_DB;   /* guarded by s_tx */
static bool s_vol_dirty;                           /* guarded by s_tx */
static uint32_t s_vol_changed_ms;                  /* guarded by s_tx */

/* Core 0, double precision (R4). */
static float vol_lin(int8_t db)
{
    return (float)pow(10.0, (double)db / 20.0);
}

static void vol_boot_restore(void)
{
    nvs_handle_t h;
    int8_t v = 0;
    if (nvs_open(SRC_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_i8(h, VOL_NVS_KEY, &v) == ESP_OK && v >= XOUSER_VOL_MIN_DB && v <= XOUSER_VOL_MAX_DB) {
            s_vol_db = v;
        }
        nvs_close(h);
    }
    (void)dspengine_set_volume(&s_engine, vol_lin(s_vol_db));
    ESP_LOGI(TAG, "volume: %d dB", (int)s_vol_db);
}

/* App task, lock held: writes the volume once it has been still for VOL_SAVE_DELAY_MS. */
static void vol_save_if_due(void)
{
    if (!s_vol_dirty || (uint32_t)(now_ms() - s_vol_changed_ms) < VOL_SAVE_DELAY_MS) {
        return;
    }
    s_vol_dirty = false;
    nvs_handle_t h;
    if (nvs_open(SRC_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "volume: NVS open failed");
        return;
    }
    const bool ok = (nvs_set_i8(h, VOL_NVS_KEY, s_vol_db) == ESP_OK) && (nvs_commit(h) == ESP_OK);
    nvs_close(h);
    if (!ok) {
        ESP_LOGE(TAG, "volume: NVS write failed");
    }
}

static xo_err_t vol_apply(int8_t db)
{
    if (!lock_tx(pdMS_TO_TICKS(LOCK_WAIT_MS))) {   /* the app loop holds the lock only briefly */
        return XO_E_BUSY;
    }
    xo_err_t rc = XO_OK;
    if (db != s_vol_db) {
        rc = (dspengine_set_volume(&s_engine, vol_lin(db)) == DSPCHAIN_OK) ? XO_OK : XO_E_RANGE;
        if (rc == XO_OK) {
            s_vol_db = db;
            s_vol_dirty = true;
            s_vol_changed_ms = now_ms();
        }
    }
    (void)xSemaphoreGive(s_tx);
    return rc;
}

/* ---- listener EQ (V2-07d, ADR 0037/0038): designed here on core 0, handed to the engine ---- */
#define EQ_NVS_KEY       "eq"
#define EQ_SAVE_DELAY_MS 3000U    /* one flash write after the listener stops moving controls */

static xoeq_t s_eq;               /* guarded by s_tx: the listener's settings */
static uint32_t s_sub_mask;       /* guarded by s_tx: slots of the active config that get the Sub level */
static bool s_eq_push;            /* guarded by s_tx: the engine does not have s_eq yet */
static bool s_eq_dirty;           /* guarded by s_tx */
static uint32_t s_eq_changed_ms;  /* guarded by s_tx */
/* Core 0 only, so PSRAM (internal RAM is short, V2-07c); the engine copies the result (R3). */
EXT_RAM_BSS_ATTR static usereq_work_t s_eq_work;
EXT_RAM_BSS_ATTR static dspengine_eq_t s_eq_out;

/* Lock held. Designs s_eq and hands it over; E_BUSY (a change still running) is retried by the loop. */
static void eq_push_locked(void)
{
    const usereq_err_t de = usereq_design(&s_eq.s, s_sub_mask, &s_eq_work, &s_eq_out, NULL);
    if (de != USEREQ_OK) {
        s_eq_push = false;
        ESP_LOGE(TAG, "EQ: design failed (%d)", (int)de);
        return;
    }
    const dspchain_err_t rc = dspengine_set_eq(&s_engine, &s_eq_out);
    s_eq_push = (rc == DSPCHAIN_E_BUSY);
    if (rc != DSPCHAIN_OK && rc != DSPCHAIN_E_BUSY) {
        ESP_LOGE(TAG, "EQ: engine refused (%d)", (int)rc);
    }
}

static void eq_boot_restore(void)
{
    usereq_work_init(&s_eq_work);
    xoeq_default(&s_eq);
    nvs_handle_t h;
    if (nvs_open(SRC_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t blob[XOEQ_BLOB_LEN];
        size_t n = sizeof blob;
        xoeq_t stored;
        if (nvs_get_blob(h, EQ_NVS_KEY, blob, &n) == ESP_OK && n == sizeof blob && xoeq_unpack(blob, &stored)) {
            s_eq = stored;
        }
        nvs_close(h);
    }
    eq_push_locked();   /* app task not running yet */
    ESP_LOGI(TAG, "EQ: %s, %s", s_eq.s.eq_on ? "on" : "off", xoeq_style_name(s_eq.style));
}

/* Lock held: after a config change, the Sub level follows the new sub outputs. */
static void eq_config_changed_locked(const dspchain_cfg_t *c)
{
    const uint32_t mask = xoeq_sub_mask(c);
    if (mask != s_sub_mask) {
        s_sub_mask = mask;
        eq_push_locked();
    }
}

/* App task, lock held. */
static void eq_tick_locked(void)
{
    if (s_eq_push) {
        eq_push_locked();
    }
    if (!s_eq_dirty || (uint32_t)(now_ms() - s_eq_changed_ms) < EQ_SAVE_DELAY_MS) {
        return;
    }
    s_eq_dirty = false;
    uint8_t blob[XOEQ_BLOB_LEN];
    xoeq_pack(&s_eq, blob);
    nvs_handle_t h;
    if (nvs_open(SRC_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "EQ: NVS open failed");
        return;
    }
    const bool ok = (nvs_set_blob(h, EQ_NVS_KEY, blob, sizeof blob) == ESP_OK) && (nvs_commit(h) == ESP_OK);
    nvs_close(h);
    if (!ok) {
        ESP_LOGE(TAG, "EQ: NVS write failed");
    }
}

static xo_err_t eq_apply(const xoeq_patch_t *p)
{
    if (!lock_tx(pdMS_TO_TICKS(LOCK_WAIT_MS))) {
        return XO_E_BUSY;
    }
    xoeq_t next;
    xoeq_apply(&s_eq, p, &next);
    xo_err_t rc = XO_OK;
    if (!xoeq_valid(&next)) {
        rc = XO_E_RANGE;
    } else if (memcmp(&next, &s_eq, sizeof next) != 0) {
        s_eq = next;
        s_eq_dirty = true;
        s_eq_changed_ms = now_ms();
        eq_push_locked();
    }
    (void)xSemaphoreGive(s_tx);
    return rc;
}

/* ---- /api/user (ADR 0028 decision 4, V2-06): no token; at most 4 changes per second ---- */
static xorate_t s_user_rate;
static portMUX_TYPE s_user_rate_mux = portMUX_INITIALIZER_UNLOCKED;

xo_err_t xoapp_user_apply(const char *json, size_t len)
{
    portENTER_CRITICAL(&s_user_rate_mux);
    const bool allowed = xorate_allow(&s_user_rate, now_ms());
    portEXIT_CRITICAL(&s_user_rate_mux);
    if (!allowed) {
        return XO_E_BUSY;
    }
    xouser_req_t req;
    const xouser_err_t pe = xouser_parse(json, len, &req);   /* nothing changes unless the whole body is valid */
    if (pe == XOUSER_E_RANGE) {
        return XO_E_RANGE;
    }
    if (pe != XOUSER_OK) {
        return XO_E_SCHEMA;
    }
    xo_err_t rc = req.has_src ? xoapp_src_apply(req.src) : XO_OK;   /* source first: on error nothing changed */
    rc = (rc == XO_OK && req.has_eq) ? eq_apply(&req.eq) : rc;         /* EQ before volume: it sets the pre-volume */
    return (rc == XO_OK && req.has_vol) ? vol_apply(req.vol_db) : rc;
}

size_t xoapp_user_json(char *out, size_t cap)
{
    if (out == NULL || cap == 0U || !lock_tx(pdMS_TO_TICKS(LOCK_WAIT_MS))) {
        return 0U;
    }
    const size_t n = xouser_get_json(&s_src, s_vol_db, &s_eq, out, cap);
    (void)xSemaphoreGive(s_tx);
    return n;
}

xo_err_t xoapp_commit(uint32_t *seq)
{
    if (!lock_tx(0)) {
        return XO_E_BUSY;
    }
    const xo_err_t rc = commit_locked(seq);
    (void)xSemaphoreGive(s_tx);
    return rc;
}

static xo_err_t admin_commit_locked(const char *json, size_t len)
{
    xo_err_t rc = begin_tx(APPSM_TX_ADMIN_COMMIT);
    if (rc != XO_OK) {
        return rc;
    }
    reclaim_retired();
    uint8_t idx = 0U;
    rc = xocfg_validate(json, len, atomic_load(&s_prot_loaded) ? &s_prot : NULL, XOCFG_MODE_ADMIN,
                        &s_cand);
    if (rc == XO_OK) {
        note_peak_warn();
        rc = xocfg_build(&s_arenas, &s_cand, &idx); /* proves the document builds */
    }
    if (rc != XO_OK) {
        end_tx(APPSM_TX_ADMIN_COMMIT, APPSM_OUT_FAILED);
        return rc;
    }
    (void)xocfg_discard(&s_arenas, idx);
    if (!adminwin_idf_window_usable()) { /* closed, or already used by a commit (S4 single use) */
        end_tx(APPSM_TX_ADMIN_COMMIT, APPSM_OUT_FAILED);
        return XO_E_PROTECT_LOCKED;
    }
    prot_store_info_t pinfo;
    const prot_store_err_t pr = prot_store_save(&s_prot_io, &s_scratch, &s_cand.block, &pinfo);
    if (pr != PROT_STORE_OK) {
        ESP_LOGE(TAG, "protection record save failed: %s", prot_store_err_str(pr));
        end_tx(APPSM_TX_ADMIN_COMMIT, APPSM_OUT_FAILED);
        return (pr == PROT_STORE_E_INVALID) ? XO_E_PROTECT : XO_E_IO;
    }
    cfgstore_info_t cinfo;
    const cfgstore_err_t cr = cfgstore_save(&s_cfg_io, (const uint8_t *)json, len, &cinfo);
    if (cr != CFGSTORE_OK) {
        ESP_LOGE(TAG, "admin config save failed: %s", cfgstore_err_str(cr));
        end_tx(APPSM_TX_ADMIN_COMMIT, APPSM_OUT_FAILED);
        return XO_E_IO;
    }
    doc_set_active(json, len);
    s_have_committed = true;
    s_committed_seq = cinfo.seq;
    s_committed_len = len;
    s_committed_crc = s_active_crc;
    xoaudit_nvs_log((uint8_t)XOAUDIT_EV_PROT_COMMIT, REASON_NONE, pinfo.crc32);
    if (adminwin_idf_report_commit() != ESP_OK) {
        ESP_LOGW(TAG, "admin window did not accept the commit report; it closes on timeout");
    }
    end_tx(APPSM_TX_ADMIN_COMMIT, APPSM_OUT_DONE);
    return XO_OK;
}

xo_err_t xoapp_admin_commit(const char *json, size_t len)
{
    if (json == NULL || len == 0U || len > XOAPP_DOC_MAX) {
        return XO_E_PARAM;
    }
    if (!lock_tx(0)) {
        return XO_E_BUSY;
    }
    const xo_err_t rc = admin_commit_locked(json, len);
    (void)xSemaphoreGive(s_tx);
    return rc;
}

size_t xoapp_active_config(char *out, size_t cap)
{
    if (out == NULL || cap == 0U || !lock_tx(pdMS_TO_TICKS(LOCK_WAIT_MS))) {
        return 0U;
    }
    size_t n = 0U;
    if (s_have_active && s_active_len < cap) {
        (void)memcpy(out, s_active, s_active_len);
        out[s_active_len] = '\0';
        n = s_active_len;
    }
    (void)xSemaphoreGive(s_tx);
    return n;
}

size_t xoapp_response_json(const char *id, char *out, size_t cap)
{
    if (id == NULL || out == NULL || cap == 0U || !lock_tx(pdMS_TO_TICKS(LOCK_WAIT_MS))) {
        return 0U;
    }
    const size_t n = s_have_active ? xocfg_response_json(&s_cand, id, out, cap) : 0U;
    (void)xSemaphoreGive(s_tx);
    return n;
}

/* ---- upload token (ADR 0023 D9) ---- */
void xoapp_reload_token(void)
{
    uint8_t tok[XOSEC_TOKEN_BYTES] = {0};
    bool have = false;
    if (xosec_nvs_token_load(tok, &have) != ESP_OK) {
        have = false;
        (void)memset(tok, 0, sizeof tok);
        ESP_LOGE(TAG, "token load failed, token routes answer E_AUTH");
    }
    if (s_tok_mx != NULL && xSemaphoreTake(s_tok_mx, portMAX_DELAY) == pdTRUE) {
        (void)memcpy(s_token, tok, sizeof s_token);
        s_have_token = have;
        (void)xSemaphoreGive(s_tok_mx);
    }
    (void)memset(tok, 0, sizeof tok);
}

xo_err_t xoapp_check_token(const char *auth_header, size_t len)
{
    if (s_tok_mx == NULL || xSemaphoreTake(s_tok_mx, portMAX_DELAY) != pdTRUE) {
        return XO_E_AUTH;
    }
    const int64_t t = esp_timer_get_time();
    xo_err_t rc;
    if (s_have_fail && (t - s_last_fail_us) < ((int64_t)TOKEN_LIMIT_MS * US_PER_MS)) {
        rc = XO_E_BUSY;
    } else if (xosec_check_bearer(s_token, s_have_token, auth_header, len) == XOSEC_OK) {
        rc = XO_OK;
    } else {
        s_have_fail = true;
        s_last_fail_us = t;
        rc = XO_E_AUTH;
    }
    (void)xSemaphoreGive(s_tok_mx);
    return rc;
}

/* Admin route token check: no limiter of its own state here. The admin window rate limit
 * (adminwin_idf_auth_allowed, one failure per second, five close the window) is the limiter, so a
 * station client hammering the main server cannot make the admin route answer E_BUSY. */
xo_err_t xoapp_check_admin_token(const char *auth_header, size_t len)
{
    if (s_tok_mx == NULL || xSemaphoreTake(s_tok_mx, portMAX_DELAY) != pdTRUE) {
        return XO_E_AUTH;
    }
    const xo_err_t rc = (xosec_check_bearer(s_token, s_have_token, auth_header, len) == XOSEC_OK) ? XO_OK
                                                                                                : XO_E_AUTH;
    (void)xSemaphoreGive(s_tok_mx);
    return rc;
}

/* ---- status inputs ---- */
void xoapp_snapshot(xoapp_snap_t *s)
{
    if (s == NULL) {
        return;
    }
    dsptask_stats_t st;
    dsptask_get_stats(&st);
    s->app = (appsm_state_t)atomic_load(&s_state_pub);
    s->engine = dspengine_state(&s_engine);
    s->mute_pin = atomic_load(&s_pin);
    s->have_committed = atomic_load(&s_pub_committed);
    s->committed_seq = atomic_load(&s_pub_seq);
    s->dirty = atomic_load(&s_pub_dirty);
    s->fault_count = dspengine_fault_count(&s_engine) + atomic_load(&s_app_faults);
    s->underrun_blocks = st.underrun_blocks;
    s->resync_count = st.resync_count;
    s->tx_timeouts = st.tx_timeouts;
    s->admin_open = adminwin_idf_window_open();
}

/* One-line status for the console `status` command (ADR 0023 D10); reads atomics only. */
static void cons_status_line(char *out, size_t cap)
{
    xoapp_snap_t s;
    xoapp_snapshot(&s);
    (void)snprintf(out, cap, "app %s engine %d mute_pin %d committed %d seq %u faults %u admin %d",
                   appsm_state_str(s.app), (int)s.engine, s.mute_pin ? 1 : 0, s.have_committed ? 1 : 0,
                   (unsigned)s.committed_seq, (unsigned)s.fault_count, s.admin_open ? 1 : 0);
}

/* ---- boot (HLD 3.2) ---- */
static esp_err_t nvs_boot_init(void)
{
    esp_err_t rc = nvs_flash_init();
    if (rc == ESP_ERR_NVS_NO_FREE_PAGES || rc == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS needs erase (%s)", esp_err_to_name(rc));
        rc = nvs_flash_erase();
        if (rc == ESP_OK) {
            rc = nvs_flash_init();
        }
    }
    return rc;
}

static esp_err_t dac_boot_init(void)
{
    const pcm5122_boot_cfg_t cfg = {
        .sda_gpio = XOVER_PIN_I2C_SDA,
        .scl_gpio = XOVER_PIN_I2C_SCL,
        .i2c_hz = XOVER_I2C_FREQ_HZ,
        .addr = {XOVER_DAC0_I2C_ADDR, XOVER_DAC1_I2C_ADDR, XOVER_DAC2_I2C_ADDR},
        .tdm_offset_bck = {XOVER_DAC0_TDM_OFFSET_BCK, XOVER_DAC1_TDM_OFFSET_BCK},
        .lane_bck = {LANE0_BCK, LANE0_BCK, LANE1_BCK},
        .init_dac2 = true,
    };
    return pcm5122_boot_init(&cfg);
}

/* The DSP task counts blocks as soon as it runs; none within DSP_START_WAIT_MS means its
 * tdmout_start or audiosrc_start failed (dsptask_idf.c deletes the task in that case). */
static bool dsp_task_running(void)
{
    const int64_t t0 = esp_timer_get_time();
    dsptask_stats_t st = {0};
    while ((esp_timer_get_time() - t0) <= ((int64_t)DSP_START_WAIT_MS * US_PER_MS)) {
        dsptask_get_stats(&st);
        if (st.blocks > 0U) {
            return true;
        }
        delay_ms(POLL_MS);
    }
    return false;
}

static bool audio_boot(void)
{
    if (tdmout_init() != ESP_OK || audiosrc_init() != ESP_OK) {
        latch_fault(REASON_AUDIO_INIT);
        ESP_LOGE(TAG, "step 4: tdmout/audiosrc init failed");
        return false;
    }
    if (dsptask_start(&s_engine) != ESP_OK || !dsp_task_running()) {
        latch_fault(REASON_DSP_START);
        ESP_LOGE(TAG, "step 4: DSP task did not start");
        return false;
    }
    ESP_LOGI(TAG, "step 4: tdmout, audiosrc and the DSP task are running (engine MUTED)");
    return true;
}

static void boot(void)
{
    s_tx = xSemaphoreCreateMutex();
    s_tok_mx = xSemaphoreCreateMutex();
    appsm_init(&s_sm);
    dspengine_init(&s_engine);
    xocfg_arenas_init(&s_arenas);
    if (s_tx == NULL || s_tok_mx == NULL) {
        latch_fault(REASON_INIT);
        return;
    }
    const esp_timer_create_args_t targs = { .callback = mute_tick, .name = "xo_mute" };
    esp_timer_handle_t timer = NULL;
    if (esp_timer_create(&targs, &timer) != ESP_OK ||
        esp_timer_start_periodic(timer, MUTE_TICK_US) != ESP_OK) {
        latch_fault(REASON_MUTE_GPIO);
        return;
    }

    const esp_err_t nvs = nvs_boot_init();
    if (nvs != ESP_OK) {
        ESP_LOGE(TAG, "step 2: NVS unavailable: %s", esp_err_to_name(nvs));
        latch_fault(REASON_NVS);
        return;
    }
    ESP_LOGI(TAG, "step 2: NVS ready");
    /* The console starts before the steps that can fault, so it stays usable for recovery
     * (wifi, token, prov, reboot). It never touches the mute pin (S2). */
    const esp_err_t cons_rc = xocons_start(cons_status_line);
    if (cons_rc != ESP_OK) {
        ESP_LOGE(TAG, "console unavailable (%s)", esp_err_to_name(cons_rc));
    }
    if (xoaudit_nvs_open(&s_audit) != ESP_OK) {
        ESP_LOGW(TAG, "audit log unavailable");
    }
    xoaudit_nvs_log((uint8_t)XOAUDIT_EV_BOOT, REASON_NONE, 0U);
#if CONFIG_XOVER_USB_AUDIO
    /* V2-10a: before the source restore, so a stored "usb" selection is still available. */
    const esp_err_t usb_rc = xousb_start();
    xosrc_set_usb_available(usb_rc == ESP_OK);
    if (usb_rc != ESP_OK) {
        ESP_LOGE(TAG, "USB speaker unavailable (%s)", esp_err_to_name(usb_rc));
    }
#endif
    src_boot_restore();
    vol_boot_restore();
    eq_boot_restore();
    xoapp_reload_token();
    ESP_LOGI(TAG, "step 3: token %s", s_have_token ? "present" : "absent (token routes answer E_AUTH)");
    if (xonet_start() != ESP_OK) {
        ESP_LOGE(TAG, "step 3: Wi-Fi unavailable");
    }
    if (prot_store_nvs_io(&s_prot_io) != ESP_OK || cfgstore_part_io(&s_cfg_io) != ESP_OK) {
        ESP_LOGE(TAG, "storage backends unavailable");
        latch_fault(REASON_INIT);
        return;
    }
    /* Order verified by the TONE bring-up: clocks and silence first, then the DACs (Q21). */
    const bool audio_ok = audio_boot();
    if (audio_ok) {
        const esp_err_t dac = dac_boot_init();
        if (dac == ESP_OK) {
            s_dac_ok = true;
            ESP_LOGI(TAG, "step 5: DAC0, DAC1 (TDM) and DAC2 (I2S) initialised");
        } else {
            ESP_LOGE(TAG, "step 5: DAC init failed: %s", esp_err_to_name(dac));
            latch_fault(REASON_DAC_INIT);
        }
    }
    /* Started before step 8 so that the unmute edge can rise (adminwin_idf_mute_required is true
     * until its first poll); the window can still only be armed by the physical action (ADR 0025). */
    if (xoweb_admin_register() != ESP_OK) {
        ESP_LOGE(TAG, "step 6: admin routes not registered, outputs stay muted");
        latch_fault(REASON_INIT);
        return;
    }
    /* The port 80 server task is created before the user AP and the admin task take their internal RAM:
     * after them no 10 KB block is left (V2-08d, board log). A failure is retried from app_task. */
    const esp_err_t web_rc = xoweb_start();
    if (web_rc != ESP_OK) {
        ESP_LOGE(TAG, "step 6: web server not started yet (%s), largest internal block %u",
                 esp_err_to_name(web_rc),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }
    /* The user AP is not safety relevant: a failure here is logged and the outputs are unaffected. The
     * hand-over hooks are registered before adminwin_idf_start so the window stops the user AP first. */
    if (xouserap_start() != ESP_OK) {
        ESP_LOGE(TAG, "step 6: user access point unavailable");
    }
    if (adminwin_idf_start() != ESP_OK) {
        ESP_LOGE(TAG, "step 6: admin window unavailable, outputs stay muted");
        latch_fault(REASON_INIT);
        return;
    }
    ESP_LOGI(TAG, "step 6: admin window glue started");
    if (s_dac_ok) {
        boot_evaluate();
    }
}

#if CONFIG_XOVER_USB_CONFIG_DRIVE
/* ---- USB config drive (V2-10b, ADR 0039) ----
 * The host copies config.json to the drive and ejects it; this loop takes the file and runs it
 * through the same xoapp_apply as a network upload (XOCFG_MODE_NETWORK: full validation, and the
 * protection block must equal the committed one, S4/S5), commits it if that passed, then shows the
 * drive again with the active configuration and RESULT.TXT. No upload token: the drive needs the
 * USB cable, a local physical connection (docs/questions.md Q42). Called outside the s_tx lock. */
#define DRIVE_RESULT_MAX 192U
#define UTF8_BOM "\xEF\xBB\xBF"
#define UTF8_BOM_LEN 3U
#define DRIVE_KEPT "The device still runs the previous configuration.\r\n"

EXT_RAM_BSS_ATTR static char s_drive_doc[XOAPP_DOC_MAX + 1U];

static void drive_publish(const char *result)
{
    const size_t n = xoapp_active_config(s_drive_doc, sizeof s_drive_doc);
    if (xousb_drive_publish(s_drive_doc, n, result) != ESP_OK) {
        ESP_LOGE(TAG, "config drive: publish failed");
    }
}

static void drive_tick(void)
{
    size_t len = 0U;
    const char *why = "";
    char result[DRIVE_RESULT_MAX];
    const xousb_drive_ev_t ev = xousb_drive_poll(s_drive_doc, XOAPP_DOC_MAX, &len, &why);
    if (ev == XOUSB_DRIVE_IDLE) {
        return;
    }
    if (ev == XOUSB_DRIVE_SAME) {
        drive_publish("");
        return;
    }
    if (ev == XOUSB_DRIVE_BAD) {
        ESP_LOGW(TAG, "config drive: config.json not read (%s)", why);
        (void)snprintf(result, sizeof result, "Not applied: config.json could not be read (%s).\r\n" DRIVE_KEPT,
                       why);
        drive_publish(result);
        return;
    }
    const char *doc = s_drive_doc;
    if (len >= UTF8_BOM_LEN && memcmp(doc, UTF8_BOM, UTF8_BOM_LEN) == 0) {
        doc += UTF8_BOM_LEN;   /* Windows Notepad may add one; JSON has none */
        len -= UTF8_BOM_LEN;
    }
    xo_err_t rc = (len == 0U) ? XO_E_PARAM : xoapp_apply(doc, len);
    uint32_t seq = 0U;
    if (rc != XO_OK) {
        (void)snprintf(result, sizeof result, "Not applied: %s.\r\n" DRIVE_KEPT, xo_err_str(rc));
    } else {
        rc = xoapp_commit(&seq);
        if (rc == XO_OK) {
            (void)snprintf(result, sizeof result, "Applied and saved as configuration %lu.\r\n",
                           (unsigned long)seq);
        } else {
            (void)snprintf(result, sizeof result,
                           "Applied but not saved: %s.\r\nThe previous configuration returns at the next restart.\r\n",
                           xo_err_str(rc));
        }
    }
    ESP_LOGI(TAG, "config drive: %s", (rc == XO_OK) ? "applied and saved" : xo_err_str(rc));
    drive_publish(result);
}
#endif

static void app_task(void *arg)
{
    (void)arg;
    boot();
#if CONFIG_XOVER_USB_CONFIG_DRIVE
    drive_publish("");
#endif
    bool web_up = false;
    bool web_err_logged = false;
    uint32_t web_tick = WEB_RETRY_TICKS; /* boot already tried once (step 6); retry at once if that failed */
    for (;;) {
        delay_ms(LOOP_MS);
        if (!lock_tx(pdMS_TO_TICKS(LOCK_WAIT_MS))) {
            continue;
        }
        fault_check();
        reclaim_retired();
        admin_sync_open();
        admin_sync_closed();
        retry_activation();
        vol_save_if_due();
        eq_tick_locked();
        (void)xSemaphoreGive(s_tx);
#if CONFIG_XOVER_USB_CONFIG_DRIVE
        drive_tick();
#endif
        web_tick++;
        /* Port 80 serves the station, the user AP (ADR 0028 decision 4, amended) and the setup network
         * (ADR 0034). V2-28: started at boot whatever the network state. The user AP is off by default,
         * and once the setup network is up no internal block is left for the server's 10 KB stack. */
        if (!web_up && web_tick >= WEB_RETRY_TICKS) {
            web_tick = 0U;
            const esp_err_t web_rc = xoweb_start();
            web_up = (web_rc == ESP_OK);
            if (!web_up && !web_err_logged) {
                web_err_logged = true;
                ESP_LOGE(TAG, "web server start failed (%s), internal free %u, largest %u",
                         esp_err_to_name(web_rc),
                         (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            }
        }
    }
}

void xoapp_run(void)
{
    /* Boot step 1 (ADR 0027): a one-shot flag set by the physical gesture or the console starts the
     * provisioning mode instead of the normal path. The mute pin is already low (app_main); nothing
     * in that mode drives it high (S2). The flag is cleared before the mode starts. */
    if (nvs_boot_init() == ESP_OK && xoprov_boot_take()) {
        xoprov_run();
    }
    /* Only the provisioning boot uses Bluetooth, and it is entered by a reboot. The normal path
     * returns the Bluetooth controller and host RAM to the heap: internal RAM is the binding
     * budget once Wi-Fi, the audio DMA and the console run (ADR 0029). */
    const esp_err_t bt_rc = esp_bt_mem_release(ESP_BT_MODE_BTDM);
    ESP_LOGI(TAG, "Bluetooth RAM released (%s), internal heap free %u", esp_err_to_name(bt_rc),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    if (xTaskCreatePinnedToCore(app_task, "xo_app", APP_TASK_STACK, NULL, APP_TASK_PRIO, NULL,
                                APP_TASK_CORE) != pdPASS) {
        ESP_LOGE(TAG, "app task create failed, outputs stay muted");
    }
    /* Returns: app_main then returns and ESP-IDF deletes the main task, which gives its stack back to
     * internal RAM (the setup network task needs it, ADR 0034; board finding 2026-12-04). */
}
