# XOCFG (ADR 0023 D5): A/B configuration record (cfgstore.c) and validation facade (xocfg_validate.c). Both host-tested.
idf_component_register(SRCS "cfgstore.c" "xocfg_validate.c" INCLUDE_DIRS "include"
    REQUIRES dspchain dspprot protstore cjson)
