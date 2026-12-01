// TFT_eSPI setup for the 3.5" CYD (ESP32-3248S035, ST7796 320x480).
// Only use this if your board is the bigger yellow one.

#define USER_SETUP_INFO "CYD 3.5 ST7796"

#define ST7796_DRIVER

#define TFT_WIDTH  320
#define TFT_HEIGHT 480

#define TFT_MISO 12
#define TFT_MOSI 13
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST  -1
#define TFT_BL   27
#define TFT_BACKLIGHT_ON HIGH

#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4
#define LOAD_FONT6
#define LOAD_FONT7
#define LOAD_FONT8
#define LOAD_GFXFF
#define SMOOTH_FONT

#define SPI_FREQUENCY       40000000
#define SPI_READ_FREQUENCY  20000000

// If red and blue are swapped, uncomment:
// #define TFT_RGB_ORDER TFT_BGR

// If the image is negative/inverted, uncomment:
// #define TFT_INVERSION_ON
