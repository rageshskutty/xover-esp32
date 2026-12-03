idf_component_register(
    SRCS "dspfeed_rt.c" "dsptask_idf.c"
    INCLUDE_DIRS "include"
    REQUIRES dspchain tdmout
    PRIV_REQUIRES audiosrc freertos esp_timer log
    LDFRAGMENTS "rt_iram.lf"
)
