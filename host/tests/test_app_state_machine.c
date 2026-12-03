#include "appsm.h"

#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static int to_run(appsm_t *sm)
{
    appsm_init(sm);
    CHECK(appsm_event(sm, APPSM_EV_PROT_OK) == APPSM_OK);
    CHECK(appsm_event(sm, APPSM_EV_CFG_OK) == APPSM_OK);
    CHECK(appsm_event(sm, APPSM_EV_ACTIVATE_ACK) == APPSM_OK);
    CHECK(sm->state == APP_RUN);
    return 0;
}

int main(void)
{
    appsm_t sm;

    /* 1 */
    appsm_init(&sm);
    CHECK(sm.state == APP_BOOT && sm.tx == APPSM_TX_NONE);
    CHECK(strcmp(appsm_state_str(APP_BOOT), "BOOT") == 0);
    CHECK(strcmp(appsm_state_str(APP_UNPROVISIONED), "UNPROVISIONED") == 0);
    CHECK(strcmp(appsm_state_str(APP_NO_CONFIG), "NO_CONFIG") == 0);
    CHECK(strcmp(appsm_state_str(APP_MUTED), "MUTED") == 0);
    CHECK(strcmp(appsm_state_str(APP_RUN), "RUN") == 0);
    CHECK(strcmp(appsm_state_str(APP_APPLYING), "APPLYING") == 0);
    CHECK(strcmp(appsm_state_str(APP_ADMIN), "ADMIN") == 0);
    CHECK(strcmp(appsm_state_str(APP_FAULT), "FAULT") == 0);

    /* 2 */
    CHECK(appsm_event(&sm, APPSM_EV_PROT_NONE) == APPSM_OK && sm.state == APP_UNPROVISIONED);
    CHECK(appsm_event(&sm, APPSM_EV_CFG_OK) == APPSM_E_STATE);

    /* 3 */
    appsm_init(&sm);
    CHECK(appsm_event(&sm, APPSM_EV_CFG_OK) == APPSM_E_STATE && sm.state == APP_BOOT);
    CHECK(appsm_event(&sm, APPSM_EV_PROT_OK) == APPSM_OK && sm.state == APP_BOOT && sm.prot_ok);
    CHECK(appsm_event(&sm, APPSM_EV_CFG_OK) == APPSM_OK && sm.state == APP_MUTED);
    CHECK(appsm_event(&sm, APPSM_EV_ACTIVATE_ACK) == APPSM_OK && sm.state == APP_RUN);

    /* 4 */
    appsm_init(&sm);
    CHECK(appsm_event(&sm, APPSM_EV_PROT_OK) == APPSM_OK);
    CHECK(appsm_event(&sm, APPSM_EV_CFG_INVALID) == APPSM_OK && sm.state == APP_NO_CONFIG);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_APPLY, 0U) == APPSM_OK && sm.state == APP_APPLYING);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_APPLY, 0U) == APPSM_E_BUSY);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 0U) == APPSM_E_BUSY);
    CHECK(appsm_tx_end(&sm, APPSM_TX_APPLY, APPSM_OUT_REJECTED, 0U) == APPSM_OK);
    CHECK(sm.state == APP_NO_CONFIG && sm.tx == APPSM_TX_NONE);

    /* 5 */
    CHECK(to_run(&sm) == 0);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_APPLY, 0U) == APPSM_OK);
    CHECK(appsm_tx_end(&sm, APPSM_TX_APPLY, APPSM_OUT_ACKED, 0U) == APPSM_OK && sm.state == APP_RUN);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_APPLY, 0U) == APPSM_OK);
    CHECK(appsm_tx_end(&sm, APPSM_TX_APPLY, APPSM_OUT_TIMEOUT, 0U) == APPSM_OK && sm.state == APP_FAULT);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_APPLY, 0U) == APPSM_E_BUSY);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 0U) == APPSM_E_BUSY);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_ADMIN_COMMIT, 0U) == APPSM_E_BUSY);
    CHECK(appsm_event(&sm, APPSM_EV_ADMIN_OPEN) == APPSM_E_STATE && sm.state == APP_FAULT);

    /* 6 */
    CHECK(to_run(&sm) == 0);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 0U) == APPSM_OK);
    CHECK(appsm_tx_end(&sm, APPSM_TX_COMMIT, APPSM_OUT_DONE, 100U) == APPSM_OK);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 5000U) == APPSM_E_BUSY);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 10100U) == APPSM_OK);
    CHECK(appsm_tx_end(&sm, APPSM_TX_COMMIT, APPSM_OUT_FAILED, 10200U) == APPSM_OK);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 10300U) == APPSM_OK);
    CHECK(appsm_tx_end(&sm, APPSM_TX_COMMIT, APPSM_OUT_FAILED, 10400U) == APPSM_OK);

    CHECK(to_run(&sm) == 0);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 0xFFFFF000U) == APPSM_OK);
    CHECK(appsm_tx_end(&sm, APPSM_TX_COMMIT, APPSM_OUT_DONE, 0xFFFFF000U) == APPSM_OK);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 0x00001000U) == APPSM_E_BUSY);
    CHECK(appsm_tx_begin(&sm, APPSM_TX_COMMIT, 0x00002000U + 6000U) == APPSM_OK);

    puts("PASS: test_app_state_machine");
    return 0;
}
