#pragma once

#include <ESP_Panel_Library.h>
#include <lvgl.h>

#define LVGL_PORT_DISP_WIDTH                    (ESP_PANEL_LCD_WIDTH)
#define LVGL_PORT_DISP_HEIGHT                   (ESP_PANEL_LCD_HEIGHT)
#define LVGL_PORT_TICK_PERIOD_MS                (2)

#define LVGL_PORT_BUFFER_MALLOC_CAPS            (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#define LVGL_PORT_BUFFER_SIZE                   (LVGL_PORT_DISP_WIDTH * 20)
#define LVGL_PORT_BUFFER_NUM                    (2)

#define LVGL_PORT_TASK_MAX_DELAY_MS             (500)
#define LVGL_PORT_TASK_MIN_DELAY_MS             (2)
#define LVGL_PORT_TASK_STACK_SIZE               (6 * 1024)
#define LVGL_PORT_TASK_PRIORITY                 (2)
#define LVGL_PORT_TASK_CORE                     (-1)

#define LVGL_PORT_AVOID_TEARING_MODE            (0)
#define LVGL_PORT_ROTATION_DEGREE               (0)

#if LVGL_PORT_AVOID_TEARING_MODE != 0
  #define LVGL_PORT_AVOID_TEAR                  (1)
#endif

#ifdef __cplusplus
struct LvglTouchPoint {
  bool pressed;
  uint16_t x;
  uint16_t y;
};
typedef bool (*LvglTouchReadFn)(LvglTouchPoint* point);
#endif

#ifdef __cplusplus
extern "C" {
#endif

bool lvgl_port_init(ESP_PanelLcd *lcd, LvglTouchReadFn touch_read_fn);
bool lvgl_port_lock(int timeout_ms);
bool lvgl_port_unlock(void);
uint32_t lvgl_port_timer_handler(void);

#ifdef __cplusplus
}
#endif
