# GC9A01 Telemetry

A real-time environmental monitoring display built with ESP32, LVGL v9, and BME280 sensor. Part of the [Domus](https://github.com/0xTunay/Domus) home automation project.

## Overview

This project drives a round GC9A01 240×240 SPI display connected to an ESP32, reading temperature, pressure, and humidity data from a BME280 sensor over I2C. The UI is built with LVGL v9 and updates every 2 seconds.

## Hardware

- **MCU:** ESP32
- **Display:** GC9A01 — 240×240 round TFT (SPI)
- **Sensor:** BME280 — temperature, pressure, humidity (I2C)

## Wiring

### ESP32 → GC9A01                      

| GC9A01 | ESP32   |
|--------|---------|
| VCC    | 3.3V    |
| GND    | GND     |
| SCL    | GPIO 18 |
| SDA    | GPIO 23 |
| CS     | GPIO 5  |
| DC     | GPIO 15 |
| RST    | GPIO 21 |
| BL     | GPIO 4  |


### ESP32 → BME280

| BME280 | ESP32   |
|--------|---------|
| VCC    | 3.3V    |
| GND    | GND     |
| SDA    | GPIO 16 |
| SCL    | GPIO 17 |
## Dependencies

Add to `idf_component.yml`:

```yaml
dependencies:
  idf:
    version: '>=4.1.0'
  espressif/esp_lcd_gc9a01: ^2.0.0
  espressif/bme280: '*'
  espressif/i2c_bus: '*'
  lvgl/lvgl: '>=9.0.0'
```

Add to `CMakeLists.txt`:

```cmake
idf_component_register(
    SRCS "GC9A01-Telementry.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl esp_lcd driver esp_timer bme280 i2c_bus
)
```

## Build & Flash

```bash
idf.py set-target esp32
idf.py build
idf.py flash monitor
```

## Configuration

In `app_main.c` you can adjust:

```c
#define TEMP_OFFSET  (-0.7f)   // temperature calibration offset in °C
#define BME280_I2C_ADDR  BME280_I2C_ADDRESS_DEFAULT  // 0x76 or 0x77
```

## UI

The display shows:
- **Large arc** — temperature (-20…+80°C), color changes from blue (cold) to green (normal) to red (hot)
- **Pressure block** — atmospheric pressure in hPa
- **Humidity block** — relative humidity in %
- **Status line** — `SYS OK` or `ALARM` based on sensor thresholds

![img](docs/video.gif)