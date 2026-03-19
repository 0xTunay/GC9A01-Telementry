#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_err.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_gc9a01.h"
#include "lvgl.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "i2c_bus.h"
#include "bme280.h"

static const char *TAG = "GC9A01_LVGL";

#define PIN_LCD_MOSI   23
#define PIN_LCD_SCLK   18
#define PIN_LCD_CS     5
#define PIN_LCD_DC     15
#define PIN_LCD_RST    21
#define PIN_LCD_BKLT   4


#define BME280_SDA       16
#define BME280_SCL       17
#define BME280_I2C_PORT  I2C_NUM_0
#define BME280_I2C_HZ    400000
#define BME280_I2C_ADDR  BME280_I2C_ADDRESS_DEFAULT

#define LCD_H_RES     240
#define LCD_V_RES     240
#define LCD_SPI_HOST  SPI3_HOST
#define LCD_PCLK_HZ   (20 * 1000 * 1000)
#define LCD_BUF_LINES 128

#define TEMP_OFFSET   (-0.7f)

static esp_lcd_panel_handle_t panel    = NULL;
static lv_display_t          *disp    = NULL;
static lv_color_t             *buf1   = NULL;
static i2c_bus_handle_t        i2c_bus = NULL;
static bme280_handle_t         bme280  = NULL;

static lv_obj_t *arc_temp     = NULL;
static lv_obj_t *lbl_temp_val = NULL;
static lv_obj_t *lbl_temp_cap = NULL;
static lv_obj_t *lbl_pres_val = NULL;
static lv_obj_t *lbl_hum_val  = NULL;
static lv_obj_t *lbl_status   = NULL;

static bool on_flush_ready(esp_lcd_panel_io_handle_t io,
                           esp_lcd_panel_io_event_data_t *edata,
                           void *user_ctx)
{
    lv_display_flush_ready(disp);
    return false;
}

static void lvgl_flush_cb(lv_display_t *display,
                          const lv_area_t *area,
                          uint8_t *px_map)
{
    esp_lcd_panel_draw_bitmap(panel,
        area->x1, area->y1,
        area->x2 + 1, area->y2 + 1,
        px_map);
}

static void lv_tick_cb(void *arg) { lv_tick_inc(1); }

static void lvgl_task(void *arg)
{
    while (1) {
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

static void ui_init(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* ── arc ── */
    arc_temp = lv_arc_create(scr);
    lv_obj_set_size(arc_temp, 210, 210);
    lv_obj_center(arc_temp);
    lv_arc_set_rotation(arc_temp, 150);
    lv_arc_set_bg_angles(arc_temp, 0, 240);
    lv_arc_set_range(arc_temp, 0, 100);
    lv_arc_set_value(arc_temp, 0);

    lv_obj_set_style_arc_color(arc_temp, lv_color_hex(0x111111), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc_temp, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc_temp, true, LV_PART_MAIN);

    lv_obj_set_style_arc_color(arc_temp, lv_color_hex(0x00E676), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc_temp, 14, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc_temp, true, LV_PART_INDICATOR);

    lv_obj_set_style_bg_opa(arc_temp, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(arc_temp, 0, LV_PART_KNOB);
    lv_obj_clear_flag(arc_temp, LV_OBJ_FLAG_CLICKABLE);

    /* ── VALUE TEMPERATURE 36 ── */
    lbl_temp_val = lv_label_create(scr);
    lv_obj_set_style_text_font(lbl_temp_val, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(lbl_temp_val, lv_color_hex(0x00E676), 0);
    lv_label_set_text(lbl_temp_val, "--.-\xC2\xB0");
    lv_obj_align(lbl_temp_val, LV_ALIGN_CENTER, 0, -14);

    /* ── text bottom temperature ── */
    lbl_temp_cap = lv_label_create(scr);
    lv_obj_set_style_text_font(lbl_temp_cap, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(lbl_temp_cap, lv_color_hex(0x2A2A2A), 0);
    lv_label_set_text(lbl_temp_cap, "TEMPERATURE");
    lv_obj_align(lbl_temp_cap, LV_ALIGN_CENTER, 0, 16);

    /* ── background pressure block ── */
    lv_obj_t *box_p = lv_obj_create(scr);
    lv_obj_set_size(box_p, 88, 38);
    lv_obj_align(box_p, LV_ALIGN_CENTER, -50, 52);
    lv_obj_set_style_bg_color(box_p, lv_color_hex(0x0D0D0D), 0);
    lv_obj_set_style_border_color(box_p, lv_color_hex(0x1A1A1A), 0);
    lv_obj_set_style_border_width(box_p, 1, 0);
    lv_obj_set_style_radius(box_p, 8, 0);
    lv_obj_set_style_pad_all(box_p, 0, 0);
    lv_obj_clear_flag(box_p, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *cap_p = lv_label_create(box_p);
    lv_obj_set_style_text_font(cap_p, &lv_font_montserrat_8, 0);
    lv_obj_set_style_text_color(cap_p, lv_color_hex(0x1E3A4A), 0);
    lv_label_set_text(cap_p, "PRESSURE");
    lv_obj_align(cap_p, LV_ALIGN_TOP_MID, 0, 4);

    lbl_pres_val = lv_label_create(box_p);
    lv_obj_set_style_text_font(lbl_pres_val, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl_pres_val, lv_color_hex(0x29B6F6), 0);
    lv_label_set_text(lbl_pres_val, "---- hPa");
    lv_obj_align(lbl_pres_val, LV_ALIGN_BOTTOM_MID, 0, -4);

    /* ── background humidity block ── */
    lv_obj_t *box_h = lv_obj_create(scr);
    lv_obj_set_size(box_h, 88, 38);
    lv_obj_align(box_h, LV_ALIGN_CENTER, 50, 52);
    lv_obj_set_style_bg_color(box_h, lv_color_hex(0x0D0D0D), 0);
    lv_obj_set_style_border_color(box_h, lv_color_hex(0x1A1A1A), 0);
    lv_obj_set_style_border_width(box_h, 1, 0);
    lv_obj_set_style_radius(box_h, 8, 0);
    lv_obj_set_style_pad_all(box_h, 0, 0);
    lv_obj_clear_flag(box_h, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *cap_h = lv_label_create(box_h);
    lv_obj_set_style_text_font(cap_h, &lv_font_montserrat_8, 0);
    lv_obj_set_style_text_color(cap_h, lv_color_hex(0x2D1A3A), 0);
    lv_label_set_text(cap_h, "HUMIDITY");
    lv_obj_align(cap_h, LV_ALIGN_TOP_MID, 0, 4);

    lbl_hum_val = lv_label_create(box_h);
    lv_obj_set_style_text_font(lbl_hum_val, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl_hum_val, lv_color_hex(0xCE93D8), 0);
    lv_label_set_text(lbl_hum_val, "--%");
    lv_obj_align(lbl_hum_val, LV_ALIGN_BOTTOM_MID, 0, -4);

    /* ── status ── */
    lbl_status = lv_label_create(scr);
    lv_obj_set_style_text_font(lbl_status, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(lbl_status, lv_color_hex(0x1A1A1A), 0);
    lv_label_set_text(lbl_status, "WAIT...");
    lv_obj_align(lbl_status, LV_ALIGN_CENTER, 0, 88);
}


static void ui_update(float temperature, float pressure_hpa, float humidity)
{
    char buf[20];

    /* ── temperature → arc + color ── */
    int t_pct = (int)((temperature + 20.0f) / 100.0f * 100.0f);
    t_pct = t_pct < 0 ? 0 : t_pct > 100 ? 100 : t_pct;
    lv_arc_set_value(arc_temp, t_pct);

    /* Arc color: cold → blue, normal → green, hot → red */
    lv_color_t t_col;
    if      (temperature < 0.0f)  t_col = lv_color_hex(0x29B6F6);
    else if (temperature < 20.0f) t_col = lv_color_hex(0x80CBC4);
    else if (temperature < 28.0f) t_col = lv_color_hex(0x00E676);
    else if (temperature < 34.0f) t_col = lv_color_hex(0xFFD54F);
    else                          t_col = lv_color_hex(0xFF5252);

    lv_obj_set_style_arc_color(arc_temp, t_col, LV_PART_INDICATOR);
    lv_obj_set_style_text_color(lbl_temp_val, t_col, 0);

    snprintf(buf, sizeof(buf), "%.1f\xC2\xB0", temperature);
    lv_label_set_text(lbl_temp_val, buf);
    lv_obj_align(lbl_temp_val, LV_ALIGN_CENTER, 0, -14);

    /* ── pressure ── */
    snprintf(buf, sizeof(buf), "%.0f hPa", pressure_hpa);
    lv_label_set_text(lbl_pres_val, buf);

    lv_color_t p_col = (pressure_hpa < 960.0f)  ? lv_color_hex(0xFFB300) :
                       (pressure_hpa > 1050.0f) ? lv_color_hex(0xFF5252) :
                                                   lv_color_hex(0x29B6F6);
    lv_obj_set_style_text_color(lbl_pres_val, p_col, 0);

    /* ── humidity ── */
    snprintf(buf, sizeof(buf), "%.0f%%", humidity);
    lv_label_set_text(lbl_hum_val, buf);

    lv_color_t h_col = (humidity < 30.0f) ? lv_color_hex(0xFFB300) :
                       (humidity > 70.0f) ? lv_color_hex(0xFF5252) :
                                            lv_color_hex(0xCE93D8);
    lv_obj_set_style_text_color(lbl_hum_val, h_col, 0);

    /* ── status ── */
    bool ok = (temperature < 50.0f) &&
              (pressure_hpa > 900.0f && pressure_hpa < 1100.0f) &&
              (humidity > 0.0f && humidity <= 100.0f);
    lv_label_set_text(lbl_status, ok ? "SYS OK" : "ALARM");
    lv_obj_set_style_text_color(lbl_status,
        ok ? lv_color_hex(0x1B5E20) : lv_color_hex(0xFF5252), 0);
}

static void sensor_task(void *arg)
{
    float temperature = 0, pressure = 0, humidity = 0;

    while (1) {
        esp_err_t ret = ESP_OK;
        ret |= bme280_read_temperature(bme280, &temperature);
        ret |= bme280_read_pressure(bme280, &pressure);
        ret |= bme280_read_humidity(bme280, &humidity);

        if (ret == ESP_OK) {
            temperature += TEMP_OFFSET;
            float pressure_hpa = (pressure > 2000.0f)
                                 ? pressure / 100.0f
                                 : pressure;

            ESP_LOGI(TAG, "T=%.1f°C  P=%.1fhPa  H=%.1f%%",
                     temperature, pressure_hpa, humidity);

            lv_lock();
            ui_update(temperature, pressure_hpa, humidity);
            lv_unlock();
        } else {
            ESP_LOGE(TAG, "BME280 read error: 0x%x", ret);
        }

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Init");
    lv_init();

    gpio_config_t bklt = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << PIN_LCD_BKLT,
    };
    gpio_config(&bklt);
    gpio_set_level(PIN_LCD_BKLT, 1);

    spi_bus_config_t buscfg = {
        .mosi_io_num     = PIN_LCD_MOSI,
        .miso_io_num     = -1,
        .sclk_io_num     = PIN_LCD_SCLK,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = LCD_H_RES * LCD_BUF_LINES * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num         = PIN_LCD_DC,
        .cs_gpio_num         = PIN_LCD_CS,
        .pclk_hz             = LCD_PCLK_HZ,
        .lcd_cmd_bits        = 8,
        .lcd_param_bits      = 8,
        .spi_mode            = 0,
        .trans_queue_depth   = 10,
        .on_color_trans_done = on_flush_ready,
        .user_ctx            = NULL,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(
        (esp_lcd_spi_bus_handle_t)LCD_SPI_HOST, &io_cfg, &io_handle));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order  = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_gc9a01(io_handle, &panel_cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, true, false));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, false));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    buf1 = heap_caps_malloc(
        LCD_H_RES * LCD_BUF_LINES * sizeof(lv_color_t), MALLOC_CAP_DMA);
    assert(buf1);

    disp = lv_display_create(LCD_H_RES, LCD_V_RES);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);
    lv_display_set_buffers(disp, buf1, NULL,
        LCD_H_RES * LCD_BUF_LINES * sizeof(lv_color_t),
        LV_DISPLAY_RENDER_MODE_PARTIAL);

    esp_timer_handle_t lv_timer;
    const esp_timer_create_args_t timer_args = {
        .callback = lv_tick_cb, .name = "lv_tick",
    };
    ESP_ERROR_CHECK(esp_timer_create(&timer_args, &lv_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(lv_timer, 1000));

    ui_init();

    i2c_config_t i2c_conf = {
        .mode             = I2C_MODE_MASTER,
        .sda_io_num       = BME280_SDA,
        .sda_pullup_en    = GPIO_PULLUP_ENABLE,
        .scl_io_num       = BME280_SCL,
        .scl_pullup_en    = GPIO_PULLUP_ENABLE,
        .master.clk_speed = BME280_I2C_HZ,
    };
    i2c_bus = i2c_bus_create(BME280_I2C_PORT, &i2c_conf);
    if (!i2c_bus) { ESP_LOGE(TAG, "I2C failed"); goto sensor_error; }

    bme280 = bme280_create(i2c_bus, BME280_I2C_ADDR);
    if (!bme280) { ESP_LOGE(TAG, "BME280 create failed"); goto sensor_error; }

    if (bme280_default_init(bme280) != ESP_OK) {
        ESP_LOGE(TAG, "BME280 init failed");
        goto sensor_error;
    }

    ESP_LOGI(TAG, "BME280 OK");
    xTaskCreatePinnedToCore(lvgl_task,   "lvgl",   8192, NULL, 5, NULL, 1);
    xTaskCreatePinnedToCore(sensor_task, "sensor", 4096, NULL, 4, NULL, 0);
    ESP_LOGI(TAG, "Done");
    return;

sensor_error:
    lv_lock();
    lv_label_set_text(lbl_status, "BME ERR");
    lv_obj_set_style_text_color(lbl_status, lv_color_hex(0xFF5252), 0);
    lv_unlock();
    xTaskCreatePinnedToCore(lvgl_task, "lvgl", 8192, NULL, 5, NULL, 1);
}