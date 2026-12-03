# xonet (ADR 0023 D8, D10): owns Wi-Fi bring-up, the STA link and the admin AP radio mode.
idf_component_register(
    SRCS "xonet_idf.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_wifi esp_netif esp_event nvs_flash xosec esp_timer
)
