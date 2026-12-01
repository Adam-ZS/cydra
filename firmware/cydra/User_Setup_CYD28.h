// TFT_eSPI setup for the dual-USB yellow 2.8" CYD (ESP32-2432S028, ILI9341_2).
// Arduino IDE: save this as TFT_eSPI/User_Setup.h inside your libraries folder.
// PlatformIO: the same defines live in platformio.ini instead.

#define USER_SETUP_INFO "CYD 2.8 2USB (ILI9341_2)"

// The dual-USB CYD revision is Bruce's "CYD-2USB" target: ILI9341_2 driver,
// display on HSPI, no inversion flag.
#define ILI9341_2_DRIVER
#define USE_HSPI_PORT

#define TFT_WIDTH  240
#define TFT_HEIGHT 320

#define TFT_MISO 12
#define TFT_MOSI 13
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST  -1
#define TFT_BL   21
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
