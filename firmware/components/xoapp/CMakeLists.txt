# xoapp (ADR 0023): application layer. appsm.c and xomute.c are pure C.
idf_component_register(
    SRCS "appsm.c" "xomute.c"
    INCLUDE_DIRS "include"
    REQUIRES dspchain
)
