#include "xomute.h"

bool xomute_pin_high(const xomute_in_t *in)
{
    if (in == NULL) {
        return false;
    }
    const bool base = in->prot_loaded && in->cfg_valid && !in->admin_mute && !in->fault;
    const bool engine_ok = (in->engine == DSPENGINE_RAMP_UP) ||
                           (in->engine == DSPENGINE_RUN) ||
                           (in->engine == DSPENGINE_RAMP_DOWN) ||
                           (in->engine == DSPENGINE_MUTED && in->activating);
    return base && engine_ok;
}
