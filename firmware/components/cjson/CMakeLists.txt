# Pinned cJSON 1.7.18 (ADR 0004), the same source the host tests compile.
# Named cjson so it does not collide with the ESP-IDF json component; dspchain
# requires this one, so its archive precedes libjson in the link order.
idf_component_register(
    SRCS "../../third_party/cjson/cJSON.c"
    INCLUDE_DIRS "../../third_party/cjson"
)
