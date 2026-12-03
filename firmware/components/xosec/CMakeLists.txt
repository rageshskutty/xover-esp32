# xosec (ADR 0023 D9): upload token format and bearer check (pure C, xosec.c)
# and the NVS backend for the token and Wi-Fi credentials (xosec_nvs.c, V1-15).
idf_component_register(
    SRCS "xosec.c" "xosec_nvs.c"
    INCLUDE_DIRS "include"
    REQUIRES adminwin
    PRIV_REQUIRES nvs_flash esp_hw_support
)
