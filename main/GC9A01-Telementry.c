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

static const char *TAG = "GC9A01_LVGL";

#define PIN_LCD_MOSI   23
#define PIN_LCD_SCLK   18
#define PIN_LCD_CS     5
#define PIN_LCD_DC     15
#define PIN_LCD_RST    21
#define PIN_LCD_BKLT   4
#define TEST_LCD_BIT_PER_PIXEL      (16)

#define LCD_H_RES      240
#define LCD_V_RES      240
#define LCD_SPI_HOST   SPI3_HOST
#define LCD_PCLK_HZ    (20 * 1000 * 1000)

#define LCD_BUF_LINES  128 // !

static esp_lcd_panel_handle_t panel = NULL;
static lv_display_t *disp = NULL;
static lv_color_t *buf1 = NULL;

static void lvgl_flush_cb(lv_display_t *display,
                          const lv_area_t *area,
                          uint8_t *px_map)
{
 // [SPI LCD intro](https://docs.espressif.com/projects/esp-iot-solution/en/latest/display/lcd/spi_lcd.html#initializing-the-lcd-device)
    esp_lcd_panel_draw_bitmap(
        panel,
        area->x1,
        area->y1,
        area->x2 + 1,
        area->y2 + 1,
        px_map
    );

    lv_display_flush_ready(display);
}

static void lv_tick_cb(void *arg)
{
    lv_tick_inc(1);
}

static void lvgl_task(void *arg)
{
    while (1) {
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Init LVGL");
    lv_init();

    gpio_config_t bklt_cfg = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << PIN_LCD_BKLT
    };
    gpio_config(&bklt_cfg);
    gpio_set_level(PIN_LCD_BKLT, 1);


    spi_bus_config_t buscfg = {
        .mosi_io_num = PIN_LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_LCD_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_H_RES * LCD_BUF_LINES * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_LCD_DC,
        .cs_gpio_num = PIN_LCD_CS,
        .pclk_hz = LCD_PCLK_HZ,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
        .on_color_trans_done = NULL,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(
        esp_lcd_new_panel_io_spi(
            (esp_lcd_spi_bus_handle_t)LCD_SPI_HOST,
            &io_cfg,
            &io_handle
        )
    );

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .flags = {
            .reset_active_high = 0,
        },
        .vendor_config = NULL,
    };

    ESP_ERROR_CHECK(
        esp_lcd_new_panel_gc9a01(io_handle, &panel_cfg, &panel)
    );

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, false, true));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, false));

    buf1 = heap_caps_malloc(
        LCD_H_RES * LCD_BUF_LINES * sizeof(lv_color_t),
        MALLOC_CAP_DMA
    );
    if (!buf1) {
        ESP_LOGE(TAG, "Could not allocate memory for buf1");
        return;
    }
    assert(buf1);

    disp = lv_display_create(LCD_H_RES, LCD_V_RES);
    lv_display_set_flush_cb(disp, lvgl_flush_cb);


    lv_display_set_buffers(
        disp,
        buf1,
        NULL,
        LCD_H_RES * LCD_BUF_LINES * sizeof(lv_color_t),
        LV_DISPLAY_RENDER_MODE_PARTIAL
    );

    /* [RGB panel example](https://github.com/espressif/esp-idf/blob/master/examples/peripherals/lcd/rgb_panel/README.md) */
    const esp_timer_create_args_t lv_tick_timer = {
        .callback = lv_tick_cb,
        .name = "lv_tick"
    };

    esp_timer_handle_t timer;
    ESP_ERROR_CHECK(esp_timer_create(&lv_tick_timer, &timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(timer, 1000)); // 1 ms

    lv_obj_t *label = lv_label_create(lv_screen_active());
    lv_label_set_text(label, "GC9A01 + LVGL OK");
    lv_obj_center(label);

    if (xTaskCreatePinnedToCore(
            lvgl_task,
            "lvgl",
            8192,
            NULL,
            5,
            NULL,
            1
        ) == pdPASS) {
        ESP_LOGI(TAG, "lvgl task created");
    } else {
        ESP_LOGE(TAG, "lvgl task creation failed");
    }

    ESP_LOGI(TAG, "Init done");
}