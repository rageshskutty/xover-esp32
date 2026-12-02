#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#include "dspchain.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

#define QB 0.7071067811865476

static void base_cfg(dspchain_cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->n_inputs = 2;
    c->inputs[0] = 0; /* L */
    c->inputs[1] = 1; /* R */
    c->n_pre = 0;
    c->n_outputs = 2;

    c->out[0].slot = 0;
    c->out[0].n_in = 1;
    c->out[0].in[0].channel = 0;
    c->out[0].in[0].weight = 1.0;
    c->out[0].n_filters = 0;
    c->out[0].gain_db = 0.0;
    c->out[0].polarity = 1;
    c->out[0].delay_samples = 0;

    c->out[1].slot = 4;
    c->out[1].n_in = 2;
    c->out[1].in[0].channel = 0;
    c->out[1].in[0].weight = 0.5;
    c->out[1].in[1].channel = 1;
    c->out[1].in[1].weight = 0.5;
    c->out[1].n_filters = 1;
    c->out[1].filters[0].type = DSPCHAIN_F_LP2;
    c->out[1].filters[0].f_hz = 80.0;
    c->out[1].filters[0].q = QB;
    c->out[1].filters[0].gain_db = 0.0;
    c->out[1].gain_db = 0.0;
    c->out[1].polarity = 1;
    c->out[1].delay_samples = 0;
}

static void simple_out(dspchain_out_cfg_t *o, uint8_t slot)
{
    memset(o, 0, sizeof(*o));
    o->slot = slot;
    o->n_in = 1;
    o->in[0].channel = 0;
    o->in[0].weight = 1.0;
    o->n_filters = 0;
    o->gain_db = 0.0;
    o->polarity = 1;
    o->delay_samples = 0;
}

static int expect_code(const dspchain_cfg_t *c, dspchain_err_t want,
                       uint8_t *arena, size_t arena_sz)
{
    size_t sz = 0;
    dspchain_t *ch = NULL;
    size_t u = 0;
    if (dspchain_size(c, &sz) != want) {
        return 1;
    }
    if (dspchain_build(c, arena, arena_sz, &ch, &u) != want) {
        return 1;
    }
    if (want != DSPCHAIN_OK && (ch != NULL || u != 0U)) {
        return 1;
    }
    return 0;
}

#define EXPECT(c, code) CHECK(expect_code(&(c), (code), arena, sizeof(arena)) == 0)

int main(void)
{
    static _Alignas(8) uint8_t arena[65536];
    dspchain_cfg_t cfg;
    size_t sz = 0;
    size_t used = 0;
    dspchain_t *chain = NULL;

    /* ---- base valid cfg ---- */
    base_cfg(&cfg);
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_OK);
    CHECK(sz > 0);
    CHECK(dspchain_build(&cfg, arena, sizeof(arena), &chain, &used) == DSPCHAIN_OK);
    CHECK(chain != NULL);
    CHECK(used == sz);
    CHECK(chain == (dspchain_t *)arena);
    CHECK(dspchain_slot_mask(chain) == 0x11U);
    CHECK(dspchain_section_count(chain) == 1U);

    /* ---- slot_mask for slots {0,2,5} = 0x25 ---- */
    {
        dspchain_cfg_t c2;
        memset(&c2, 0, sizeof(c2));
        c2.n_inputs = 2;
        c2.inputs[0] = 0;
        c2.inputs[1] = 1;
        c2.n_outputs = 3;
        simple_out(&c2.out[0], 0);
        simple_out(&c2.out[1], 2);
        simple_out(&c2.out[2], 5);
        size_t s2 = 0;
        CHECK(dspchain_size(&c2, &s2) == DSPCHAIN_OK);
        size_t u2 = 0;
        dspchain_t *ch2 = NULL;
        CHECK(dspchain_build(&c2, arena, sizeof(arena), &ch2, &u2) == DSPCHAIN_OK);
        CHECK(dspchain_slot_mask(ch2) == 0x25U);
    }

    /* ---- NULL args ---- */
    CHECK(dspchain_size(NULL, &sz) == DSPCHAIN_E_PARAM);
    base_cfg(&cfg);
    CHECK(dspchain_size(&cfg, NULL) == DSPCHAIN_E_PARAM);
    {
        dspchain_t *ch = NULL;
        size_t u = 0;
        CHECK(dspchain_build(NULL, arena, sizeof(arena), &ch, &u) == DSPCHAIN_E_PARAM);
        CHECK(dspchain_build(&cfg, arena, sizeof(arena), NULL, &u) == DSPCHAIN_E_PARAM);
        CHECK(dspchain_build(&cfg, arena, sizeof(arena), &ch, NULL) == DSPCHAIN_E_PARAM);
    }

    /* ---- reject: n_inputs 0 ---- */
    base_cfg(&cfg);
    cfg.n_inputs = 0;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_PARAM);

    /* ---- reject: dup input ---- */
    base_cfg(&cfg);
    cfg.inputs[1] = cfg.inputs[0];
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_PARAM);

    /* ---- reject: undeclared pre channel ---- */
    base_cfg(&cfg);
    cfg.n_pre = 1;
    cfg.pre[0].channel = 2;
    cfg.pre[0].n = 0;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_PARAM);

    /* ---- reject: undeclared mix channel ---- */
    base_cfg(&cfg);
    cfg.out[0].in[0].channel = 2;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_PARAM);

    /* ---- reject: dup slot ---- */
    base_cfg(&cfg);
    cfg.out[1].slot = cfg.out[0].slot;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_PARAM);

    /* ---- reject: slot 6 ---- */
    base_cfg(&cfg);
    cfg.out[0].slot = 6;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_PARAM);

    /* ---- reject: weight 0 ---- */
    base_cfg(&cfg);
    cfg.out[0].in[0].weight = 0.0;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_RANGE);

    /* ---- reject: weight 4.01 ---- */
    base_cfg(&cfg);
    cfg.out[0].in[0].weight = 4.01;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_RANGE);

    /* ---- reject: weight NAN ---- */
    base_cfg(&cfg);
    cfg.out[0].in[0].weight = (double)NAN;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_RANGE);

    /* ---- reject: polarity 0 ---- */
    base_cfg(&cfg);
    cfg.out[0].polarity = 0;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_RANGE);

    /* ---- reject: delay 961 ---- */
    base_cfg(&cfg);
    cfg.out[0].delay_samples = 961;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_RANGE);

    /* ---- reject: gain_db 12.01 ---- */
    base_cfg(&cfg);
    cfg.out[0].gain_db = 12.01;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_RANGE);

    /* ---- reject: 17 filters on one list ---- */
    base_cfg(&cfg);
    cfg.out[0].n_filters = 17;
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_E_PARAM);

    /* ---- 96 filters OK, +1 pre -> E_RESOURCE ---- */
    {
        dspchain_cfg_t c;
        memset(&c, 0, sizeof(c));
        c.n_inputs = 2;
        c.inputs[0] = 0;
        c.inputs[1] = 1;
        c.n_pre = 0;
        c.n_outputs = 6;
        for (uint32_t i = 0U; i < 6U; i++) {
            c.out[i].slot = (uint8_t)i;
            c.out[i].n_in = 1;
            c.out[i].in[0].channel = 0;
            c.out[i].in[0].weight = 1.0;
            c.out[i].n_filters = 16;
            for (uint32_t k = 0U; k < 16U; k++) {
                c.out[i].filters[k].type = DSPCHAIN_F_LP2;
                c.out[i].filters[k].f_hz = 1000.0;
                c.out[i].filters[k].q = QB;
                c.out[i].filters[k].gain_db = 0.0;
            }
            c.out[i].gain_db = 0.0;
            c.out[i].polarity = 1;
            c.out[i].delay_samples = 0;
        }
        size_t s96 = 0;
        CHECK(dspchain_size(&c, &s96) == DSPCHAIN_OK);

        c.n_pre = 1;
        c.pre[0].channel = 0;
        c.pre[0].n = 1;
        c.pre[0].f[0].type = DSPCHAIN_F_LP2;
        c.pre[0].f[0].f_hz = 1000.0;
        c.pre[0].f[0].q = QB;
        c.pre[0].f[0].gain_db = 0.0;
        size_t s97 = 0;
        CHECK(dspchain_size(&c, &s97) == DSPCHAIN_E_RESOURCE);
    }

    /* ---- arena 1 byte short -> E_NOMEM ---- */
    base_cfg(&cfg);
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_OK);
    {
        dspchain_t *ch = NULL;
        size_t u = 0;
        CHECK(dspchain_build(&cfg, arena, sz - 1U, &ch, &u) == DSPCHAIN_E_NOMEM);
        CHECK(ch == NULL);
        CHECK(u == 0U);
    }

    /* ---- misaligned arena -> E_PARAM ---- */
    {
        dspchain_t *ch = NULL;
        size_t u = 0;
        CHECK(dspchain_build(&cfg, arena + 1, sizeof(arena), &ch, &u)
              == DSPCHAIN_E_PARAM);
        CHECK(ch == NULL);
        CHECK(u == 0U);
    }

    /* ---- failure leaves arena bytes unchanged ---- */
    {
        memset(arena, 0xA5, sizeof(arena));
        dspchain_cfg_t bad;
        base_cfg(&bad);
        bad.n_inputs = 0;
        dspchain_t *ch = NULL;
        size_t u = 0;
        CHECK(dspchain_build(&bad, arena, sizeof(arena), &ch, &u)
              == DSPCHAIN_E_PARAM);
        CHECK(ch == NULL);
        int ok = 1;
        for (size_t i = 0U; i < sizeof(arena); i++) {
            if (arena[i] != 0xA5) {
                ok = 0;
                break;
            }
        }
        CHECK(ok);
    }

    /* ---- size and build agree on every rejection (E_PARAM) ---- */
    base_cfg(&cfg); cfg.n_inputs = 7;           EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.inputs[1] = 6;          EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.n_pre = 2;
    cfg.pre[0].channel = 0; cfg.pre[1].channel = 0; EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.n_pre = 1; cfg.pre[0].channel = 0;
    cfg.pre[0].n = 17;                          EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.n_outputs = 0;          EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.n_outputs = 7;          EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.out[0].n_in = 0;        EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.out[0].n_in = 9;        EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.out[1].in[1].channel = 0; EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.n_inputs = 0;           EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.inputs[1] = cfg.inputs[0]; EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.out[0].in[0].channel = 2;  EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.out[1].slot = cfg.out[0].slot; EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.out[0].slot = 6;        EXPECT(cfg, DSPCHAIN_E_PARAM);
    base_cfg(&cfg); cfg.out[0].n_filters = 17;  EXPECT(cfg, DSPCHAIN_E_PARAM);

    /* ---- size and build agree on every rejection (E_RANGE) ---- */
    base_cfg(&cfg); cfg.out[0].in[0].weight = 0.0;   EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[0].in[0].weight = 4.01;  EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[0].in[0].weight = (double)NAN; EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[0].polarity = 0;         EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[0].polarity = 2;         EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[0].gain_db = 12.01;      EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[0].gain_db = -60.01;     EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[0].gain_db = (double)NAN; EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[0].delay_samples = 961;  EXPECT(cfg, DSPCHAIN_E_RANGE);
    base_cfg(&cfg); cfg.out[1].filters[0].f_hz = 19.99; EXPECT(cfg, DSPCHAIN_E_RANGE);

    /* ---- valid boundaries ---- */
    base_cfg(&cfg); cfg.out[0].gain_db = 12.0;  EXPECT(cfg, DSPCHAIN_OK);
    base_cfg(&cfg); cfg.out[0].gain_db = -60.0; EXPECT(cfg, DSPCHAIN_OK);
    base_cfg(&cfg); cfg.out[0].in[0].weight = -4.0; EXPECT(cfg, DSPCHAIN_OK);
    base_cfg(&cfg); cfg.out[0].polarity = -1;   EXPECT(cfg, DSPCHAIN_OK);
    base_cfg(&cfg); cfg.out[0].delay_samples = 960; EXPECT(cfg, DSPCHAIN_OK);

    /* ---- pre-chains ---- */
    {
        dspchain_cfg_t p;
        size_t s_base = 0;
        size_t s_empty = 0;
        size_t s_pre = 0;
        dspchain_t *ch = NULL;
        size_t u = 0;

        base_cfg(&p);
        CHECK(dspchain_size(&p, &s_base) == DSPCHAIN_OK);

        base_cfg(&p);
        p.n_pre = 1;
        p.pre[0].channel = 0;
        p.pre[0].n = 0;
        CHECK(dspchain_size(&p, &s_empty) == DSPCHAIN_OK);
        CHECK(s_empty == s_base);           /* identity pre entry is not stored */
        CHECK(dspchain_build(&p, arena, sizeof(arena), &ch, &u) == DSPCHAIN_OK);
        CHECK(dspchain_section_count(ch) == 1U);

        base_cfg(&p);
        p.n_pre = 1;
        p.pre[0].channel = 0;
        p.pre[0].n = 2;
        p.pre[0].f[0].type = DSPCHAIN_F_LP1;
        p.pre[0].f[0].f_hz = 1000.0;
        p.pre[0].f[0].q = QB;
        p.pre[0].f[1].type = DSPCHAIN_F_HP1;
        p.pre[0].f[1].f_hz = 50.0;
        p.pre[0].f[1].q = QB;
        CHECK(dspchain_size(&p, &s_pre) == DSPCHAIN_OK);
        CHECK(s_pre > s_base);
        CHECK(dspchain_build(&p, arena, sizeof(arena), &ch, &u) == DSPCHAIN_OK);
        CHECK(u == s_pre);
        CHECK(dspchain_section_count(ch) == 3U);
    }

    /* ---- delay memory: six outputs with delay 960 ---- */
    {
        dspchain_cfg_t d0;
        dspchain_cfg_t d1;
        size_t s0 = 0;
        size_t s1 = 0;
        memset(&d0, 0, sizeof(d0));
        d0.n_inputs = 1;
        d0.inputs[0] = 0;
        d0.n_outputs = 6;
        for (uint8_t i = 0U; i < 6U; i++) {
            simple_out(&d0.out[i], i);
        }
        d1 = d0;
        for (uint8_t i = 0U; i < 6U; i++) {
            d1.out[i].delay_samples = 960;
        }
        CHECK(dspchain_size(&d0, &s0) == DSPCHAIN_OK);
        CHECK(dspchain_size(&d1, &s1) == DSPCHAIN_OK);
        CHECK(s1 >= s0 + (size_t)6U * 960U * sizeof(float));
    }

    /* ---- resource check comes before filter design ---- */
    {
        dspchain_cfg_t c;
        memset(&c, 0, sizeof(c));
        c.n_inputs = 1;
        c.inputs[0] = 0;
        c.n_pre = 1;
        c.pre[0].channel = 0;
        c.pre[0].n = 1;
        c.pre[0].f[0].type = DSPCHAIN_F_LP2;
        c.pre[0].f[0].f_hz = 1.0;           /* invalid frequency */
        c.pre[0].f[0].q = QB;
        c.n_outputs = 6;
        for (uint8_t i = 0U; i < 6U; i++) {
            simple_out(&c.out[i], i);
            c.out[i].n_filters = 16;
            for (uint32_t k = 0U; k < 16U; k++) {
                c.out[i].filters[k].type = DSPCHAIN_F_PEQ;
                c.out[i].filters[k].f_hz = 1000.0;
                c.out[i].filters[k].q = 1.0;
            }
        }
        EXPECT(c, DSPCHAIN_E_RESOURCE);     /* 97 filters, one of them invalid */
    }

    /* ---- exact fit, NULL arena ---- */
    base_cfg(&cfg);
    CHECK(dspchain_size(&cfg, &sz) == DSPCHAIN_OK);
    {
        dspchain_t *ch = NULL;
        size_t u = 0;
        CHECK(dspchain_build(&cfg, arena, sz, &ch, &u) == DSPCHAIN_OK);
        CHECK(u == sz);
        CHECK(ch == (dspchain_t *)arena);
        CHECK(dspchain_build(&cfg, NULL, sz, &ch, &u) == DSPCHAIN_E_PARAM);
        CHECK(ch == NULL);
        CHECK(u == 0U);
    }

    puts("PASS: test_dspchain_build");
    return 0;
}
