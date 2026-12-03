idf_component_register(SRCS "pcm5122.c" "pcm5122_regs.c" "pcm5122_ctl.c" "pcm5122_boot_idf.c" INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "internal" PRIV_REQUIRES esp_driver_i2c esp_driver_gpio)
