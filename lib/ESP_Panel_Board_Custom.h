#pragma once

#include <esp_rom_sys.h>

#define ESP_PANEL_USE_CUSTOM_BOARD       (1)

#if ESP_PANEL_USE_CUSTOM_BOARD

#define ESP_PANEL_USE_LCD           (1)
#if ESP_PANEL_USE_LCD
#define ESP_PANEL_LCD_NAME          ST7262
#define ESP_PANEL_LCD_WIDTH         (800)
#define ESP_PANEL_LCD_HEIGHT        (480)
#define ESP_PANEL_LCD_BUS_SKIP_INIT_HOST    (1)
#define ESP_PANEL_LCD_BUS_TYPE      (ESP_PANEL_BUS_TYPE_RGB)

#if ESP_PANEL_LCD_BUS_TYPE == ESP_PANEL_BUS_TYPE_RGB
  #define ESP_PANEL_LCD_RGB_CLK_HZ            (16 * 1000 * 1000)
  #define ESP_PANEL_LCD_RGB_HPW               (4)
  #define ESP_PANEL_LCD_RGB_HBP               (8)
  #define ESP_PANEL_LCD_RGB_HFP               (8)
  #define ESP_PANEL_LCD_RGB_VPW               (4)
  #define ESP_PANEL_LCD_RGB_VBP               (8)
  #define ESP_PANEL_LCD_RGB_VFP               (8)
  #define ESP_PANEL_LCD_RGB_PCLK_ACTIVE_NEG   (1)
  #define ESP_PANEL_LCD_RGB_DATA_WIDTH        (16)
  #define ESP_PANEL_LCD_RGB_PIXEL_BITS        (16)
  #define ESP_PANEL_LCD_RGB_FRAME_BUF_NUM     (1)
  #define ESP_PANEL_LCD_RGB_BOUNCE_BUF_SIZE   (ESP_PANEL_LCD_WIDTH * 10)
  #define ESP_PANEL_LCD_RGB_IO_HSYNC          (46)
  #define ESP_PANEL_LCD_RGB_IO_VSYNC          (3)
  #define ESP_PANEL_LCD_RGB_IO_DE             (5)
  #define ESP_PANEL_LCD_RGB_IO_PCLK           (7)
  #define ESP_PANEL_LCD_RGB_IO_DISP           (-1)
  #define ESP_PANEL_LCD_RGB_IO_DATA0          (14)
  #define ESP_PANEL_LCD_RGB_IO_DATA1          (38)
  #define ESP_PANEL_LCD_RGB_IO_DATA2          (18)
  #define ESP_PANEL_LCD_RGB_IO_DATA3          (17)
  #define ESP_PANEL_LCD_RGB_IO_DATA4          (10)
  #define ESP_PANEL_LCD_RGB_IO_DATA5          (39)
  #define ESP_PANEL_LCD_RGB_IO_DATA6          (0)
  #define ESP_PANEL_LCD_RGB_IO_DATA7          (45)
  #define ESP_PANEL_LCD_RGB_IO_DATA8          (48)
  #define ESP_PANEL_LCD_RGB_IO_DATA9          (47)
  #define ESP_PANEL_LCD_RGB_IO_DATA10         (21)
  #define ESP_PANEL_LCD_RGB_IO_DATA11         (1)
  #define ESP_PANEL_LCD_RGB_IO_DATA12         (2)
  #define ESP_PANEL_LCD_RGB_IO_DATA13         (42)
  #define ESP_PANEL_LCD_RGB_IO_DATA14         (41)
  #define ESP_PANEL_LCD_RGB_IO_DATA15         (40)
#endif

#define ESP_PANEL_LCD_COLOR_BITS    (24)
#define ESP_PANEL_LCD_BGR_ORDER     (0)
#define ESP_PANEL_LCD_INEVRT_COLOR  (0)
#define ESP_PANEL_LCD_SWAP_XY       (0)
#define ESP_PANEL_LCD_MIRROR_X      (0)
#define ESP_PANEL_LCD_MIRROR_Y      (0)
#define ESP_PANEL_LCD_IO_RST        (-1)
#define ESP_PANEL_LCD_RST_LEVEL     (0)
#endif

#define ESP_PANEL_USE_TOUCH         (1)
#if ESP_PANEL_USE_TOUCH
#define ESP_PANEL_TOUCH_NAME        GT911
#define ESP_PANEL_TOUCH_H_RES       (ESP_PANEL_LCD_WIDTH)
#define ESP_PANEL_TOUCH_V_RES       (ESP_PANEL_LCD_HEIGHT)
#define ESP_PANEL_TOUCH_BUS_SKIP_INIT_HOST      (0)
#define ESP_PANEL_TOUCH_BUS_TYPE    (ESP_PANEL_BUS_TYPE_I2C)
#define ESP_PANEL_TOUCH_BUS_HOST_ID (0)
#define ESP_PANEL_TOUCH_I2C_ADDRESS (0)
#define ESP_PANEL_TOUCH_I2C_CLK_HZ  (400 * 1000)
#define ESP_PANEL_TOUCH_I2C_SCL_PULLUP  (0)
#define ESP_PANEL_TOUCH_I2C_SDA_PULLUP  (0)
#define ESP_PANEL_TOUCH_I2C_IO_SCL  (9)
#define ESP_PANEL_TOUCH_I2C_IO_SDA  (8)
#define ESP_PANEL_TOUCH_SWAP_XY      (0)
#define ESP_PANEL_TOUCH_MIRROR_X     (0)
#define ESP_PANEL_TOUCH_MIRROR_Y     (0)
#define ESP_PANEL_TOUCH_IO_RST       (-1)
#define ESP_PANEL_TOUCH_RST_LEVEL    (0)
#define ESP_PANEL_TOUCH_IO_INT       (4)
#define ESP_PANEL_TOUCH_INT_LEVEL    (0)
#endif

#define ESP_PANEL_USE_BACKLIGHT     (1)
#if ESP_PANEL_USE_BACKLIGHT
#define ESP_PANEL_BACKLIGHT_IO       (2)
#define ESP_PANEL_BACKLIGHT_ON_LEVEL (1)
#define ESP_PANEL_BACKLIGHT_IDLE_OFF (0)
#define ESP_PANEL_LCD_BL_USE_PWM     (0)
#endif

#define ESP_PANEL_USE_EXPANDER      (1)
#if ESP_PANEL_USE_EXPANDER
#define ESP_PANEL_EXPANDER_NAME     CH422G
#define ESP_PANEL_EXPANDER_SKIP_INIT_HOST  (0)
#define ESP_PANEL_EXPANDER_I2C_ADDRESS     (ESP_IO_EXPANDER_I2C_CH422G_ADDRESS)
#define ESP_PANEL_EXPANDER_HOST_ID         (0)
#define ESP_PANEL_EXPANDER_I2C_CLK_HZ      (400 * 1000)
#define ESP_PANEL_EXPANDER_I2C_SCL_PULLUP  (0)
#define ESP_PANEL_EXPANDER_I2C_SDA_PULLUP  (0)
#define ESP_PANEL_EXPANDER_I2C_IO_SCL      (9)
#define ESP_PANEL_EXPANDER_I2C_IO_SDA      (8)
#endif

#define ESP_PANEL_BOARD_CUSTOM_FILE_VERSION_MAJOR 0
#define ESP_PANEL_BOARD_CUSTOM_FILE_VERSION_MINOR 1
#define ESP_PANEL_BOARD_CUSTOM_FILE_VERSION_PATCH 4

#define ESP_PANEL_BEGIN_LCD_START_FUNCTION(panel)                         \
  do {                                                                   \
    ESP_IOExpander* expander = (panel)->getExpander();                   \
    if (expander != nullptr) {                                           \
      expander->digitalWrite(3, 0);                                      \
      esp_rom_delay_us(20 * 1000);                                       \
      expander->digitalWrite(3, 1);                                      \
      esp_rom_delay_us(120 * 1000);                                      \
    }                                                                    \
  } while (0)

#endif
