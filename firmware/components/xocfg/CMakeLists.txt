# XOCFG (ADR 0023 D5): A/B configuration record (cfgstore.c) and validation facade (xocfg_validate.c). Both host-tested.
idf_component_register(SRCS "cfgstore.c" "xocfg_validate.c" INCLUDE_DIRS "include"
    REQUIRES dspchain dspprot protstore cjson)
# XOCFG (ADR 0023 D5): A/B configuration record. cfgstore.c is host-tested;
# cfgstore_part.c is the esp_partition backend (V1-14, target build only).
idf_component_register(
    SRCS "cfgstore.c" "cfgstore_part.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_partition
)
