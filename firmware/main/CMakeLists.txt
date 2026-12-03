set(main_srcs "main.c")
if(CONFIG_XOVER_BRINGUP_MODE_LANEOFFSET)
    list(APPEND main_srcs "bringup_laneoffset.c")
endif()
idf_component_register(SRCS ${main_srcs} INCLUDE_DIRS "."
                       REQUIRES driver esp_driver_mcpwm esp_wifi esp_netif esp_event esp_http_server nvs_flash
                                dspblocks pcm5122 tdmout audiosrc xoweb adminwin)
