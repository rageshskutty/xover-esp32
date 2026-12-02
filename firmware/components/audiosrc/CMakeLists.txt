idf_component_register(
    SRCS "audiosrc.c" "audiosrc_ring.c"
    INCLUDE_DIRS "include" "internal"
    PRIV_REQUIRES tdmout
)
