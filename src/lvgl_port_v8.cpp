#include "lvgl_port_v8.h"

#include <Arduino.h>

namespace {

static SemaphoreHandle_t lvgl_mux = nullptr;
static LvglTouchReadFn lvgl_touch_read_fn = nullptr;

void flush_callback(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* color_map) {
  auto* lcd = static_cast<ESP_PanelLcd*>(drv->user_data);
  lcd->drawBitmap(area->x1, area->y1, area->x2 - area->x1 + 1, area->y2 - area->y1 + 1,
                  reinterpret_cast<const uint8_t*>(color_map));
  if (lcd->getBus()->getType() == ESP_PANEL_BUS_TYPE_RGB) {
    lv_disp_flush_ready(drv);
  }
}

void update_callback(lv_disp_drv_t* drv) {
  auto* lcd = static_cast<ESP_PanelLcd*>(drv->user_data);
  static bool init_mirror_x = lcd->getMirrorXFlag();
  static bool init_mirror_y = lcd->getMirrorYFlag();
  static bool init_swap_xy = lcd->getSwapXYFlag();

  switch (drv->rotated) {
    case LV_DISP_ROT_NONE:
      lcd->swapXY(init_swap_xy);
      lcd->mirrorX(init_mirror_x);
      lcd->mirrorY(init_mirror_y);
      break;
    case LV_DISP_ROT_90:
      lcd->swapXY(!init_swap_xy);
      lcd->mirrorX(init_mirror_x);
      lcd->mirrorY(!init_mirror_y);
      break;
    case LV_DISP_ROT_180:
      lcd->swapXY(init_swap_xy);
      lcd->mirrorX(!init_mirror_x);
      lcd->mirrorY(!init_mirror_y);
      break;
    case LV_DISP_ROT_270:
      lcd->swapXY(!init_swap_xy);
      lcd->mirrorX(!init_mirror_x);
      lcd->mirrorY(init_mirror_y);
      break;
  }
}

void rounder_callback(lv_disp_drv_t* drv, lv_area_t* area) {
  auto* lcd = static_cast<ESP_PanelLcd*>(drv->user_data);
  uint8_t x_align = lcd->getXCoordAlign();
  uint8_t y_align = lcd->getYCoordAlign();

  if (x_align > 1) {
    area->x1 = (area->x1 / x_align) * x_align;
    area->x2 = ((area->x2 + x_align - 1) / x_align + 1) * x_align - 1;
  }
  if (y_align > 1) {
    area->y1 = (area->y1 / y_align) * y_align;
    area->y2 = ((area->y2 + y_align - 1) / y_align + 1) * y_align - 1;
  }
}

void touchpad_read(lv_indev_drv_t* indev_drv, lv_indev_data_t* data) {
  LV_UNUSED(indev_drv);
  if (lvgl_touch_read_fn == nullptr) {
    data->state = LV_INDEV_STATE_RELEASED;
    return;
  }

  LvglTouchPoint point {};
  if (lvgl_touch_read_fn(&point) && point.pressed) {
    data->point.x = point.x;
    data->point.y = point.y;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

lv_disp_t* display_init(ESP_PanelLcd* lcd) {
  static lv_disp_draw_buf_t disp_buf;
  static lv_disp_drv_t disp_drv;
  static void* buf[LVGL_PORT_BUFFER_NUM];

  for (int i = 0; i < LVGL_PORT_BUFFER_NUM; ++i) {
    buf[i] = heap_caps_malloc(LVGL_PORT_BUFFER_SIZE * sizeof(lv_color_t), LVGL_PORT_BUFFER_MALLOC_CAPS);
    if (buf[i] == nullptr) {
      return nullptr;
    }
  }

  lv_disp_draw_buf_init(&disp_buf, buf[0], buf[1], LVGL_PORT_BUFFER_SIZE);
  lv_disp_drv_init(&disp_drv);
  disp_drv.flush_cb = flush_callback;
  disp_drv.drv_update_cb = update_callback;
  disp_drv.hor_res = LVGL_PORT_DISP_WIDTH;
  disp_drv.ver_res = LVGL_PORT_DISP_HEIGHT;
  disp_drv.draw_buf = &disp_buf;
  disp_drv.user_data = lcd;
  if (lcd->getXCoordAlign() > 1 || lcd->getYCoordAlign() > 1) {
    disp_drv.rounder_cb = rounder_callback;
  }
  return lv_disp_drv_register(&disp_drv);
}

lv_indev_t* indev_init() {
  static lv_indev_drv_t indev_drv;
  lv_indev_drv_init(&indev_drv);
  indev_drv.type = LV_INDEV_TYPE_POINTER;
  indev_drv.read_cb = touchpad_read;
  return lv_indev_drv_register(&indev_drv);
}

#if !LV_TICK_CUSTOM
void tick_increment(void* arg) {
  LV_UNUSED(arg);
  lv_tick_inc(LVGL_PORT_TICK_PERIOD_MS);
}

esp_err_t tick_init() {
  const esp_timer_create_args_t args = {
      .callback = &tick_increment,
      .arg = nullptr,
      .dispatch_method = ESP_TIMER_TASK,
      .name = "lvgl_tick",
      .skip_unhandled_events = false,
  };
  esp_timer_handle_t timer = nullptr;
  ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
  return esp_timer_start_periodic(timer, LVGL_PORT_TICK_PERIOD_MS * 1000);
}
#endif

}  // namespace

bool lvgl_port_init(ESP_PanelLcd* lcd, LvglTouchReadFn touch_read_fn) {
  if (lcd == nullptr || lcd->getHandle() == nullptr) {
    return false;
  }
  lvgl_touch_read_fn = touch_read_fn;

  lv_init();
#if !LV_TICK_CUSTOM
  if (tick_init() != ESP_OK) {
    return false;
  }
#endif

  if (display_init(lcd) == nullptr) {
    return false;
  }

  if (touch_read_fn != nullptr) {
    if (indev_init() == nullptr) {
      return false;
    }
  }

  lvgl_mux = xSemaphoreCreateRecursiveMutex();
  if (lvgl_mux == nullptr) {
    return false;
  }
  return true;
}

bool lvgl_port_lock(int timeout_ms) {
  if (lvgl_mux == nullptr) {
    return false;
  }
  TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
  return xSemaphoreTakeRecursive(lvgl_mux, ticks) == pdTRUE;
}

bool lvgl_port_unlock(void) {
  if (lvgl_mux == nullptr) {
    return false;
  }
  xSemaphoreGiveRecursive(lvgl_mux);
  return true;
}

uint32_t lvgl_port_timer_handler(void) {
  uint32_t delay_ms = LVGL_PORT_TASK_MAX_DELAY_MS;
  if (lvgl_port_lock(-1)) {
    delay_ms = lv_timer_handler();
    lvgl_port_unlock();
  }
  if (delay_ms > LVGL_PORT_TASK_MAX_DELAY_MS) {
    delay_ms = LVGL_PORT_TASK_MAX_DELAY_MS;
  } else if (delay_ms < LVGL_PORT_TASK_MIN_DELAY_MS) {
    delay_ms = LVGL_PORT_TASK_MIN_DELAY_MS;
  }
  return delay_ms;
}
