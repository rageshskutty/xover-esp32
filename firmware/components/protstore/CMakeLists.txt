# PROT-STORE (ADR 0022): protected-block record, P1 lock comparison and the
# NVS backend. Core 0 only. prot_block.c and prot_store.c are host-tested.
idf_component_register(
    SRCS "prot_block.c" "prot_store.c" "prot_store_nvs.c"
    INCLUDE_DIRS "include"
    REQUIRES dspchain nvs_flash
    PRIV_REQUIRES cjson
)
