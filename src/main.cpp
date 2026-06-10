#include <Arduino.h>
#include <ESP_IOExpander_Library.h>
#include <ESP_Panel_Library.h>
#include <lvgl.h>

#include "board_config.h"
#include "lvgl_port_v8.h"
#include "mesh_service.h"
#include "ui.h"

namespace {

constexpr uint16_t kLcdWidth = 800;
constexpr uint16_t kLcdHeight = 480;
constexpr uint32_t kPixelClockHz = 16 * 1000 * 1000;
constexpr int kTouchIntGpio = 4;
ESP_PanelBus_RGB* g_rgb_bus = nullptr;
ESP_PanelLcd* g_lcd = nullptr;
ESP_PanelBus_I2C* g_touch_bus = nullptr;
ESP_PanelTouch_GT911* g_touch = nullptr;
volatile bool g_touch_pressed = false;
volatile uint16_t g_touch_x = 0;
volatile uint16_t g_touch_y = 0;
uint32_t g_last_ui_refresh_ms = 0;
MeshService g_mesh;
AppUi g_ui;
bool g_mesh_begin_requested = false;

}  // namespace

ESP_IOExpander_CH422G* g_panel_expander = nullptr;

namespace {

void initExpander() {
  g_panel_expander = new ESP_IOExpander_CH422G(
      static_cast<i2c_port_t>(board_config::kI2cPort),
      ESP_IO_EXPANDER_I2C_CH422G_ADDRESS,
      board_config::kI2cScl,
      board_config::kI2cSda);
  g_panel_expander->init();
  g_panel_expander->begin();
  g_panel_expander->enableAllIO_Output();
  g_panel_expander->digitalWrite(board_config::kTouchResetExio, 1);
  g_panel_expander->digitalWrite(board_config::kLcdResetExio, 1);
  g_panel_expander->digitalWrite(board_config::kBacklightExio, 1);
}

void initDisplay() {
  g_rgb_bus = new ESP_PanelBus_RGB(
      kLcdWidth, kLcdHeight,
      14, 38, 18, 17, 10, 39, 0, 45,
      48, 47, 21, 1, 2, 42, 41, 40,
      46, 3, 7, 5, -1);
  g_rgb_bus->configRgbTimingFreqHz(kPixelClockHz);
  g_rgb_bus->configRgbTimingPorch(4, 8, 8, 4, 8, 8);
  g_rgb_bus->configRgbTimingFlags(false, false, false, true, false);
  g_rgb_bus->begin();

  g_lcd = new ESP_PanelLcd_ST7262(g_rgb_bus, 16, -1);
  g_lcd->init();
  g_lcd->reset();
  g_lcd->begin();
}

void resetTouchForAddress0x5D() {
  pinMode(kTouchIntGpio, OUTPUT);
  digitalWrite(kTouchIntGpio, LOW);
  g_panel_expander->digitalWrite(board_config::kTouchResetExio, 0);
  delay(10);
  g_panel_expander->digitalWrite(board_config::kTouchResetExio, 1);
  delay(55);
  pinMode(kTouchIntGpio, INPUT);
}

bool initTouch() {
  resetTouchForAddress0x5D();

  esp_lcd_panel_io_i2c_config_t io_config = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
  g_touch_bus = new ESP_PanelBus_I2C(io_config, static_cast<i2c_port_t>(board_config::kI2cPort));
  if ((g_touch_bus == nullptr) || !g_touch_bus->begin()) {
    Serial.println("Touch bus begin failed");
    return false;
  }

  esp_lcd_touch_config_t touch_config = {
      .x_max = kLcdWidth,
      .y_max = kLcdHeight,
      .rst_gpio_num = GPIO_NUM_NC,
      .int_gpio_num = GPIO_NUM_NC,
      .levels =
          {
              .reset = 0,
              .interrupt = 0,
          },
      .flags =
          {
              .swap_xy = 0,
              .mirror_x = 0,
              .mirror_y = 0,
          },
      .interrupt_callback = nullptr,
      .user_data = nullptr,
  };

  g_touch = new ESP_PanelTouch_GT911(g_touch_bus, touch_config);
  if ((g_touch == nullptr) || !g_touch->init() || !g_touch->begin()) {
    Serial.println("GT911 begin failed");
    return false;
  }

  Serial.println("GT911 driver ready on shared I2C0");
  return true;
}

void pollTouchDebug() {
  if (g_touch == nullptr) {
    return;
  }

  ESP_PanelTouchPoint point {};
  int result = g_touch->readPoints(&point, 1, 0);
  if (result > 0) {
    g_touch_pressed = true;
    g_touch_x = point.x;
    g_touch_y = point.y;
  } else {
    g_touch_pressed = false;
  }
}

bool readCachedTouch(LvglTouchPoint* point) {
  if (point == nullptr) {
    return false;
  }
  point->pressed = g_touch_pressed;
  point->x = g_touch_x;
  point->y = g_touch_y;
  return true;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  Serial.println("WaveMesh recovery boot");

  initExpander();
  initDisplay();

  if (g_lcd != nullptr) {
    g_lcd->colorBarTest(kLcdWidth, kLcdHeight);
  }

  bool touch_ready = initTouch();

  if (!lvgl_port_init(g_lcd, touch_ready ? readCachedTouch : nullptr)) {
    Serial.println("LVGL port init failed");
    return;
  }

  lvgl_port_lock(-1);
  g_ui.beginBoot();
  lv_timer_handler();
  lv_refr_now(nullptr);
  lvgl_port_unlock();

  delay(700);
  g_mesh.setPanelReady(true);

  lvgl_port_lock(-1);
  g_ui.finishBoot(&g_mesh);
  lv_obj_invalidate(lv_scr_act());
  lv_timer_handler();
  lv_refr_now(nullptr);
  lvgl_port_unlock();
  g_last_ui_refresh_ms = millis();

  Serial.println("WaveMesh recovery UI ready");
}

void loop() {
  if (!g_mesh_begin_requested) {
    g_mesh.begin(false);
    g_mesh_begin_requested = true;
  }

  g_mesh.loop();
  if (lvgl_port_lock(0)) {
    pollTouchDebug();
    uint32_t now = millis();
    if (now - g_last_ui_refresh_ms >= 350) {
      g_ui.refresh();
      g_last_ui_refresh_ms = now;
    }
    lvgl_port_unlock();
  }

  uint32_t delay_ms = lvgl_port_timer_handler();
  if (delay_ms > 10) {
    delay_ms = 10;
  }
  delay(delay_ms);
}
