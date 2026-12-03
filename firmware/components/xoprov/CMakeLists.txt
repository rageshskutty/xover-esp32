# xoprov (ADR 0027): provisioning boot mode. xoprov_logic.c is pure C and host-tested;
# xoprov_idf.c is target glue over ESP-IDF wifi_provisioning (BLE, NimBLE, security 2).
idf_component_register(
    SRCS "xoprov_logic.c" "xoprov_idf.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "../../main"
    REQUIRES esp_common
    PRIV_REQUIRES wifi_provisioning protocomm bt esp_wifi esp_netif esp_event nvs_flash esp_timer
                  esp_hw_support esp_driver_gpio xosec log freertos
)
