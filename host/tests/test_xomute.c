/*
 * MUTE-POLICY host test (ADR 0023 D4): exhaustive check of the DAC mute pin
 * predicate over 2^5 boolean inputs x 5 engine states.
 */
#include <stdbool.h>
#include <stdio.h>

#include "dspchain.h"
#include "xomute.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define N_BOOL_COMBOS 32U
#define N_STATES 5U

static bool expected_high(const xomute_in_t *in)
{
    const bool base = in->prot_loaded && in->cfg_valid && !in->admin_mute && !in->fault;
    const bool state_ok = (in->engine == DSPENGINE_RAMP_UP) ||
                          (in->engine == DSPENGINE_RUN) ||
                          (in->engine == DSPENGINE_RAMP_DOWN) ||
                          (in->engine == DSPENGINE_MUTED && in->activating);
    return base && state_ok;
}

static xomute_in_t make_in(unsigned bits, dspengine_state_t engine)
{
    xomute_in_t in;
    in.prot_loaded = (bits & 1U) != 0U;
    in.cfg_valid = (bits & 2U) != 0U;
    in.activating = (bits & 4U) != 0U;
    in.admin_mute = (bits & 8U) != 0U;
    in.fault = (bits & 16U) != 0U;
    in.engine = engine;
    return in;
}

int main(void)
{
    const dspengine_state_t states[N_STATES] = {
        DSPENGINE_MUTED, DSPENGINE_RAMP_UP, DSPENGINE_RUN,
        DSPENGINE_RAMP_DOWN, DSPENGINE_FAULT
    };
    unsigned n_true = 0U;
    unsigned n_true_not_activating = 0U;
    unsigned n_true_activating = 0U;

    for (unsigned bits = 0U; bits < N_BOOL_COMBOS; bits++) {
        for (unsigned s = 0U; s < N_STATES; s++) {
            const xomute_in_t in = make_in(bits, states[s]);
            const bool got = xomute_pin_high(&in);
            CHECK(got == expected_high(&in));
            if (got) {
                n_true++;
                if (in.activating) {
                    n_true_activating++;
                } else {
                    n_true_not_activating++;
                }
            }
        }
    }
    CHECK(n_true == 7U);
    CHECK(n_true_not_activating == 3U);
    CHECK(n_true_activating == 4U);

    /* The seven true cases, explicitly: prot_loaded and cfg_valid set,
     * admin_mute and fault clear. */
    CHECK(xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_RAMP_UP, false, false, false}));
    CHECK(xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_RUN, false, false, false}));
    CHECK(xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_RAMP_DOWN, false, false, false}));
    CHECK(xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_RAMP_UP, true, false, false}));
    CHECK(xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_RUN, true, false, false}));
    CHECK(xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_RAMP_DOWN, true, false, false}));
    CHECK(xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_MUTED, true, false, false}));

    /* MUTED without activation stays low. */
    CHECK(!xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_MUTED, false, false, false}));
    /* FAULT engine state is always low, even with everything else set. */
    CHECK(!xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_FAULT, true, false, false}));
    /* Missing protection record, invalid config, admin mute or latched fault. */
    CHECK(!xomute_pin_high(&(xomute_in_t){false, true, DSPENGINE_RUN, false, false, false}));
    CHECK(!xomute_pin_high(&(xomute_in_t){true, false, DSPENGINE_RUN, false, false, false}));
    CHECK(!xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_RUN, false, true, false}));
    CHECK(!xomute_pin_high(&(xomute_in_t){true, true, DSPENGINE_RUN, false, false, true}));

    /* NULL input gives false. */
    CHECK(!xomute_pin_high(NULL));

    printf("PASS: test_xomute\n");
    return 0;
}
