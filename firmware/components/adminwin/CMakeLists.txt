# PROT-STORE (ADR 0022): admin window state machine (host-tested) and its
# ESP-IDF glue (button, LED, open hidden-SSID AP, AP-only HTTP server for the admin routes registered by xoweb). Core 0.
idf_component_register(
    SRCS "admin_window.c" "prov_gesture.c" "adminwin_idf.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server
    PRIV_INCLUDE_DIRS "../../main"
    PRIV_REQUIRES esp_driver_gpio esp_event esp_hw_support heap esp_netif esp_timer esp_wifi lwip nvs_flash xonet
)
