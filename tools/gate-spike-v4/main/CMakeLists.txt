idf_component_register(SRCS "main.c" "spike_pattern.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_driver_i2s esp_driver_gpio esp_driver_mcpwm esp_hw_support soc)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
