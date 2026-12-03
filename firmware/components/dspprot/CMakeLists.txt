# dspprot (ADR 0021): output protection DSP of ADR 0014 section 3.
# dspprot_rt.c runs in the DSP task; dspprot_build.c and dspprot_cfg.c run on core 0.
idf_component_register(
    SRCS "dspprot_build.c" "dspprot_rt.c" "dspprot_cfg.c" "dspprot_static.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES dspblocks dspchain
    PRIV_REQUIRES cjson
    LDFRAGMENTS "rt_iram.lf"
)
