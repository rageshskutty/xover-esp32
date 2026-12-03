idf_component_register(
    SRCS "audiosrc.c" "audiosrc_ring.c" "audiosrc_tone.c"
    INCLUDE_DIRS "include" "internal"
    PRIV_REQUIRES tdmout
    LDFRAGMENTS "rt_iram.lf"
)
