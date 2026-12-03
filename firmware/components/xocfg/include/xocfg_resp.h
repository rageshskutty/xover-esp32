#ifndef XOCFG_RESP_H
#define XOCFG_RESP_H

/* V1-26 RESP-API (ADR 0023 D8): static magnitude bound of one output as JSON. Core 0 only. */
#include <stddef.h>
#include "xocfg.h"

/* JSON {"id":"<id>","f_hz":[983 numbers %.6g],"db":[983 numbers %.3f]} for the output with
 * that id in cand. Returns length, 0 if id unknown or cap too small (needs about 20 KB). */
size_t xocfg_response_json(const xocfg_candidate_t *cand, const char *id, char *out, size_t cap);

#endif /* XOCFG_RESP_H */
