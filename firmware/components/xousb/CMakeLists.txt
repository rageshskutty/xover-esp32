# xousb (V2-10a, ADR 0031): USB speaker on the ESP32-S3 OTG port, TinyUSB UAC1 with feedback.
# Bring-up builds (CONFIG_XOVER_USB_AUDIO off) keep only the pure helpers.
# V2-10b (ADR 0039): the config drive adds a mass-storage function over the cfgdisk volume.
set(xousb_srcs "usbpcm.c" "cfgdisk.c")
if(CONFIG_XOVER_USB_AUDIO)
    list(APPEND xousb_srcs "xousb_idf.c" "xousb_desc.c")
endif()
if(CONFIG_XOVER_USB_CONFIG_DRIVE)
    list(APPEND xousb_srcs "xousb_drive.c")
endif()

idf_component_register(
    SRCS ${xousb_srcs}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "tusb"
    REQUIRES audiosrc
    PRIV_REQUIRES usb esp_hw_support esp_rom log freertos
    # The TinyUSB descriptor and class callbacks are referenced only from the TinyUSB library,
    # which links after this one, so keep every object of this component.
    WHOLE_ARCHIVE
)

# TinyUSB takes its configuration (tusb_config.h) from the application: add ours to its include
# path. The managed component is named espressif__tinyusb.
idf_component_get_property(tusb_lib espressif__tinyusb COMPONENT_LIB)
target_include_directories(${tusb_lib} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/tusb")
