# AUDIT (ADR 0023 D12): bounded event log ring logic (pure C, xoaudit.c) and its NVS backend (xoaudit_nvs.c).
idf_component_register(
    SRCS "xoaudit.c" "xoaudit_nvs.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES nvs_flash esp_timer freertos log
)
