# ADR 0023 D10: console line parser (pure, host-tested) and its USB Serial/JTAG or UART0 glue (ADR 0031) (core 0).
idf_component_register(
    SRCS "xocons_parse.c" "xocons_idf.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_usb_serial_jtag esp_driver_uart xosec adminwin xouserap esp_system xoprov
)
