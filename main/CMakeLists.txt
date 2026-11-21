idf_component_register(
    SRCS "main.c" "test_mode.c"
    INCLUDE_DIRS "."
    REQUIRES hb_rf console esp_driver_spi esp_driver_gpio
)
