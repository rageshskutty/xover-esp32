idf_component_register(
    SRCS "xoweb.c" "xoweb_req.c" "xoweb_idf.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server
    PRIV_REQUIRES xoapp xonet lwip log
    EMBED_TXTFILES "../../../web/index.html"
)
