# usereq (ADR 0037): listener EQ design, core 0 only, double precision (R4).
idf_component_register(
    SRCS "usereq.c"
    INCLUDE_DIRS "include"
    REQUIRES dspblocks dspchain dspprot
)
