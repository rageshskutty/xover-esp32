#ifndef USEREQ_H
#define USEREQ_H

/*
 * usereq: listener EQ design (V2-07c, ADR 0037). Core 0 only, double precision (R4).
 * Turns the listener's settings (eight named characters, Sub level and three parametric bands,
 * docs/requirements.md "Listener EQ", questions.md Q26 to Q29) into the dspengine_eq_t that
 * dspengine_set_eq hands to the DSP task. No ESP-IDF includes.
 */

#include <stdbool.h>
#include <stdint.h>

#include "dspchain.h"
#include "dspprot_static.h"

#define USEREQ_N_CHARS       8U
#define USEREQ_N_PEQ         3U
#define USEREQ_STEP_MIN      (-2)  /* -6 dB */
#define USEREQ_STEP_MAX      2     /* +3 dB */
#define USEREQ_SUB_OFF       (-3)  /* Sub level Off: the sub slots ramp to 0 */
#define USEREQ_SUB_MAX       2     /* +3 dB */
#define USEREQ_PEQ_F_MIN_HZ  20.0
#define USEREQ_PEQ_F_MAX_HZ  20000.0
#define USEREQ_PEQ_Q_MIN     0.5
#define USEREQ_PEQ_Q_MAX     4.0
#define USEREQ_PEQ_GAIN_MIN_DB (-6.0)
#define USEREQ_PEQ_GAIN_MAX_DB 3.0
#define USEREQ_PEQ_GAIN_STEP_DB 0.5
#define USEREQ_PEAK_MAX_DB   3.0   /* neighbour limit on the combined curve (Q26) */
/* Float32 coefficients put a lone +3 dB filter a few 1e-5 dB over 3 dB; the limit ignores that much.
 * The pre-volume always uses the exact peak, so the 0 dB rule has no tolerance. */
#define USEREQ_PEAK_TOL_DB   0.001

#if (USEREQ_N_CHARS + USEREQ_N_PEQ) != DSPENGINE_EQ_SECTIONS
#error "usereq sections must match DSPENGINE_EQ_SECTIONS"
#endif

typedef enum {
    USEREQ_OK = 0,
    USEREQ_E_PARAM,   /* NULL pointer, sub_mask with bits >= DSPCHAIN_NUM_SLOTS */
    USEREQ_E_RANGE,   /* a setting outside its documented range */
    USEREQ_E_DESIGN   /* a designer failed (not expected for in-range settings) */
} usereq_err_t;

/* Section order in dspengine_eq_t.sos: the characters in this order, then the parametric bands. */
typedef enum {
    USEREQ_RUMBLE = 0, /* low shelf 40 Hz */
    USEREQ_PUNCH,      /* peak 60 Hz */
    USEREQ_BODY,       /* peak 150 Hz */
    USEREQ_BOXINESS,   /* peak 350 Hz */
    USEREQ_MIDS,       /* peak 900 Hz */
    USEREQ_PRESENCE,   /* peak 2.5 kHz */
    USEREQ_SIBILANCE,  /* peak 6.5 kHz */
    USEREQ_AIR         /* high shelf 10 kHz */
} usereq_char_t;

typedef struct {
    bool on;          /* off: the band is an identity section */
    double f_hz;      /* [USEREQ_PEQ_F_MIN_HZ, USEREQ_PEQ_F_MAX_HZ] */
    double q;         /* [USEREQ_PEQ_Q_MIN, USEREQ_PEQ_Q_MAX] */
    double gain_db;   /* [-6, +3], a multiple of 0.5 */
} usereq_peq_t;

typedef struct {
    bool eq_on;                        /* off: characters and bands bypassed, Sub level kept */
    int8_t step[USEREQ_N_CHARS];       /* USEREQ_STEP_MIN..MAX: -6, -3, 0, +1.5, +3 dB */
    int8_t sub_step;                   /* USEREQ_SUB_OFF..MAX: Off, -6, -3, 0, +1.5, +3 dB */
    usereq_peq_t peq[USEREQ_N_PEQ];    /* checked even while off, so a stored value is always valid */
} usereq_settings_t;

typedef struct {
    double peak_db;     /* max(0, highest point of the combined curve on the protection grid,
                         * 20 Hz to Nyquist), <= USEREQ_PEAK_MAX_DB */
    double prevol_db;   /* -max(0, peak_db + max(0, sub_db)), <= 0 */
    double boost_scale; /* (0, 1]: factor the neighbour limit applied to every boost */
} usereq_info_t;

/* Caller-owned scratch (about 16 KB, may live in PSRAM: core 0 only). usereq_work_init once. */
typedef struct {
    double phi[DSPPROT_STATIC_GRID_POINTS];    /* sin^2(pi f / fs) on the protection grid */
    double fixed2[DSPPROT_STATIC_GRID_POINTS]; /* |H|^2 of the sections the limit does not scale */
    uint32_t ready;
} usereq_work_t;

void usereq_work_init(usereq_work_t *w);
/* Flat: EQ on, every step 0, Sub level 0 dB, bands off at 1 kHz, Q 1, 0 dB. */
void usereq_settings_flat(usereq_settings_t *s);
/* Step to dB: USEREQ_STEP_MIN..MAX -> -6, -3, 0, 1.5, 3. Out of range -> 0. */
double usereq_step_db(int8_t step);

/* All-or-nothing: on error *out and *info are untouched. sub_mask: the slots that are subwoofers
 * (they get the Sub level). info may be NULL. */
usereq_err_t usereq_design(const usereq_settings_t *s, uint32_t sub_mask, usereq_work_t *w,
                           dspengine_eq_t *out, usereq_info_t *info);

#endif /* USEREQ_H */
