#ifndef XOMUTE_H
#define XOMUTE_H

#include <stdbool.h>
#include "dspchain.h"

typedef struct {
    bool prot_loaded;          /* committed protection record loaded */
    bool cfg_valid;            /* active configuration passed full validation */
    dspengine_state_t engine;  /* dspengine_state() */
    bool activating;           /* app is about to request activation (D4 unmute order) */
    bool admin_mute;           /* adminwin_idf_mute_required() */
    bool fault;                /* app FAULT latched */
} xomute_in_t;

/* true = drive XOVER_PIN_DAC_MUTE_N high (unmuted). NULL gives false. */
bool xomute_pin_high(const xomute_in_t *in);

#endif /* XOMUTE_H */
