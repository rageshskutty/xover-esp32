# dspchain (ADR 0019) and its JSON parser (ADR 0020). *_rt.c run in the DSP
# task; dspchain_design.c, dspchain_build.c and dspchain_cfg.c run on core 0.
idf_component_register(
    SRCS "dspchain_design.c" "dspchain_build.c" "dspchain_rt.c"
         "dspengine_rt.c" "dspchain_cfg.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "." "../dspblocks/internal"
    REQUIRES dspblocks
    PRIV_REQUIRES cjson
    LDFRAGMENTS "rt_iram.lf"
)
