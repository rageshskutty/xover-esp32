set(main_srcs "main.c")
set(main_embed "")
set(main_extra_req "")
if(CONFIG_XOVER_BRINGUP_MODE_LANEOFFSET)
    list(APPEND main_srcs "bringup_laneoffset.c")
endif()
if(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK)
    list(APPEND main_srcs "bringup_loopback.c" "loopback_check.c")
endif()
if(CONFIG_XOVER_BRINGUP_MODE_LOOPBACK_DSP)
    list(APPEND main_srcs "bringup_loopback_dsp.c" "loopback_dsp_meter.c")
    list(APPEND main_embed "../../configs/examples/loopback_dsp.json")
    list(APPEND main_extra_req xocfg dspfeed dspchain dspprot)
endif()
if(CONFIG_XOVER_BRINGUP_MODE_TONE)
    list(APPEND main_srcs "bringup_tone.c" "bringup_tone2.c" "bringup_tone2_idf.c")
endif()
idf_component_register(SRCS ${main_srcs} INCLUDE_DIRS "."
                       EMBED_TXTFILES ${main_embed}
                       REQUIRES xonet driver esp_driver_mcpwm esp_wifi esp_netif esp_event esp_http_server nvs_flash esp_timer
                                dspblocks pcm5122 tdmout audiosrc xoweb adminwin
                                ${main_extra_req})
