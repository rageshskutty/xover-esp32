idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_driver_i2s esp_driver_gpio esp_driver_pcnt esp_driver_mcpwm esp_timer esp_hw_support soc)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
