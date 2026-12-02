# PROT-STORE (ADR 0021): admin window state machine (host-tested) and its
# ESP-IDF glue (button, LED, hidden-SSID AP, placeholder status page). Core 0.
idf_component_register(
    SRCS "admin_window.c" "adminwin_idf.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "../../main"
    PRIV_REQUIRES esp_driver_gpio esp_event esp_http_server esp_netif esp_timer esp_wifi nvs_flash
)
