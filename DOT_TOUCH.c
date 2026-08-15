/*
 * ESP32-IDF
 * ST7789 + XPT2046 TOUCH
 *
 * 320x240 Landscape
 *
 * TFT:
 *   SCK  = GPIO 18
 *   MOSI = GPIO 23
 *   MISO = GPIO 19
 *   CS   = GPIO 14
 *   DC   = GPIO 21
 *   RST  = GPIO 22
 *   LED  = GPIO 26
 *
 * TOUCH:
 *   CLK  = GPIO 18
 *   DIN  = GPIO 23
 *   DO   = GPIO 4
 *   CS   = GPIO 25
 *   IRQ  = GPIO 27
 *
 * Touch and TFT share SCK and MOSI.
 * Therefore SPI is stopped while touch is being read.
 */

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/spi_master.h"
#include "driver/gpio.h"

#include "esp_log.h"
#include "esp_err.h"
#include "esp_rom_sys.h"

/* =========================================================
 * SCREEN
 * ========================================================= */

#define SCREEN_W 320
#define SCREEN_H 240

#define COL_BLACK 0x0000
#define COL_WHITE 0xFFFF

/* =========================================================
 * TFT PINS
 * ========================================================= */

#define PIN_TFT_SCK   18
#define PIN_TFT_MOSI  23
#define PIN_TFT_MISO  19
#define PIN_TFT_CS    14
#define PIN_TFT_DC    21
#define PIN_TFT_RST   22
#define PIN_TFT_LED   26

/* =========================================================
 * TOUCH PINS
 * ========================================================= */

#define PIN_TOUCH_CLK 18
#define PIN_TOUCH_DIN 23
#define PIN_TOUCH_DO  4
#define PIN_TOUCH_CS  25
#define PIN_TOUCH_IRQ 27

/* =========================================================
 * TOUCH CALIBRATION
 *
 * Change these if required after testing.
 * ========================================================= */

#define TS_MINX 250
#define TS_MAXX 3600

#define TS_MINY 250
#define TS_MAXY 3700

/* =========================================================
 * TFT
 * ========================================================= */

#define CHUNK_PIXELS 512

static const char *TAG = "TOUCH_DOT";

static spi_device_handle_t s_lcd_spi = NULL;

static bool s_pins_in_touch_mode = false;


/* =========================================================
 * TFT DC CONTROL
 * ========================================================= */

static inline void dc_command(void)
{
    gpio_set_level(PIN_TFT_DC, 0);
}

static inline void dc_data(void)
{
    gpio_set_level(PIN_TFT_DC, 1);
}


/* =========================================================
 * SEND TFT COMMAND
 * ========================================================= */

static void lcd_send_cmd(uint8_t cmd)
{
    spi_transaction_t t = {0};

    t.length = 8;
    t.tx_buffer = &cmd;

    dc_command();

    ESP_ERROR_CHECK(
        spi_device_polling_transmit(s_lcd_spi, &t)
    );
}


/* =========================================================
 * SEND TFT DATA
 * ========================================================= */

static void lcd_send_data(const uint8_t *data, int len)
{
    if (len <= 0)
        return;

    spi_transaction_t t = {0};

    t.length = len * 8;
    t.tx_buffer = data;

    dc_data();

    ESP_ERROR_CHECK(
        spi_device_polling_transmit(s_lcd_spi, &t)
    );
}


/* =========================================================
 * TFT ADDRESS WINDOW
 * ========================================================= */

static void lcd_set_addr_window(
    int x0,
    int y0,
    int x1,
    int y1
)
{
    uint8_t buf[4];

    /* Column address */
    lcd_send_cmd(0x2A);

    buf[0] = (x0 >> 8) & 0xFF;
    buf[1] = x0 & 0xFF;
    buf[2] = (x1 >> 8) & 0xFF;
    buf[3] = x1 & 0xFF;

    lcd_send_data(buf, 4);

    /* Row address */
    lcd_send_cmd(0x2B);

    buf[0] = (y0 >> 8) & 0xFF;
    buf[1] = y0 & 0xFF;
    buf[2] = (y1 >> 8) & 0xFF;
    buf[3] = y1 & 0xFF;

    lcd_send_data(buf, 4);

    /* Memory write */
    lcd_send_cmd(0x2C);
}


/* =========================================================
 * FILL RECTANGLE
 * ========================================================= */

static void lcd_fill_rect(
    int x,
    int y,
    int w,
    int h,
    uint16_t color
)
{
    if (w <= 0 || h <= 0)
        return;

    if (x < 0)
        x = 0;

    if (y < 0)
        y = 0;

    if (x + w > SCREEN_W)
        w = SCREEN_W - x;

    if (y + h > SCREEN_H)
        h = SCREEN_H - y;

    if (w <= 0 || h <= 0)
        return;

    lcd_set_addr_window(
        x,
        y,
        x + w - 1,
        y + h - 1
    );

    uint8_t hi = color >> 8;
    uint8_t lo = color & 0xFF;

    static uint8_t chunk[CHUNK_PIXELS * 2];

    for (int i = 0; i < CHUNK_PIXELS; i++)
    {
        chunk[i * 2] = hi;
        chunk[i * 2 + 1] = lo;
    }

    int total_pixels = w * h;

    dc_data();

    while (total_pixels > 0)
    {
        int batch =
            total_pixels > CHUNK_PIXELS
            ? CHUNK_PIXELS
            : total_pixels;

        spi_transaction_t t = {0};

        t.length = batch * 16;
        t.tx_buffer = chunk;

        ESP_ERROR_CHECK(
            spi_device_polling_transmit(
                s_lcd_spi,
                &t
            )
        );

        total_pixels -= batch;
    }
}


/* =========================================================
 * FILL SCREEN
 * ========================================================= */

static void lcd_fill_screen(uint16_t color)
{
    lcd_fill_rect(
        0,
        0,
        SCREEN_W,
        SCREEN_H,
        color
    );
}


/* =========================================================
 * DRAW PIXEL
 * ========================================================= */

static void lcd_set_pixel(
    int x,
    int y,
    uint16_t color
)
{
    if (x < 0 || x >= SCREEN_W ||
        y < 0 || y >= SCREEN_H)
    {
        return;
    }

    lcd_fill_rect(
        x,
        y,
        1,
        1,
        color
    );
}


/* =========================================================
 * DRAW DOT
 *
 * Larger than one pixel so it is easy to see.
 * ========================================================= */

static void lcd_draw_dot(
    int x,
    int y,
    uint16_t color
)
{
    const int radius = 3;

    lcd_fill_rect(
        x - radius,
        y - radius,
        radius * 2 + 1,
        radius * 2 + 1,
        color
    );
}


/* =========================================================
 * TFT SPI SETUP
 * ========================================================= */

static void spi_bus_setup_for_tft(void)
{
    spi_bus_config_t buscfg = {
        .sclk_io_num = PIN_TFT_SCK,
        .mosi_io_num = PIN_TFT_MOSI,
        .miso_io_num = PIN_TFT_MISO,

        .quadwp_io_num = -1,
        .quadhd_io_num = -1,

        .max_transfer_sz = 4096
    };

    ESP_ERROR_CHECK(
        spi_bus_initialize(
            SPI2_HOST,
            &buscfg,
            SPI_DMA_CH_AUTO
        )
    );

    spi_device_interface_config_t devcfg = {
        .clock_speed_hz = 20 * 1000 * 1000,
        .mode = 0,

        .spics_io_num = PIN_TFT_CS,

        .queue_size = 1,

        .flags = SPI_DEVICE_NO_DUMMY
    };

    ESP_ERROR_CHECK(
        spi_bus_add_device(
            SPI2_HOST,
            &devcfg,
            &s_lcd_spi
        )
    );

    s_pins_in_touch_mode = false;
}


/* =========================================================
 * REMOVE TFT SPI
 * ========================================================= */

static void spi_bus_teardown(void)
{
    if (s_lcd_spi != NULL)
    {
        spi_bus_remove_device(s_lcd_spi);

        s_lcd_spi = NULL;
    }

    spi_bus_free(SPI2_HOST);
}


/* =========================================================
 * ENTER TOUCH MODE
 * ========================================================= */

static void enter_touch_mode(void)
{
    if (s_pins_in_touch_mode)
        return;

    /*
     * Stop TFT SPI because GPIO 18 and GPIO 23
     * are shared with touchscreen.
     */

    spi_bus_teardown();

    gpio_config_t io_conf = {0};

    io_conf.pin_bit_mask =
        (1ULL << PIN_TOUCH_CLK) |
        (1ULL << PIN_TOUCH_DIN) |
        (1ULL << PIN_TOUCH_CS);

    io_conf.mode = GPIO_MODE_OUTPUT;

    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;

    ESP_ERROR_CHECK(
        gpio_config(&io_conf)
    );

    gpio_set_direction(
        PIN_TOUCH_DO,
        GPIO_MODE_INPUT
    );

    gpio_set_direction(
        PIN_TOUCH_IRQ,
        GPIO_MODE_INPUT
    );

    gpio_set_level(
        PIN_TOUCH_CS,
        1
    );

    gpio_set_level(
        PIN_TOUCH_CLK,
        0
    );

    s_pins_in_touch_mode = true;
}


/* =========================================================
 * ENTER TFT MODE
 * ========================================================= */

static void enter_tft_mode(void)
{
    if (!s_pins_in_touch_mode)
        return;

    spi_bus_setup_for_tft();
}


/* =========================================================
 * TOUCH SPI SEND BYTE
 * ========================================================= */

static uint8_t touch_spi_send_byte(
    uint8_t data
)
{
    uint8_t received = 0;

    for (int i = 7; i >= 0; i--)
    {
        gpio_set_level(
            PIN_TOUCH_CLK,
            0
        );

        gpio_set_level(
            PIN_TOUCH_DIN,
            (data >> i) & 1
        );

        esp_rom_delay_us(3);

        gpio_set_level(
            PIN_TOUCH_CLK,
            1
        );

        received <<= 1;

        if (gpio_get_level(PIN_TOUCH_DO))
        {
            received |= 1;
        }

        esp_rom_delay_us(3);
    }

    gpio_set_level(
        PIN_TOUCH_CLK,
        0
    );

    return received;
}


/* =========================================================
 * READ RAW TOUCH VALUE
 * ========================================================= */

static uint16_t read_touch_raw(
    uint8_t cmd
)
{
    uint8_t hi;
    uint8_t lo;

    gpio_set_level(
        PIN_TOUCH_CS,
        0
    );

    esp_rom_delay_us(5);

    /*
     * Command
     */
    touch_spi_send_byte(cmd);

    /*
     * Read 16 bits
     */
    hi = touch_spi_send_byte(0x00);

    lo = touch_spi_send_byte(0x00);

    gpio_set_level(
        PIN_TOUCH_CS,
        1
    );

    /*
     * XPT2046 gives a 12-bit value
     */
    return ((uint16_t)hi << 8 | lo) >> 3;
}


/* =========================================================
 * GET TOUCH
 * ========================================================= */

static bool get_touch(
    int *x,
    int *y
)
{
    /*
     * IRQ LOW = screen is being touched
     */

    if (gpio_get_level(PIN_TOUCH_IRQ) != 0)
    {
        return false;
    }

    /*
     * Your previous logs showed that the
     * touch axes are rotated.
     *
     * raw Y controls screen X
     * raw X controls screen Y
     */

    uint16_t raw_x =
        read_touch_raw(0xD0);

    uint16_t raw_y =
        read_touch_raw(0x90);


    /*
     * MAP RAW Y -> SCREEN X
     */

    long sx =
        ((long)(raw_y - TS_MINY) *
         SCREEN_W) /
        (TS_MAXY - TS_MINY);


    /*
     * MAP RAW X -> SCREEN Y
     */

    long sy =
        ((long)(raw_x - TS_MINX) *
         SCREEN_H) /
        (TS_MAXX - TS_MINX);


    /*
     * Invert because your touch panel
     * orientation is mirrored.
     */

    sx = SCREEN_W - 1 - sx;

    sy = SCREEN_H - 1 - sy;


    /*
     * Constrain
     */

    if (sx < 0)
        sx = 0;

    if (sx >= SCREEN_W)
        sx = SCREEN_W - 1;

    if (sy < 0)
        sy = 0;

    if (sy >= SCREEN_H)
        sy = SCREEN_H - 1;


    *x = (int)sx;
    *y = (int)sy;

    return true;
}


/* =========================================================
 * ST7789 HARDWARE RESET
 * ========================================================= */

static void lcd_reset(void)
{
    gpio_set_level(
        PIN_TFT_RST,
        1
    );

    vTaskDelay(
        pdMS_TO_TICKS(20)
    );

    gpio_set_level(
        PIN_TFT_RST,
        0
    );

    vTaskDelay(
        pdMS_TO_TICKS(120)
    );

    gpio_set_level(
        PIN_TFT_RST,
        1
    );

    vTaskDelay(
        pdMS_TO_TICKS(120)
    );
}


/* =========================================================
 * ST7789 INIT
 * ========================================================= */

static void lcd_init(void)
{
    ESP_LOGI(TAG, "Initializing ST7789");

    lcd_reset();

    /*
     * Software reset
     */
    lcd_send_cmd(0x01);

    vTaskDelay(
        pdMS_TO_TICKS(150)
    );


    /*
     * Sleep out
     */
    lcd_send_cmd(0x11);

    vTaskDelay(
        pdMS_TO_TICKS(120)
    );


    /*
     * Color mode
     *
     * 0x55 = 16-bit RGB565
     */
    lcd_send_cmd(0x3A);

    uint8_t color_mode = 0x55;

    lcd_send_data(
        &color_mode,
        1
    );


    /*
     * Memory Access Control
     *
     * Landscape orientation.
     *
     * If image orientation is wrong,
     * this value can be changed.
     */
    lcd_send_cmd(0x36);

    uint8_t madctl = 0x60;

    lcd_send_data(
        &madctl,
        1
    );


    /*
     * Inversion ON
     */
    lcd_send_cmd(0x21);


    /*
     * Normal display mode
     */
    lcd_send_cmd(0x13);


    /*
     * Display ON
     */
    lcd_send_cmd(0x29);

    vTaskDelay(
        pdMS_TO_TICKS(100)
    );

    ESP_LOGI(
        TAG,
        "ST7789 initialized"
    );
}


/* =========================================================
 * TOUCH TASK
 * ========================================================= */

static void touch_task(void *arg)
{
    int last_x = -1;
    int last_y = -1;

    while (1)
    {
        /*
         * Stop TFT SPI
         */
        enter_touch_mode();


        int x;
        int y;

        bool touched =
            get_touch(
                &x,
                &y
            );


        if (touched)
        {
            ESP_LOGI(
                TAG,
                "TOUCH -> X: %d | Y: %d",
                x,
                y
            );


            /*
             * Switch back to TFT
             */
            enter_tft_mode();


            /*
             * Erase previous dot
             */
            if (last_x >= 0 &&
                last_y >= 0)
            {
                lcd_draw_dot(
                    last_x,
                    last_y,
                    COL_BLACK
                );
            }


            /*
             * Draw new dot
             */
            lcd_draw_dot(
                x,
                y,
                COL_WHITE
            );


            last_x = x;
            last_y = y;
        }
        else
        {
            /*
             * No touch.
             * Return to TFT mode.
             */
            enter_tft_mode();
        }


        /*
         * Run approximately every 10 ms
         */
        vTaskDelay(
            pdMS_TO_TICKS(10)
        );
    }
}


/* =========================================================
 * APP MAIN
 * ========================================================= */

void app_main(void)
{
    ESP_LOGI(
        TAG,
        "Starting ESP32 Touch Dot"
    );


    /* =====================================================
     * TFT CONTROL GPIO
     * ===================================================== */

    gpio_config_t ctrl_conf = {0};

    ctrl_conf.pin_bit_mask =
        (1ULL << PIN_TFT_DC) |
        (1ULL << PIN_TFT_RST);

    ctrl_conf.mode =
        GPIO_MODE_OUTPUT;

    ctrl_conf.pull_up_en =
        GPIO_PULLUP_DISABLE;

    ctrl_conf.pull_down_en =
        GPIO_PULLDOWN_DISABLE;

    ESP_ERROR_CHECK(
        gpio_config(&ctrl_conf)
    );


    /* =====================================================
     * BACKLIGHT
     * ===================================================== */

    gpio_set_direction(
        PIN_TFT_LED,
        GPIO_MODE_OUTPUT
    );

    gpio_set_level(
        PIN_TFT_LED,
        1
    );


    /* =====================================================
     * TOUCH IRQ
     * ===================================================== */

    gpio_config_t irq_conf = {0};

    irq_conf.pin_bit_mask =
        (1ULL << PIN_TOUCH_IRQ);

    irq_conf.mode =
        GPIO_MODE_INPUT;

    irq_conf.pull_up_en =
        GPIO_PULLUP_ENABLE;

    irq_conf.pull_down_en =
        GPIO_PULLDOWN_DISABLE;

    ESP_ERROR_CHECK(
        gpio_config(&irq_conf)
    );


    /* =====================================================
     * TOUCH CS
     * ===================================================== */

    gpio_set_direction(
        PIN_TOUCH_CS,
        GPIO_MODE_OUTPUT
    );

    gpio_set_level(
        PIN_TOUCH_CS,
        1
    );


    /* =====================================================
     * START TFT SPI
     * ===================================================== */

    spi_bus_setup_for_tft();


    /* =====================================================
     * INITIALIZE DISPLAY
     * ===================================================== */

    lcd_init();


    /* =====================================================
     * BLACK SCREEN
     * ===================================================== */

    lcd_fill_screen(
        COL_BLACK
    );


    ESP_LOGI(
        TAG,
        "Touch the screen..."
    );


    /* =====================================================
     * CREATE TOUCH TASK
     * ===================================================== */

    xTaskCreate(
        touch_task,
        "touch_task",
        4096,
        NULL,
        5,
        NULL
    );


    /*
     * app_main itself can now sleep.
     *
     * touch_task handles the touchscreen.
     */

    while (1)
    {
        vTaskDelay(
            pdMS_TO_TICKS(1000)
        );
    }
}
