idf_component_register(
    SRCS "xoweb.c" "xoweb_req.c" "xoweb_idf.c" "xoweb_admin_idf.c" "xoweb_user_idf.c" "xoweb_wifi.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server
    PRIV_REQUIRES xoapp xonet adminwin xouserap xoaudit xoprov xosec cjson lwip log freertos
    EMBED_TXTFILES "../../../web/index.html" "../../../web/admin.html" "../../../web/manifest.json"
                   "../../../web/setup.html"
                   "../../../web/config-template.jsonc"
    EMBED_FILES "../../../web/icon.png"
)
