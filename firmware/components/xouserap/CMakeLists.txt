# xouserap (ADR 0028 decision 4): user access point. userap_plan.c is pure C and host-tested;
# xouserap_idf.c is target only (V2-06).
idf_component_register(
    SRCS "userap_plan.c" "portal_plan.c" "xouserap_idf.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES xonet adminwin xosec nvs_flash esp_hw_support heap log freertos esp_wifi lwip esp_timer
)
