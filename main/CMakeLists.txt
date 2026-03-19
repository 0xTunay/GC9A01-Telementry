idf_component_register(SRCS "GC9A01-Telementry.c"
        INCLUDE_DIRS "."
        REQUIRES lvgl esp_lcd driver esp_timer bme280 i2c_bus)