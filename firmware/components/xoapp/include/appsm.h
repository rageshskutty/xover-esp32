#ifndef APPSM_H
#define APPSM_H

/* Application state machine and transaction gate (ADR 0023 D6, ADR 0011). Pure C, no ESP-IDF. */
#include <stdbool.h>
#include <stdint.h>
#define APPSM_COMMIT_MIN_INTERVAL_MS 10000U   /* ADR 0023 D6 */
typedef enum { APP_BOOT = 0, APP_UNPROVISIONED, APP_NO_CONFIG, APP_MUTED, APP_RUN,
               APP_APPLYING, APP_ADMIN, APP_FAULT } appsm_state_t;
typedef enum { APPSM_EV_PROT_NONE = 0, APPSM_EV_PROT_OK, APPSM_EV_CFG_NONE, APPSM_EV_CFG_INVALID,
               APPSM_EV_CFG_OK, APPSM_EV_ACTIVATE_ACK, APPSM_EV_ACTIVATE_TIMEOUT,
               APPSM_EV_ADMIN_OPEN, APPSM_EV_ADMIN_CLOSED, APPSM_EV_FAULT } appsm_event_t;
typedef enum { APPSM_TX_NONE = 0, APPSM_TX_APPLY, APPSM_TX_COMMIT, APPSM_TX_ADMIN_COMMIT } appsm_tx_t;
typedef enum { APPSM_OUT_REJECTED = 0, APPSM_OUT_ACKED, APPSM_OUT_TIMEOUT, APPSM_OUT_DONE,
               APPSM_OUT_FAILED } appsm_outcome_t;
typedef enum { APPSM_OK = 0, APPSM_E_PARAM, APPSM_E_STATE, APPSM_E_BUSY } appsm_err_t;
typedef struct {
    appsm_state_t state;
    appsm_state_t before_tx;   /* state to return to on APPLY rejected */
    appsm_tx_t tx;             /* active transaction, NONE if the gate is free */
    bool prot_ok;
    bool have_last_commit;
    uint32_t last_commit_ms;
} appsm_t;
void appsm_init(appsm_t *sm);                                   /* BOOT, gate free */
appsm_err_t appsm_event(appsm_t *sm, appsm_event_t ev);
appsm_err_t appsm_tx_begin(appsm_t *sm, appsm_tx_t tx, uint32_t now_ms);
appsm_err_t appsm_tx_end(appsm_t *sm, appsm_tx_t tx, appsm_outcome_t out, uint32_t now_ms);
const char *appsm_state_str(appsm_state_t s);  /* "BOOT","UNPROVISIONED","NO_CONFIG","MUTED","RUN","APPLYING","ADMIN","FAULT" */

#endif
