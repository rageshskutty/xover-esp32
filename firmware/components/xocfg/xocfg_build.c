/* V1-13 CFG-BUILD: two chain arenas, one dedicated protection instance (ADR 0025). Core 0 only. */
#include "xocfg_build.h"

static xo_err_t map_chain(dspchain_err_t e)
{
    switch (e) {
    case DSPCHAIN_OK:         return XO_OK;
    case DSPCHAIN_E_RANGE:    return XO_E_RANGE;
    case DSPCHAIN_E_UNSTABLE: return XO_E_UNSTABLE;
    case DSPCHAIN_E_NOMEM:    return XO_E_NOMEM;
    default:                  return XO_E_PARAM;
    }
}

static xo_err_t map_prot(dspprot_err_t e)
{
    switch (e) {
    case DSPPROT_OK:         return XO_OK;
    case DSPPROT_E_RANGE:    return XO_E_RANGE;
    case DSPPROT_E_UNSTABLE: return XO_E_UNSTABLE;
    case DSPPROT_E_NOMEM:    return XO_E_NOMEM;
    default:                 return XO_E_PARAM;
    }
}

void xocfg_arenas_init(xocfg_arenas_t *a)
{
    if (a == NULL) {
        return;
    }
    for (uint8_t i = 0U; i < XOCFG_ARENAS; ++i) {
        a->chain[i] = NULL;
        a->busy[i] = false;
    }
    a->prot = NULL;
}

static xo_err_t build_into(xocfg_arenas_t *a, uint8_t i, const xocfg_candidate_t *cand)
{
    dspchain_t *chain = NULL;
    size_t used = 0U;
    const xo_err_t rc = map_chain(dspchain_build(&cand->chain, (uint8_t *)a->mem[i], XOCFG_ARENA_BYTES,
                                                 &chain, &used));
    if (rc != XO_OK) {
        return rc;
    }
    a->chain[i] = chain;
    return XO_OK;
}

xo_err_t xocfg_build_protect(xocfg_arenas_t *a, const xocfg_candidate_t *cand)
{
    if (a == NULL || cand == NULL) {
        return XO_E_PARAM;
    }
    dspprot_t *prot = NULL;
    size_t used = 0U;
    const xo_err_t rc = map_prot(dspprot_build(&cand->prot, a->prot_mem, XOCFG_PROT_BYTES, &prot, &used));
    if (rc != XO_OK) {
        return rc;
    }
    a->prot = prot;
    return XO_OK;
}

xo_err_t xocfg_build(xocfg_arenas_t *a, const xocfg_candidate_t *cand, uint8_t *idx)
{
    if (a == NULL || cand == NULL || idx == NULL) {
        return XO_E_PARAM;
    }
    for (uint8_t i = 0U; i < XOCFG_ARENAS; ++i) {
        if (a->busy[i]) {
            continue;
        }
        const xo_err_t rc = build_into(a, i, cand);
        if (rc != XO_OK) {
            a->chain[i] = NULL;
            return rc;
        }
        a->busy[i] = true;
        *idx = i;
        return XO_OK;
    }
    return XO_E_BUSY;
}

xo_err_t xocfg_install_protect(const xocfg_arenas_t *a, dspengine_t *e)
{
    if (a == NULL || e == NULL || a->prot == NULL) {
        return XO_E_PARAM;
    }
    float ceil_lin[DSPCHAIN_NUM_SLOTS];
    if (dspprot_ceilings(a->prot, ceil_lin) != DSPPROT_OK) {
        return XO_E_PARAM;
    }
    /* The engine primes the hook's lookahead before every ramp-up (ADR 0026). */
    const dspchain_err_t rc = dspengine_set_protect(e, dspprot_process, a->prot,
                                                    dspprot_slot_mask(a->prot), ceil_lin,
                                                    XOVER_LIMITER_LOOKAHEAD_SAMPLES);
    if (rc == DSPCHAIN_E_STATE) {
        return XO_E_BUSY;
    }
    return (rc == DSPCHAIN_OK) ? XO_OK : XO_E_PARAM;
}

xo_err_t xocfg_release(xocfg_arenas_t *a, const dspchain_t *r)
{
    if (a == NULL || r == NULL) {
        return XO_E_PARAM;
    }
    for (uint8_t i = 0U; i < XOCFG_ARENAS; ++i) {
        if (a->busy[i] && a->chain[i] == r) {
            a->busy[i] = false;
            a->chain[i] = NULL;
            return XO_OK;
        }
    }
    return XO_E_PARAM;
}

xo_err_t xocfg_discard(xocfg_arenas_t *a, uint8_t idx)
{
    if (a == NULL || idx >= XOCFG_ARENAS || !a->busy[idx]) {
        return XO_E_PARAM;
    }
    a->busy[idx] = false;
    a->chain[idx] = NULL;
    return XO_OK;
}
