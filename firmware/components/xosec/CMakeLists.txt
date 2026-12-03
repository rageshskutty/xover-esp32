# xosec (ADR 0023 D9): upload token format and bearer check. Pure C; the NVS
# backend (xosec_nvs.c, V1-15) is added by that card.
idf_component_register(
    SRCS "xosec.c"
    INCLUDE_DIRS "include"
    REQUIRES adminwin
)
