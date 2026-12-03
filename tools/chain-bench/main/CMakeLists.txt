idf_component_register(
    SRCS "chain_bench.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES dspblocks dspchain dspprot dspfeed
                  esp_hw_support esp_wifi esp_netif esp_event nvs_flash freertos
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra)

option(BENCH_WERROR "Treat warnings as errors" OFF)
if(BENCH_WERROR)
    target_compile_options(${COMPONENT_LIB} PRIVATE -Werror)
endif()
