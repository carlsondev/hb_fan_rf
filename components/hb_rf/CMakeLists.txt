idf_component_register(
    SRCS "cc1101.c" "hb_fan_frame.c" "hb_fan_tx.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_spi esp_driver_rmt esp_driver_gpio
)
