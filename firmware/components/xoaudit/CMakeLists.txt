# AUDIT (ADR 0023 D12): bounded event log ring logic. Pure C; the NVS backend is V1-16.
idf_component_register(
    SRCS "xoaudit.c"
    INCLUDE_DIRS "include"
)
