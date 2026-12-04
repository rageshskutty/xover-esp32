# xoapp (ADR 0023): application layer. appsm.c and xomute.c are pure C and host-tested;
# xoapp_idf.c and xoapp_status.c are target only (V1-21).
idf_component_register(
    SRCS "appsm.c" "xomute.c" "xosrc.c" "xouser.c" "xoeq.c" "xoapp_idf.c" "xoapp_status.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "../../main"
    REQUIRES dspchain usereq cjson xocfg dspfeed protstore adminwin xosec xoaudit pcm5122 xonet xoprov
    PRIV_REQUIRES driver esp_timer esp_app_format freertos log nvs_flash audiosrc tdmout xoweb xouserap xocons cjson bt xousb
)
