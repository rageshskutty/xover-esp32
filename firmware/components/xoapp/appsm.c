#include "appsm.h"

#include <stddef.h>

static const char *const STATE_NAMES[] = {
    "BOOT", "UNPROVISIONED", "NO_CONFIG", "MUTED", "RUN", "APPLYING", "ADMIN", "FAULT"
};
#define STATE_COUNT (sizeof(STATE_NAMES) / sizeof(STATE_NAMES[0]))

void appsm_init(appsm_t *sm)
{
    if (sm == NULL) {
        return;
    }
    sm->state = APP_BOOT;
    sm->before_tx = APP_BOOT;
    sm->tx = APPSM_TX_NONE;
    sm->prot_ok = false;
    sm->have_last_commit = false;
    sm->last_commit_ms = 0U;
}

const char *appsm_state_str(appsm_state_t s)
{
    if ((unsigned)s >= STATE_COUNT) {
        return "UNKNOWN";
    }
    return STATE_NAMES[s];
}

static bool admin_open_allowed(appsm_state_t s)
{
    return s == APP_UNPROVISIONED || s == APP_NO_CONFIG || s == APP_MUTED ||
           s == APP_RUN || s == APP_APPLYING;
}

static appsm_err_t boot_event(appsm_t *sm, appsm_event_t ev)
{
    switch (ev) {
    case APPSM_EV_PROT_NONE:
        sm->state = APP_UNPROVISIONED;
        return APPSM_OK;
    case APPSM_EV_PROT_OK:
        sm->prot_ok = true;
        return APPSM_OK;
    case APPSM_EV_CFG_NONE:
    case APPSM_EV_CFG_INVALID:
        if (!sm->prot_ok) {
            return APPSM_E_STATE;
        }
        sm->state = APP_NO_CONFIG;
        return APPSM_OK;
    case APPSM_EV_CFG_OK:
        if (!sm->prot_ok) {
            return APPSM_E_STATE;
        }
        sm->state = APP_MUTED;
        return APPSM_OK;
    default:
        return APPSM_E_STATE;
    }
}

appsm_err_t appsm_event(appsm_t *sm, appsm_event_t ev)
{
    if (sm == NULL || (unsigned)ev > (unsigned)APPSM_EV_FAULT) {
        return APPSM_E_PARAM;
    }
    if (ev == APPSM_EV_FAULT) {
        sm->state = APP_FAULT;
        return APPSM_OK;
    }
    if (sm->state == APP_FAULT) {
        return APPSM_E_STATE;
    }
    if (sm->state == APP_BOOT) {
        return boot_event(sm, ev);
    }
    if (ev == APPSM_EV_ACTIVATE_ACK && sm->state == APP_MUTED) {
        sm->state = APP_RUN;
        return APPSM_OK;
    }
    if (ev == APPSM_EV_ACTIVATE_TIMEOUT && (sm->state == APP_MUTED || sm->state == APP_APPLYING)) {
        sm->state = APP_FAULT;
        return APPSM_OK;
    }
    if (ev == APPSM_EV_ADMIN_OPEN && admin_open_allowed(sm->state)) {
        if (sm->tx == APPSM_TX_APPLY || sm->tx == APPSM_TX_COMMIT) {
            sm->tx = APPSM_TX_NONE;
        }
        sm->state = APP_ADMIN;
        return APPSM_OK;
    }
    if (ev == APPSM_EV_ADMIN_CLOSED && sm->state == APP_ADMIN) {
        sm->state = APP_BOOT;
        sm->prot_ok = false;
        return APPSM_OK;
    }
    return APPSM_E_STATE;
}

static bool tx_valid(appsm_tx_t tx)
{
    return tx == APPSM_TX_APPLY || tx == APPSM_TX_COMMIT || tx == APPSM_TX_ADMIN_COMMIT;
}

static bool tx_state_allowed(appsm_tx_t tx, appsm_state_t s)
{
    switch (tx) {
    case APPSM_TX_APPLY:
        return s == APP_RUN || s == APP_MUTED || s == APP_NO_CONFIG;
    case APPSM_TX_COMMIT:
        return s == APP_RUN || s == APP_MUTED;
    case APPSM_TX_ADMIN_COMMIT:
        return s == APP_ADMIN;
    default:
        return false;
    }
}

appsm_err_t appsm_tx_begin(appsm_t *sm, appsm_tx_t tx, uint32_t now_ms)
{
    if (sm == NULL || !tx_valid(tx)) {
        return APPSM_E_PARAM;
    }
    if (sm->tx != APPSM_TX_NONE || sm->state == APP_FAULT) {
        return APPSM_E_BUSY;
    }
    if (!tx_state_allowed(tx, sm->state)) {
        return APPSM_E_STATE;
    }
    if (tx == APPSM_TX_COMMIT && sm->have_last_commit &&
        (uint32_t)(now_ms - sm->last_commit_ms) < APPSM_COMMIT_MIN_INTERVAL_MS) {
        return APPSM_E_BUSY;
    }
    if (tx == APPSM_TX_APPLY) {
        sm->before_tx = sm->state;
        sm->state = APP_APPLYING;
    }
    sm->tx = tx;
    return APPSM_OK;
}

static bool outcome_valid(appsm_tx_t tx, appsm_outcome_t out)
{
    switch (tx) {
    case APPSM_TX_APPLY:
        return out == APPSM_OUT_REJECTED || out == APPSM_OUT_ACKED || out == APPSM_OUT_TIMEOUT;
    case APPSM_TX_COMMIT:
    case APPSM_TX_ADMIN_COMMIT:
        return out == APPSM_OUT_DONE || out == APPSM_OUT_FAILED;
    default:
        return false;
    }
}

appsm_err_t appsm_tx_end(appsm_t *sm, appsm_tx_t tx, appsm_outcome_t out, uint32_t now_ms)
{
    if (sm == NULL || !tx_valid(tx)) {
        return APPSM_E_PARAM;
    }
    if (sm->tx != tx) {
        return APPSM_E_STATE;
    }
    sm->tx = APPSM_TX_NONE;
    if (!outcome_valid(tx, out)) {
        return APPSM_E_PARAM;
    }
    if (tx == APPSM_TX_COMMIT && out == APPSM_OUT_DONE) {
        sm->last_commit_ms = now_ms;
        sm->have_last_commit = true;
    }
    if (tx == APPSM_TX_APPLY && sm->state == APP_APPLYING) {
        if (out == APPSM_OUT_REJECTED) {
            sm->state = sm->before_tx;
        } else if (out == APPSM_OUT_ACKED) {
            sm->state = APP_RUN;
        } else {
            sm->state = APP_FAULT;
        }
    }
    return APPSM_OK;
}
