# APP layer (ADR 0023). xomute.c is pure C and host-tested via xoapp_pure.
idf_component_register(
    SRCS "xomute.c"
    INCLUDE_DIRS "include"
    REQUIRES dspchain
)
