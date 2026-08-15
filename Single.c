#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/spi_master.h"
#include "driver/gpio.h"

#include "esp_err.h"


/* =========================
 * TFT PINS
 * ========================= */

#define TFT_SCK   18
#define TFT_MOSI  23
#define TFT_MISO  19

#define TFT_CS    14
#define TFT_DC    21
#define TFT_RST   22
#define TFT_LED   26


/* =========================
 * DISPLAY
 * ========================= */

#define SCREEN_W 320
#define SCREEN_H 240

#define BLACK 0x0000
#define RED   0xF800

#define CHUNK_PIXELS 512


static spi_device_handle_t lcd;


/* =========================
 * SEND COMMAND
 * ========================= */

static void lcd_cmd(uint8_t cmd)
{
    spi_transaction_t t = {0};

    t.length = 8;
    t.tx_buffer = &cmd;

    gpio_set_level(TFT_DC, 0);

    ESP_ERROR_CHECK(
        spi_device_polling_transmit(lcd, &t)
    );
}


/* =========================
 * SEND DATA
 * ========================= */

static void lcd_data(
    const uint8_t *data,
    int len
)
{
    spi_transaction_t t = {0};

    t.length = len * 8;
    t.tx_buffer = data;

    gpio_set_level(TFT_DC, 1);

    ESP_ERROR_CHECK(
        spi_device_polling_transmit(lcd, &t)
    );
}


/* =========================
 * RESET
 * ========================= */

static void lcd_reset(void)
{
    gpio_set_level(TFT_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(20));

    gpio_set_level(TFT_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(120));

    gpio_set_level(TFT_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
}


/* =========================
 * ST7789 INIT
 * ========================= */

static void lcd_init(void)
{
    lcd_reset();

    /* Software reset */
    lcd_cmd(0x01);
    vTaskDelay(pdMS_TO_TICKS(150));

    /* Sleep out */
    lcd_cmd(0x11);
    vTaskDelay(pdMS_TO_TICKS(120));

    /* RGB565 */
    lcd_cmd(0x3A);

    uint8_t color_mode = 0x55;

    lcd_data(
        &color_mode,
        1
    );

    /* Landscape */
    lcd_cmd(0x36);

    uint8_t madctl = 0x60;

    lcd_data(
        &madctl,
        1
    );

    /*
     * IMPORTANT:
     *
     * DO NOT use 0x21.
     *
     * 0x21 = display inversion ON
     *
     * We want normal colors.
     */

    lcd_cmd(0x20);

    /* Normal display mode */
    lcd_cmd(0x13);

    /* Display ON */
    lcd_cmd(0x29);

    vTaskDelay(pdMS_TO_TICKS(100));
}


/* =========================
 * SET ADDRESS WINDOW
 * ========================= */

static void lcd_set_window(
    int x0,
    int y0,
    int x1,
    int y1
)
{
    uint8_t data[4];


    /* Column address */

    lcd_cmd(0x2A);

    data[0] = (x0 >> 8) & 0xFF;
    data[1] = x0 & 0xFF;

    data[2] = (x1 >> 8) & 0xFF;
    data[3] = x1 & 0xFF;

    lcd_data(
        data,
        4
    );


    /* Row address */

    lcd_cmd(0x2B);

    data[0] = (y0 >> 8) & 0xFF;
    data[1] = y0 & 0xFF;

    data[2] = (y1 >> 8) & 0xFF;
    data[3] = y1 & 0xFF;

    lcd_data(
        data,
        4
    );


    /* Memory write */

    lcd_cmd(0x2C);
}


/* =========================
 * FILL BLACK SCREEN
 * ========================= */

static void lcd_fill_black(void)
{
    lcd_set_window(
        0,
        0,
        SCREEN_W - 1,
        SCREEN_H - 1
    );


    static uint8_t buffer[
        CHUNK_PIXELS * 2
    ];


    /* Fill buffer with BLACK */

    for (int i = 0; i < CHUNK_PIXELS; i++)
    {
        buffer[i * 2]     = 0x00;
        buffer[i * 2 + 1] = 0x00;
    }


    int remaining =
        SCREEN_W * SCREEN_H;


    while (remaining > 0)
    {
        int count =
            remaining > CHUNK_PIXELS
            ? CHUNK_PIXELS
            : remaining;


        spi_transaction_t t = {0};

        t.length =
            count * 16;

        t.tx_buffer =
            buffer;


        gpio_set_level(
            TFT_DC,
            1
        );


        ESP_ERROR_CHECK(
            spi_device_polling_transmit(
                lcd,
                &t
            )
        );


        remaining -= count;
    }
}


/* =========================
 * WRITE EXACTLY ONE PIXEL
 * ========================= */

static void lcd_pixel(
    int x,
    int y,
    uint16_t color
)
{
    /*
     * Address window:
     *
     * X0 = X1
     * Y0 = Y1
     *
     * Therefore:
     *
     * 1 pixel wide
     * 1 pixel high
     */

    lcd_set_window(
        x,
        y,
        x,
        y
    );


    /*
     * RGB565
     *
     * RED = F800
     */

    static uint8_t pixel[2];

    pixel[0] =
        (color >> 8) & 0xFF;

    pixel[1] =
        color & 0xFF;


    /*
     * EXACTLY 16 BITS
     *
     * = 2 bytes
     * = 1 pixel
     */

    spi_transaction_t t = {0};

    t.length = 16;

    t.tx_buffer = pixel;


    gpio_set_level(
        TFT_DC,
        1
    );


    ESP_ERROR_CHECK(
        spi_device_polling_transmit(
            lcd,
            &t
        )
    );
}


/* =========================
 * MAIN
 * ========================= */

void app_main(void)
{
    /* GPIO */

    gpio_config_t gpio_cfg = {
        .pin_bit_mask =
            (1ULL << TFT_DC) |
            (1ULL << TFT_RST),

        .mode =
            GPIO_MODE_OUTPUT,

        .pull_up_en =
            GPIO_PULLUP_DISABLE,

        .pull_down_en =
            GPIO_PULLDOWN_DISABLE,

        .intr_type =
            GPIO_INTR_DISABLE
    };


    ESP_ERROR_CHECK(
        gpio_config(
            &gpio_cfg
        )
    );


    /* Backlight */

    gpio_set_direction(
        TFT_LED,
        GPIO_MODE_OUTPUT
    );

    gpio_set_level(
        TFT_LED,
        1
    );


    /* SPI BUS */

    spi_bus_config_t bus_cfg = {
        .sclk_io_num =
            TFT_SCK,

        .mosi_io_num =
            TFT_MOSI,

        .miso_io_num =
            TFT_MISO,

        .quadwp_io_num =
            -1,

        .quadhd_io_num =
            -1,

        .max_transfer_sz =
            4096
    };


    ESP_ERROR_CHECK(
        spi_bus_initialize(
            SPI2_HOST,
            &bus_cfg,
            SPI_DMA_CH_AUTO
        )
    );


    /* SPI DEVICE */

    spi_device_interface_config_t device_cfg = {
        .clock_speed_hz =
            20 * 1000 * 1000,

        .mode = 0,

        .spics_io_num =
            TFT_CS,

        .queue_size = 1,

        .flags =
            SPI_DEVICE_NO_DUMMY
    };


    ESP_ERROR_CHECK(
        spi_bus_add_device(
            SPI2_HOST,
            &device_cfg,
            &lcd
        )
    );


    /* Initialize */

    lcd_init();


    /* =========================
     * BLACK BACKGROUND
     * ========================= */

    lcd_fill_black();


    /* =========================
     * ONE RED PIXEL
     * ========================= */

    lcd_pixel(
        160,
        120,
        RED
    );


    /* Done */

    while (1)
    {
        vTaskDelay(
            pdMS_TO_TICKS(1000)
        );
    }
}
