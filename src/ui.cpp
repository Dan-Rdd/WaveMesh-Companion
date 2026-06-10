#include "ui.h"

#include <Arduino.h>
#include "board_config.h"
#include <cstdint>
#include <cstdio>
#include <extra/libs/qrcode/lv_qrcode.h>

namespace {

AppUi* g_ui = nullptr;

void set_label_text(lv_obj_t* obj, const char* text) {
  if (obj != nullptr) {
    lv_label_set_text(obj, text);
  }
}

void sanitize_display_text(const char* input, char* output, size_t out_size) {
  if (output == nullptr || out_size == 0) {
    return;
  }
  output[0] = '\0';
  if (input == nullptr) {
    return;
  }

  size_t out = 0;
  for (size_t i = 0; input[i] != '\0' && out + 1 < out_size; ++i) {
    const unsigned char c = static_cast<unsigned char>(input[i]);
    if (c >= 32 && c <= 126) {
      output[out++] = static_cast<char>(c);
    } else if (c == '\r' || c == '\n' || c == '\t') {
      if (out > 0 && output[out - 1] != ' ') {
        output[out++] = ' ';
      }
    }
  }
  output[out] = '\0';
}

}  // namespace

void AppUi::beginBoot() {
  service_ = nullptr;
  g_ui = this;
  boot_overlay_hidden_ = false;
  boot_overlay_ = nullptr;
  boot_status_ = nullptr;
  boot_hint_ = nullptr;

  buildTheme();

  lv_obj_t* screen = lv_scr_act();
  lv_obj_set_style_bg_color(screen, lv_color_hex(0xF4EFE8), 0);
  lv_obj_set_style_bg_grad_color(screen, lv_color_hex(0xD6EBE5), 0);
  lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_VER, 0);

  buildBootOverlay(screen);
  boot_started_ms_ = millis();
}

void AppUi::finishBoot(MeshService* service) {
  service_ = service;
  Serial.println("UI: finishBoot start");

  lv_obj_t* screen = lv_scr_act();

  lv_obj_t* header = lv_obj_create(screen);
  lv_obj_remove_style_all(header);
  lv_obj_set_size(header, lv_pct(100), 60);
  lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_style_bg_opa(header, LV_OPA_TRANSP, 0);

  lv_obj_t* title = lv_label_create(header);
  lv_label_set_text(title, "WaveMesh OS");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(title, lv_color_hex(0x173C3A), 0);
  lv_obj_align(title, LV_ALIGN_LEFT_MID, 18, 0);

  status_chip_ = lv_label_create(header);
  lv_obj_set_style_bg_color(status_chip_, lv_color_hex(0xFF8E6E), 0);
  lv_obj_set_style_bg_opa(status_chip_, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(status_chip_, 18, 0);
  lv_obj_set_style_pad_hor(status_chip_, 14, 0);
  lv_obj_set_style_pad_ver(status_chip_, 8, 0);
  lv_obj_set_style_text_color(status_chip_, lv_color_white(), 0);
  lv_obj_align(status_chip_, LV_ALIGN_RIGHT_MID, -16, 0);

  lv_obj_t* tabs = lv_tabview_create(screen, LV_DIR_TOP, 44);
  lv_obj_set_size(tabs, lv_pct(100), 412);
  lv_obj_align(tabs, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_add_style(tabs, &surface_style_, 0);

  Serial.println("UI: build Home");
  buildHomeTab(lv_tabview_add_tab(tabs, "Home"));
  Serial.println("UI: build Chats");
  buildChatTab(lv_tabview_add_tab(tabs, "Chats"));
  Serial.println("UI: build Nodes");
  buildNodesTab(lv_tabview_add_tab(tabs, "Nodes"));
  Serial.println("UI: build Radio");
  buildRadioTab(lv_tabview_add_tab(tabs, "Radio"));
  Serial.println("UI: build Settings");
  buildSettingsTab(lv_tabview_add_tab(tabs, "Settings"));

  keyboard_ = lv_keyboard_create(screen);
  lv_obj_set_size(keyboard_, lv_pct(100), 260);
  lv_obj_align(keyboard_, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_add_flag(keyboard_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(keyboard_, onKeyboardEvent, LV_EVENT_ALL, nullptr);

  buildChannelModals(screen);
  buildContactModals(screen);
  buildBleModal(screen);
  buildRadioPresetModal(screen);
  buildChatThreadModal(screen);
  Serial.println("UI: finishBoot done");

  refresh();
}

void AppUi::refresh() {
  updateBootOverlay();
  if (service_ == nullptr) {
    return;
  }

  const MeshStats& stats = service_->stats();
  if (!stats.panel_ready) {
    set_label_text(status_chip_, "Panel boot");
  } else if (!stats.lora_ready) {
    set_label_text(status_chip_, "Radio start");
  } else {
    set_label_text(status_chip_, "Mesh linked");
  }
  refreshChannelUi();

  char buffer[256];
  snprintf(buffer, sizeof(buffer),
           "%s\nDestination: %s\nKnown contacts: %lu\nLocal messages: %lu",
           service_->nodeName(), service_->destination(),
           static_cast<unsigned long>(service_->contactCount()),
           static_cast<unsigned long>(service_->messageCount()));
  set_label_text(home_summary_, buffer);

    snprintf(buffer, sizeof(buffer),
             "Mode: %s\nPanel: %s\nMeshCore core: %s\nKnown peers: %lu\nKnown contacts: %lu\nCached messages: %lu",
             stats.mode,
             stats.panel_ready ? "online" : "offline",
             stats.upstream_meshcore_present ? "linked" : "starting",
             static_cast<unsigned long>(service_->nodeCount()),
             static_cast<unsigned long>(service_->contactCount()),
             static_cast<unsigned long>(service_->messageCount()));
  set_label_text(home_detail_, buffer);

  const size_t contact_count = service_->contactCount();
  const size_t node_count = service_->nodeCount();
  const size_t message_count = service_->messageCount();
  const size_t channel_count = service_->channelCount();
  const bool active_target_is_channel = service_->activeTargetIsChannel();
  const size_t active_channel_index = service_->activeChannelIndex();
  const size_t active_contact_index = service_->activeContactIndex();
  const bool counts_changed = contact_count != last_contact_count_ ||
                              node_count != last_node_count_ ||
                              message_count != last_message_count_ ||
                              channel_count != last_channel_count_;
  const bool selection_changed = active_target_is_channel != last_active_target_is_channel_ ||
                                 active_channel_index != last_active_channel_index_ ||
                                 active_contact_index != last_active_contact_index_;
  const bool syncing_contacts = strcmp(stats.mode, "BLE contacts") == 0;
  if (syncing_contacts) {
    heavy_refresh_deferred_ = true;
    return;
  }

  const bool force_rebuild = heavy_refresh_deferred_;
  const uint32_t heavy_refresh_interval_ms = syncing_contacts ? 1500U : 350U;
  const uint32_t now = millis();
  if ((force_rebuild || counts_changed || selection_changed || last_heavy_refresh_ms_ == 0) &&
      (force_rebuild || now - last_heavy_refresh_ms_ >= heavy_refresh_interval_ms || selection_changed || last_heavy_refresh_ms_ == 0)) {
    populateConversationList();
    populateActiveChatMessages();

    constexpr size_t kMaxNodeRows = 48;
    lv_obj_clean(node_list_);
    size_t node_rows = service_->nodeCount() < kMaxNodeRows ? service_->nodeCount() : kMaxNodeRows;
    for (size_t i = 0; i < node_rows; ++i) {
      const MeshNode& node = service_->nodeAt(i);
      snprintf(buffer, sizeof(buffer), "%s  RSSI %d  SNR %d\n%s", node.name, node.rssi, node.snr, node.route);
      lv_list_add_text(node_list_, buffer);
    }
    if (service_->nodeCount() > node_rows) {
      snprintf(buffer, sizeof(buffer), "%lu more nodes not shown",
               static_cast<unsigned long>(service_->nodeCount() - node_rows));
      lv_list_add_text(node_list_, buffer);
    }

    last_contact_count_ = contact_count;
    last_node_count_ = node_count;
    last_message_count_ = message_count;
    last_channel_count_ = channel_count;
    last_active_target_is_channel_ = active_target_is_channel;
    last_active_channel_index_ = active_channel_index;
    last_active_contact_index_ = active_contact_index;
    last_heavy_refresh_ms_ = now;
    heavy_refresh_deferred_ = false;
  }

  snprintf(buffer, sizeof(buffer),
           "Freq %.1f MHz\nBW %.0f kHz  SF %d  CR 4/%d\nTX power %d dBm\nPackets sent %lu\nPin map: CS IO%d / RST IO%d / DIO0 IO%d",
           stats.frequency_mhz, stats.bandwidth_khz, stats.spreading_factor, stats.coding_rate,
           stats.tx_power_dbm, static_cast<unsigned long>(stats.sent_packets),
           board_config::kLoraCs, board_config::kLoraReset, board_config::kLoraDio0);
  set_label_text(radio_label_, buffer);
  int active_preset = service_->activeRadioPresetIndex();
  if (active_preset >= 0) {
    const MeshRadioPreset& preset = service_->radioPresetAt(active_preset);
    char preset_text[112];
    snprintf(preset_text, sizeof(preset_text), "Preset: %s | %s", preset.tag, preset.title);
    set_label_text(radio_preset_label_, preset_text);
  } else {
    set_label_text(radio_preset_label_, "Preset: Custom");
  }
}

void AppUi::onComposeClicked(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->showActiveChatThread();
    g_ui->showKeyboard(g_ui->compose_textarea_);
  }
}

void AppUi::onSendClicked(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }

  const char* text = lv_textarea_get_text(g_ui->compose_textarea_);
  if (g_ui->service_->sendMessage(text)) {
    lv_textarea_set_text(g_ui->compose_textarea_, "");
  }
  g_ui->hideKeyboard();
  g_ui->refresh();
}

void AppUi::onKeyboardEvent(lv_event_t* event) {
  if (g_ui == nullptr) {
    return;
  }

  const lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_READY) {
    if (g_ui->last_keyboard_target_ == g_ui->node_name_textarea_ ||
        g_ui->last_keyboard_target_ == g_ui->ble_pin_textarea_) {
      onSettingsChanged(event);
    }
    g_ui->hideKeyboard();
  } else if (code == LV_EVENT_CANCEL) {
    g_ui->hideKeyboard();
  }
}

void AppUi::onTextAreaFocused(lv_event_t* event) {
  if (g_ui == nullptr) {
    return;
  }
  g_ui->showKeyboard(lv_event_get_target(event));
}

void AppUi::onSettingsChanged(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }
  g_ui->service_->setNodeName(lv_textarea_get_text(g_ui->node_name_textarea_));
  if (g_ui->ble_pin_textarea_ != nullptr) {
    g_ui->service_->setBlePin(lv_textarea_get_text(g_ui->ble_pin_textarea_));
  }
  g_ui->refresh();
}

void AppUi::onSettingsSave(lv_event_t* event) {
  onSettingsChanged(event);
  if (g_ui != nullptr) {
    g_ui->hideKeyboard();
  }
}

void AppUi::onOpenChannelPicker(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->showChannelPicker();
  }
}

void AppUi::onOpenChannelCreate(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->showChannelCreate();
  }
}

void AppUi::onOpenChannelExport(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->showChannelExport();
  }
}

void AppUi::onOpenContactPicker(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->showContactPicker();
  }
}

void AppUi::onOpenContactCreate(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->showContactCreate();
  }
}

void AppUi::onOpenContactExport(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr && g_ui->service_ != nullptr) {
    if (g_ui->service_->activeTargetIsChannel()) {
      g_ui->showChannelExport();
    } else {
      g_ui->showContactExport();
    }
  }
}

void AppUi::onOpenBlePicker(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->showBlePicker();
  }
}

void AppUi::onOpenRadioPresetPicker(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->showRadioPresetPicker();
  }
}

void AppUi::onSendZeroHopAdvert(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }
  g_ui->service_->sendSelfAdvert(false);
  g_ui->refresh();
}

void AppUi::onSendFloodAdvert(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }
  g_ui->service_->sendSelfAdvert(true);
  g_ui->refresh();
}

void AppUi::onClearChat(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }
  if (g_ui->service_->clearActiveConversationHistory()) {
    g_ui->refresh();
  }
}

void AppUi::onContactSearchChanged(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->populateContactPicker();
  }
}

void AppUi::onContactFilterRelevant(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->contact_filter_relevant_ = true;
    g_ui->populateContactPicker();
  }
}

void AppUi::onContactFilterAll(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->contact_filter_relevant_ = false;
    g_ui->populateContactPicker();
  }
}

void AppUi::onDeleteChannel(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }

  if (g_ui->service_->deleteChannel(g_ui->service_->activeChannelIndex())) {
    g_ui->hideModal();
    g_ui->refresh();
  }
}

void AppUi::onChannelSelected(lv_event_t* event) {
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }
  uintptr_t raw_index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
  if (g_ui->service_->setActiveChannel(static_cast<size_t>(raw_index))) {
    g_ui->hideModal();
    g_ui->refresh();
  }
}

void AppUi::onContactSelected(lv_event_t* event) {
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }
  uintptr_t raw_index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
  if (g_ui->service_->setActiveContact(static_cast<size_t>(raw_index))) {
    g_ui->hideModal();
    g_ui->refresh();
  }
}

void AppUi::onConversationSelected(lv_event_t* event) {
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }

  intptr_t raw_index = reinterpret_cast<intptr_t>(lv_event_get_user_data(event));
  if (raw_index >= 0) {
    g_ui->service_->setActiveChannel(static_cast<size_t>(raw_index));
  } else {
    g_ui->service_->setActiveContact(static_cast<size_t>((-raw_index) - 1));
  }
  g_ui->showActiveChatThread();
  g_ui->refresh();
}

void AppUi::onRadioPresetSelected(lv_event_t* event) {
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }
  uintptr_t raw_index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
  if (g_ui->service_->applyRadioPreset(static_cast<size_t>(raw_index))) {
    g_ui->hideModal();
    g_ui->refresh();
  }
}

void AppUi::onCreateChannelConfirm(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }

  const char* name = lv_textarea_get_text(g_ui->channel_name_textarea_);
  const char* psk = lv_textarea_get_text(g_ui->channel_psk_textarea_);
  if (g_ui->service_->createChannel(name, psk)) {
    lv_textarea_set_text(g_ui->channel_name_textarea_, "");
    lv_textarea_set_text(g_ui->channel_psk_textarea_, "");
    g_ui->hideKeyboard();
    g_ui->hideModal();
    g_ui->refresh();
  }
}

void AppUi::onCreateContactConfirm(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }

  const char* name = lv_textarea_get_text(g_ui->contact_name_textarea_);
  const char* key = lv_textarea_get_text(g_ui->contact_key_textarea_);
  const char* type_text = lv_textarea_get_text(g_ui->contact_type_textarea_);
  uint8_t type = static_cast<uint8_t>(atoi(type_text));
  if (type == 0) {
    type = 1;
  }

  if (g_ui->service_->createContact(name, key, type)) {
    lv_textarea_set_text(g_ui->contact_name_textarea_, "");
    lv_textarea_set_text(g_ui->contact_key_textarea_, "");
    lv_textarea_set_text(g_ui->contact_type_textarea_, "1");
    g_ui->hideKeyboard();
    g_ui->hideModal();
    g_ui->refresh();
  }
}

void AppUi::onBlePeerSelected(lv_event_t* event) {
  if (g_ui == nullptr || g_ui->service_ == nullptr) {
    return;
  }
  uintptr_t raw_index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
  if (g_ui->service_->connectBlePeer(static_cast<size_t>(raw_index))) {
    g_ui->hideModal();
    g_ui->refresh();
  }
}

void AppUi::onModalClose(lv_event_t* event) {
  LV_UNUSED(event);
  if (g_ui != nullptr) {
    g_ui->hideModal();
  }
}

void AppUi::showKeyboard(lv_obj_t* target) {
  if (keyboard_ == nullptr || target == nullptr) {
    return;
  }
  last_keyboard_target_ = target;
  lv_keyboard_set_textarea(keyboard_, target);
  lv_obj_clear_flag(keyboard_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(keyboard_);
  lv_obj_scroll_to_view(target, LV_ANIM_OFF);
  lv_obj_add_state(target, LV_STATE_FOCUSED);
  setComposeLifted(target == compose_textarea_);
}

void AppUi::hideKeyboard() {
  if (keyboard_ != nullptr) {
    lv_obj_add_flag(keyboard_, LV_OBJ_FLAG_HIDDEN);
  }
  last_keyboard_target_ = nullptr;
  setComposeLifted(false);
}

void AppUi::buildBootOverlay(lv_obj_t* parent) {
  boot_overlay_ = lv_obj_create(parent);
  lv_obj_remove_style_all(boot_overlay_);
  lv_obj_set_size(boot_overlay_, lv_pct(100), lv_pct(100));
  lv_obj_center(boot_overlay_);
  lv_obj_set_style_bg_color(boot_overlay_, lv_color_hex(0x102826), 0);
  lv_obj_set_style_bg_grad_color(boot_overlay_, lv_color_hex(0x2F7A70), 0);
  lv_obj_set_style_bg_grad_dir(boot_overlay_, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_opa(boot_overlay_, LV_OPA_COVER, 0);

  lv_obj_t* halo_a = lv_obj_create(boot_overlay_);
  lv_obj_remove_style_all(halo_a);
  lv_obj_set_size(halo_a, 240, 240);
  lv_obj_align(halo_a, LV_ALIGN_TOP_RIGHT, 80, -70);
  lv_obj_set_style_radius(halo_a, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(halo_a, lv_color_hex(0x63D1B8), 0);
  lv_obj_set_style_bg_opa(halo_a, LV_OPA_20, 0);

  lv_obj_t* halo_b = lv_obj_create(boot_overlay_);
  lv_obj_remove_style_all(halo_b);
  lv_obj_set_size(halo_b, 320, 320);
  lv_obj_align(halo_b, LV_ALIGN_BOTTOM_LEFT, -90, 90);
  lv_obj_set_style_radius(halo_b, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(halo_b, lv_color_hex(0xF7B36A), 0);
  lv_obj_set_style_bg_opa(halo_b, LV_OPA_20, 0);

  lv_obj_t* mark = lv_label_create(boot_overlay_);
  lv_label_set_text(mark, "WM");
  lv_obj_set_style_text_font(mark, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(mark, lv_color_hex(0xF7F8F4), 0);
  lv_obj_align(mark, LV_ALIGN_CENTER, 0, -74);

  lv_obj_t* title = lv_label_create(boot_overlay_);
  lv_label_set_text(title, "WaveMesh OS");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(title, lv_color_hex(0xFFF8EF), 0);
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -8);

  boot_status_ = lv_label_create(boot_overlay_);
  lv_label_set_text(boot_status_, "Bringing up panel and mesh radio");
  lv_obj_set_style_text_color(boot_status_, lv_color_hex(0xDDF5EF), 0);
  lv_obj_set_style_text_font(boot_status_, &lv_font_montserrat_16, 0);
  lv_obj_align(boot_status_, LV_ALIGN_CENTER, 0, 28);

  boot_hint_ = lv_label_create(boot_overlay_);
  lv_label_set_text(boot_hint_, "SPI 12/13/11  •  LoRa CS 35  RST 36  DIO0 37");
  lv_obj_set_style_text_color(boot_hint_, lv_color_hex(0xBFE2DA), 0);
  lv_obj_set_style_text_font(boot_hint_, &lv_font_montserrat_14, 0);
  lv_obj_align(boot_hint_, LV_ALIGN_CENTER, 0, 62);
  lv_label_set_text(boot_hint_, "SPI 12/13/11  |  LoRa CS IO15  RST IO16  DIO0 IO6");
}

void AppUi::updateBootOverlay() {
  if (boot_overlay_ == nullptr || boot_overlay_hidden_) {
    return;
  }

  if (service_ == nullptr) {
    if (boot_status_ != nullptr) {
      lv_label_set_text(boot_status_, "Starting panel services");
    }
    return;
  }

  const MeshStats& stats = service_->stats();
  if (boot_status_ != nullptr) {
    if (!stats.panel_ready) {
      lv_label_set_text(boot_status_, "Warming up display pipeline");
    } else if (!stats.lora_ready) {
      lv_label_set_text(boot_status_, "Panel online, starting BLE companion");
    } else {
      lv_label_set_text(boot_status_, "Mesh radio linked, loading workspace");
    }
  }

  const bool boot_done = stats.panel_ready && (stats.lora_ready || millis() - boot_started_ms_ > 2400);
  if (!boot_done || millis() - boot_started_ms_ < 1800) {
    return;
  }

  lv_obj_fade_out(boot_overlay_, 380, 0);
  lv_obj_add_flag(boot_overlay_, LV_OBJ_FLAG_CLICKABLE);
  boot_overlay_hidden_ = true;
}

void AppUi::buildTheme() {
  lv_style_init(&surface_style_);
  lv_style_set_bg_color(&surface_style_, lv_color_hex(0xFFF9F3));
  lv_style_set_bg_opa(&surface_style_, LV_OPA_COVER);
  lv_style_set_border_width(&surface_style_, 0);
  lv_style_set_radius(&surface_style_, 26);
  lv_style_set_pad_all(&surface_style_, 10);

  lv_style_init(&card_style_);
  lv_style_set_bg_color(&card_style_, lv_color_hex(0xFFFDF9));
  lv_style_set_bg_opa(&card_style_, LV_OPA_COVER);
  lv_style_set_border_width(&card_style_, 0);
  lv_style_set_radius(&card_style_, 22);
  lv_style_set_pad_all(&card_style_, 14);
  lv_style_set_shadow_width(&card_style_, 18);
  lv_style_set_shadow_color(&card_style_, lv_color_hex(0xD7D2CA));
  lv_style_set_shadow_opa(&card_style_, LV_OPA_30);

  lv_style_init(&accent_btn_style_);
  lv_style_set_bg_color(&accent_btn_style_, lv_color_hex(0x1E7A70));
  lv_style_set_bg_grad_color(&accent_btn_style_, lv_color_hex(0x41A79B));
  lv_style_set_bg_grad_dir(&accent_btn_style_, LV_GRAD_DIR_HOR);
  lv_style_set_radius(&accent_btn_style_, 18);
  lv_style_set_text_color(&accent_btn_style_, lv_color_white());
  lv_style_set_border_width(&accent_btn_style_, 0);
}

lv_obj_t* AppUi::createCard(lv_obj_t* parent, const char* title, int width_pct) {
  lv_obj_t* card = lv_obj_create(parent);
  lv_obj_add_style(card, &card_style_, 0);
  lv_obj_set_width(card, lv_pct(width_pct));
  lv_obj_set_height(card, LV_SIZE_CONTENT);

  lv_obj_t* header = lv_label_create(card);
  lv_label_set_text(header, title);
  lv_obj_set_style_text_color(header, lv_color_hex(0x173C3A), 0);
  lv_obj_set_style_text_font(header, &lv_font_montserrat_18, 0);
  return card;
}

void AppUi::setComposeLifted(bool lifted) {
  if (compose_textarea_ == nullptr || send_button_ == nullptr || chat_list_ == nullptr) {
    return;
  }
  if (compose_lifted_ == lifted) {
    return;
  }

  compose_lifted_ = lifted;
  if (lifted) {
    lv_obj_set_size(chat_list_, lv_pct(100), 156);
    lv_obj_align(chat_list_, LV_ALIGN_TOP_MID, 0, 78);
    lv_obj_align(compose_textarea_, LV_ALIGN_BOTTOM_LEFT, 10, -182);
    lv_obj_align(send_button_, LV_ALIGN_BOTTOM_RIGHT, -10, -182);
  } else {
    lv_obj_set_size(chat_list_, lv_pct(100), 232);
    lv_obj_align(chat_list_, LV_ALIGN_TOP_MID, 0, 78);
    lv_obj_align(compose_textarea_, LV_ALIGN_BOTTOM_LEFT, 10, -10);
    lv_obj_align(send_button_, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
  }
}

void AppUi::refreshChannelUi() {
  if (service_ == nullptr) {
    return;
  }

  char target_name[96];
  sanitize_display_text(service_->activeTargetName(), target_name, sizeof(target_name));
  char buffer[160];
  snprintf(buffer, sizeof(buffer), "%s: %s",
             service_->activeTargetIsChannel() ? "Channel" : "DM",
             target_name);
  set_label_text(chat_target_label_, buffer);
  set_label_text(settings_channel_label_, buffer);
  set_label_text(destination_value_, service_->destination());
  if (service_->activeTargetIsChannel()) {
    set_label_text(chat_subtitle_label_, "Shared conversation on the active channel");
    lv_textarea_set_placeholder_text(compose_textarea_, "Send a message to the active channel");
  } else {
    set_label_text(chat_subtitle_label_, "Encrypted direct conversation");
    lv_textarea_set_placeholder_text(compose_textarea_, "Send a direct message");
  }
  if (delete_channel_button_ != nullptr) {
    bool allow_delete = service_->activeTargetIsChannel() &&
                        service_->canDeleteChannel(service_->activeChannelIndex());
    if (allow_delete) {
      lv_obj_clear_state(delete_channel_button_, LV_STATE_DISABLED);
      lv_obj_set_style_opa(delete_channel_button_, LV_OPA_COVER, 0);
    } else {
      lv_obj_add_state(delete_channel_button_, LV_STATE_DISABLED);
      lv_obj_set_style_opa(delete_channel_button_, LV_OPA_50, 0);
    }
  }
  if (clear_chat_button_ != nullptr) {
    bool has_messages = false;
    for (size_t i = 0; i < service_->messageCount(); ++i) {
      const MeshMessage& msg = service_->messageAt(i);
      if (service_->activeTargetIsChannel()) {
        has_messages = strcmp(msg.to, service_->activeChannelName()) == 0;
      } else {
        const char* contact = service_->activeContactName();
        const bool inbound = !msg.outgoing && strcmp(msg.from, contact) == 0 && strcmp(msg.to, service_->nodeName()) == 0;
        const bool outbound = msg.outgoing && strcmp(msg.to, contact) == 0;
        has_messages = inbound || outbound;
      }
      if (has_messages) {
        break;
      }
    }
    if (has_messages) {
      lv_obj_clear_state(clear_chat_button_, LV_STATE_DISABLED);
      lv_obj_set_style_opa(clear_chat_button_, LV_OPA_COVER, 0);
    } else {
      lv_obj_add_state(clear_chat_button_, LV_STATE_DISABLED);
      lv_obj_set_style_opa(clear_chat_button_, LV_OPA_50, 0);
    }
  }
}

void AppUi::populateConversationList() {
  if (service_ == nullptr || conversation_list_ == nullptr) {
    return;
  }

  constexpr size_t kMaxConversationRows = 32;
  lv_obj_clean(conversation_list_);
  size_t rows_added = 0;

  for (size_t i = 0; i < service_->channelCount(); ++i) {
    const MeshChannel& channel = service_->channelAt(i);
    if (channel.name[0] == '\0') {
      continue;
    }
    char preview[96] {};
    preview[0] = '\0';
    for (size_t m = service_->messageCount(); m > 0; --m) {
      const MeshMessage& msg = service_->messageAt(m - 1);
      if (strcmp(msg.to, channel.name) == 0) {
        sanitize_display_text(msg.body, preview, sizeof(preview));
        break;
      }
    }

    char label[160];
    snprintf(label, sizeof(label), "%s\n%s", channel.name, preview[0] != '\0' ? preview : "Tap to open conversation");
    lv_obj_t* btn = lv_list_add_btn(conversation_list_, nullptr, label);
    lv_obj_add_event_cb(btn, onConversationSelected, LV_EVENT_CLICKED, reinterpret_cast<void*>(i));
    rows_added++;
    if (service_->activeTargetIsChannel() && i == service_->activeChannelIndex()) {
      lv_obj_set_style_bg_color(btn, lv_color_hex(0xD9F0EA), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    }
  }

  size_t hidden_contact_rows = 0;
  for (size_t i = 0; i < service_->contactCount(); ++i) {
    const MeshContact& contact = service_->contactAt(i);
    char safe_contact_name[64];
    sanitize_display_text(contact.name, safe_contact_name, sizeof(safe_contact_name));
    char preview[96] {};
    preview[0] = '\0';
    for (size_t m = service_->messageCount(); m > 0; --m) {
      const MeshMessage& msg = service_->messageAt(m - 1);
      const bool inbound = !msg.outgoing && strcmp(msg.from, contact.name) == 0 && strcmp(msg.to, service_->nodeName()) == 0;
      const bool outbound = msg.outgoing && strcmp(msg.to, contact.name) == 0;
      if (inbound || outbound) {
        sanitize_display_text(msg.body, preview, sizeof(preview));
        break;
      }
    }

    const bool is_active_contact = !service_->activeTargetIsChannel() && i == service_->activeContactIndex();
    if (preview[0] == '\0' && !is_active_contact) {
      hidden_contact_rows++;
      continue;
    }
    if (rows_added >= kMaxConversationRows && !is_active_contact) {
      hidden_contact_rows++;
      continue;
    }

    char label[176];
    snprintf(label, sizeof(label), "%s\n%s", safe_contact_name, preview[0] != '\0' ? preview : "Direct message");
    intptr_t token = -static_cast<intptr_t>(i) - 1;
    lv_obj_t* btn = lv_list_add_btn(conversation_list_, nullptr, label);
    lv_obj_add_event_cb(btn, onConversationSelected, LV_EVENT_CLICKED, reinterpret_cast<void*>(token));
    rows_added++;
    if (!service_->activeTargetIsChannel() && i == service_->activeContactIndex()) {
      lv_obj_set_style_bg_color(btn, lv_color_hex(0xD9F0EA), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    }
  }

  if (hidden_contact_rows > 0) {
    char note[96];
    snprintf(note, sizeof(note), "%lu more contacts available in Contacts.",
             static_cast<unsigned long>(hidden_contact_rows));
    lv_list_add_text(conversation_list_, note);
  }
}

void AppUi::populateActiveChatMessages() {
  if (service_ == nullptr || chat_list_ == nullptr) {
    return;
  }

  lv_obj_clean(chat_list_);
  lv_obj_t* last_item = nullptr;

  for (size_t i = 0; i < service_->messageCount(); ++i) {
    const MeshMessage& msg = service_->messageAt(i);
    bool include = false;
    if (service_->activeTargetIsChannel()) {
      include = strcmp(msg.to, service_->activeChannelName()) == 0;
    } else {
      const char* contact = service_->activeContactName();
      const bool inbound_match = !msg.outgoing && strcmp(msg.from, contact) == 0 && strcmp(msg.to, service_->nodeName()) == 0;
      const bool outbound_match = msg.outgoing && strcmp(msg.to, contact) == 0;
      include = inbound_match || outbound_match;
    }
    if (!include) {
      continue;
    }

    char safe_from[64];
    char safe_body[160];
    sanitize_display_text(msg.outgoing ? "You" : msg.from, safe_from, sizeof(safe_from));
    sanitize_display_text(msg.body, safe_body, sizeof(safe_body));
    char bubble[240];
    snprintf(bubble, sizeof(bubble), "%s\n%s", safe_from, safe_body);
    last_item = lv_list_add_text(chat_list_, bubble);
    lv_label_set_long_mode(last_item, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(last_item, lv_pct(100));
    lv_obj_set_style_text_color(last_item, msg.outgoing ? lv_color_hex(0x17463F) : lv_color_hex(0x65483A), 0);
  }

  if (last_item != nullptr) {
    lv_obj_scroll_to_view(last_item, LV_ANIM_OFF);
  }
}

void AppUi::populateChannelPicker() {
  if (service_ == nullptr || channel_picker_list_ == nullptr) {
    return;
  }

  lv_obj_clean(channel_picker_list_);
  for (size_t i = 0; i < service_->channelCount(); ++i) {
    const MeshChannel& channel = service_->channelAt(i);
    if (channel.name[0] == '\0') {
      continue;
    }
    lv_obj_t* btn = lv_list_add_btn(channel_picker_list_, nullptr, channel.name);
    lv_obj_add_event_cb(btn, onChannelSelected, LV_EVENT_CLICKED, reinterpret_cast<void*>(i));
    if (i == service_->activeChannelIndex()) {
      lv_obj_set_style_bg_color(btn, lv_color_hex(0xD9F0EA), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    }
  }
}

void AppUi::populateContactPicker() {
  if (service_ == nullptr || contact_picker_list_ == nullptr) {
    return;
  }
  constexpr size_t kMaxRenderedContacts = 24;
  char search_text[48] {};
  if (contact_search_textarea_ != nullptr) {
    const char* raw_search = lv_textarea_get_text(contact_search_textarea_);
    if (raw_search != nullptr) {
      snprintf(search_text, sizeof(search_text), "%s", raw_search);
      for (size_t i = 0; search_text[i] != '\0'; ++i) {
        search_text[i] = static_cast<char>(tolower(static_cast<unsigned char>(search_text[i])));
      }
    }
  }

  if (contact_filter_relevant_btn_ != nullptr && contact_filter_all_btn_ != nullptr) {
    if (contact_filter_relevant_) {
      lv_obj_set_style_bg_color(contact_filter_relevant_btn_, lv_color_hex(0x1E7A70), 0);
      lv_obj_set_style_bg_color(contact_filter_all_btn_, lv_color_hex(0x5C6F6D), 0);
    } else {
      lv_obj_set_style_bg_color(contact_filter_relevant_btn_, lv_color_hex(0x5C6F6D), 0);
      lv_obj_set_style_bg_color(contact_filter_all_btn_, lv_color_hex(0x1E7A70), 0);
    }
  }

  lv_obj_clean(contact_picker_list_);
  size_t rendered = 0;
  for (size_t i = 0; i < service_->contactCount(); ++i) {
    if (contact_filter_relevant_ && !contactMatchesRelevantFilter(i)) {
      continue;
    }
    const MeshContact& contact = service_->contactAt(i);
    char safe_contact_name[64];
    char safe_channel_tag[40];
    sanitize_display_text(contact.name, safe_contact_name, sizeof(safe_contact_name));
    sanitize_display_text(contact.channel_tag[0] != '\0' ? contact.channel_tag : "#Any",
                          safe_channel_tag, sizeof(safe_channel_tag));
    if (search_text[0] != '\0') {
      char haystack[128];
      snprintf(haystack, sizeof(haystack), "%s %s %s", safe_contact_name, safe_channel_tag, contact.public_key_hex);
      for (size_t j = 0; haystack[j] != '\0'; ++j) {
        haystack[j] = static_cast<char>(tolower(static_cast<unsigned char>(haystack[j])));
      }
      if (strstr(haystack, search_text) == nullptr) {
        continue;
      }
    }
    if (rendered >= kMaxRenderedContacts) {
      break;
    }
    char label[128];
    snprintf(label, sizeof(label), "%s  %s\nType %u", safe_contact_name,
             safe_channel_tag, static_cast<unsigned>(contact.type));
    lv_obj_t* btn = lv_list_add_btn(contact_picker_list_, nullptr, label);
    lv_obj_add_event_cb(btn, onContactSelected, LV_EVENT_CLICKED, reinterpret_cast<void*>(i));
    if (!service_->activeTargetIsChannel() && i == service_->activeContactIndex()) {
      lv_obj_set_style_bg_color(btn, lv_color_hex(0xD9F0EA), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    }
    rendered++;
  }

  if (lv_obj_get_child_cnt(contact_picker_list_) == 0) {
    lv_list_add_text(contact_picker_list_, search_text[0] != '\0'
                                             ? "No contacts match that search."
                                             : (contact_filter_relevant_ ? "No relevant contacts for this channel yet."
                                                                         : "No contacts saved."));
  } else if (rendered < service_->contactCount()) {
    char summary[96];
    snprintf(summary, sizeof(summary), "Showing first %lu of %lu contacts.",
             static_cast<unsigned long>(rendered),
             static_cast<unsigned long>(service_->contactCount()));
    lv_list_add_text(contact_picker_list_, summary);
  }
}

bool AppUi::contactMatchesRelevantFilter(size_t index) const {
  if (service_ == nullptr || index >= service_->contactCount()) {
    return false;
  }

  const MeshContact& contact = service_->contactAt(index);
  const bool same_channel = service_->activeTargetIsChannel() &&
                            strcmp(contact.channel_tag, service_->activeChannelName()) == 0;
  if (same_channel) {
    return true;
  }

  for (size_t i = 0; i < service_->messageCount(); ++i) {
    const MeshMessage& msg = service_->messageAt(i);
    const bool inbound_match = !msg.outgoing &&
                               strcmp(msg.from, contact.name) == 0 &&
                               strcmp(msg.to, service_->nodeName()) == 0;
    const bool outbound_match = msg.outgoing && strcmp(msg.to, contact.name) == 0;
    if (inbound_match || outbound_match) {
      return true;
    }
  }

  return false;
}

void AppUi::populateRadioPresetPicker() {
  if (service_ == nullptr || radio_preset_list_ == nullptr) {
    return;
  }

  lv_obj_clean(radio_preset_list_);
  int active = service_->activeRadioPresetIndex();
  for (size_t i = 0; i < service_->radioPresetCount(); ++i) {
    const MeshRadioPreset& preset = service_->radioPresetAt(i);
    char label[160];
    snprintf(label, sizeof(label), "[%s] %s\n%s", preset.tag, preset.title, preset.description);
    lv_obj_t* btn = lv_list_add_btn(radio_preset_list_, nullptr, label);
    lv_obj_add_event_cb(btn, onRadioPresetSelected, LV_EVENT_CLICKED, reinterpret_cast<void*>(i));
    if (static_cast<int>(i) == active) {
      lv_obj_set_style_bg_color(btn, lv_color_hex(0xD9F0EA), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    }
  }
}

void AppUi::populateBlePicker() {
  if (service_ == nullptr || ble_picker_list_ == nullptr) {
    return;
  }

  lv_obj_clean(ble_picker_list_);
  for (size_t i = 0; i < service_->blePeerCount(); ++i) {
    const MeshBlePeer& peer = service_->blePeerAt(i);
    char label[128];
    snprintf(label, sizeof(label), "%s%s\n%s  RSSI %d",
             peer.name[0] != '\0' ? peer.name : "MeshCore",
             peer.connected ? "  (Connected)" : "",
             peer.address,
             peer.rssi);
    lv_obj_t* btn = lv_list_add_btn(ble_picker_list_, nullptr, label);
    lv_obj_add_event_cb(btn, onBlePeerSelected, LV_EVENT_CLICKED, reinterpret_cast<void*>(i));
    if (peer.connected) {
      lv_obj_set_style_bg_color(btn, lv_color_hex(0xD9F0EA), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    }
  }

  if (lv_obj_get_child_cnt(ble_picker_list_) == 0) {
    lv_list_add_text(ble_picker_list_, "No MeshCore BLE nodes found yet.\nKeep your node powered on,\nthen reopen this list.");
  }
}

void AppUi::showModal(lv_obj_t* card) {
  if (modal_backdrop_ == nullptr || card == nullptr) {
    return;
  }

  hideKeyboard();
  lv_obj_clear_flag(modal_backdrop_, LV_OBJ_FLAG_HIDDEN);
  if (channel_picker_card_ != nullptr) {
    lv_obj_add_flag(channel_picker_card_, LV_OBJ_FLAG_HIDDEN);
  }
  if (channel_create_card_ != nullptr) {
    lv_obj_add_flag(channel_create_card_, LV_OBJ_FLAG_HIDDEN);
  }
  if (channel_qr_card_ != nullptr) {
    lv_obj_add_flag(channel_qr_card_, LV_OBJ_FLAG_HIDDEN);
  }
  if (contact_picker_card_ != nullptr) {
    lv_obj_add_flag(contact_picker_card_, LV_OBJ_FLAG_HIDDEN);
  }
  if (contact_create_card_ != nullptr) {
    lv_obj_add_flag(contact_create_card_, LV_OBJ_FLAG_HIDDEN);
  }
  if (contact_qr_card_ != nullptr) {
    lv_obj_add_flag(contact_qr_card_, LV_OBJ_FLAG_HIDDEN);
  }
  if (ble_picker_card_ != nullptr) {
    lv_obj_add_flag(ble_picker_card_, LV_OBJ_FLAG_HIDDEN);
  }
  if (radio_preset_card_ != nullptr) {
    lv_obj_add_flag(radio_preset_card_, LV_OBJ_FLAG_HIDDEN);
  }
  if (chat_thread_card_ != nullptr) {
    lv_obj_add_flag(chat_thread_card_, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_clear_flag(card, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(modal_backdrop_);
}

void AppUi::hideModal() {
  if (modal_backdrop_ != nullptr) {
    lv_obj_add_flag(modal_backdrop_, LV_OBJ_FLAG_HIDDEN);
  }
  hideKeyboard();
}

void AppUi::showChannelPicker() {
  populateChannelPicker();
  showModal(channel_picker_card_);
}

void AppUi::showChannelCreate() {
  if (channel_name_textarea_ != nullptr) {
    lv_textarea_set_text(channel_name_textarea_, "");
  }
  if (channel_psk_textarea_ != nullptr) {
    lv_textarea_set_text(channel_psk_textarea_, "");
  }
  showModal(channel_create_card_);
}

void AppUi::showChannelExport() {
  if (service_ == nullptr || channel_qr_card_ == nullptr) {
    return;
  }

  char payload[192];
  if (!service_->exportChannelPayload(service_->activeChannelIndex(), payload, sizeof(payload))) {
    return;
  }

  char title[80];
  snprintf(title, sizeof(title), "QR Export %s", service_->activeChannelName());
  set_label_text(channel_qr_title_, title);
  set_label_text(channel_qr_text_, payload);
  if (channel_qr_widget_ != nullptr) {
    lv_qrcode_update(channel_qr_widget_, payload, strlen(payload));
  }
  showModal(channel_qr_card_);
}

void AppUi::showContactPicker() {
  populateContactPicker();
  showModal(contact_picker_card_);
}

void AppUi::showContactCreate() {
  if (contact_name_textarea_ != nullptr) {
    lv_textarea_set_text(contact_name_textarea_, "");
  }
  if (contact_key_textarea_ != nullptr) {
    lv_textarea_set_text(contact_key_textarea_, "");
  }
  if (contact_type_textarea_ != nullptr) {
    lv_textarea_set_text(contact_type_textarea_, "1");
  }
  showModal(contact_create_card_);
}

void AppUi::showContactExport() {
  if (service_ == nullptr || contact_qr_card_ == nullptr) {
    return;
  }

  size_t index = service_->activeTargetIsChannel() ? 0 : service_->activeContactIndex();
  if (service_->contactCount() == 0 || service_->activeTargetIsChannel()) {
    return;
  }

  char payload[224];
  if (!service_->exportContactPayload(index, payload, sizeof(payload))) {
    return;
  }

  char title[80];
  snprintf(title, sizeof(title), "QR Export %s", service_->activeContactName());
  set_label_text(contact_qr_title_, title);
  set_label_text(contact_qr_text_, payload);
  if (contact_qr_widget_ != nullptr) {
    lv_qrcode_update(contact_qr_widget_, payload, strlen(payload));
  }
  showModal(contact_qr_card_);
}

void AppUi::showBlePicker() {
  populateBlePicker();
  showModal(ble_picker_card_);
}

void AppUi::showRadioPresetPicker() {
  populateRadioPresetPicker();
  showModal(radio_preset_card_);
}

void AppUi::showActiveChatThread() {
  populateActiveChatMessages();
  showModal(chat_thread_card_);
}

void AppUi::buildHomeTab(lv_obj_t* parent) {
  lv_obj_set_style_bg_opa(parent, LV_OPA_TRANSP, 0);
  lv_obj_set_layout(parent, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_all(parent, 8, 0);
  lv_obj_set_style_pad_gap(parent, 10, 0);

  lv_obj_t* summary = createCard(parent, "Node Summary", 48);
  home_summary_ = lv_label_create(summary);
  lv_obj_align(home_summary_, LV_ALIGN_TOP_LEFT, 0, 34);

  lv_obj_t* detail = createCard(parent, "System State", 48);
  home_detail_ = lv_label_create(detail);
  lv_obj_align(home_detail_, LV_ALIGN_TOP_LEFT, 0, 34);

  lv_obj_t* launcher = createCard(parent, "Quick Actions", 98);
  lv_obj_set_height(launcher, 176);

  lv_obj_t* compose_btn = lv_btn_create(launcher);
  lv_obj_add_style(compose_btn, &accent_btn_style_, 0);
  lv_obj_set_size(compose_btn, 180, 44);
  lv_obj_align(compose_btn, LV_ALIGN_TOP_LEFT, 0, 0);
  lv_obj_add_event_cb(compose_btn, onComposeClicked, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* compose_label = lv_label_create(compose_btn);
  lv_label_set_text(compose_label, "Compose message");
  lv_obj_center(compose_label);

  lv_obj_t* zerohop_btn = lv_btn_create(launcher);
  lv_obj_add_style(zerohop_btn, &accent_btn_style_, 0);
  lv_obj_set_size(zerohop_btn, 180, 44);
  lv_obj_align(zerohop_btn, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  lv_obj_add_event_cb(zerohop_btn, onSendZeroHopAdvert, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* zerohop_label = lv_label_create(zerohop_btn);
  lv_label_set_text(zerohop_label, "Zero hop advert");
  lv_obj_center(zerohop_label);

  lv_obj_t* flood_btn = lv_btn_create(launcher);
  lv_obj_add_style(flood_btn, &accent_btn_style_, 0);
  lv_obj_set_size(flood_btn, 180, 44);
  lv_obj_align(flood_btn, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  lv_obj_add_event_cb(flood_btn, onSendFloodAdvert, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* flood_label = lv_label_create(flood_btn);
  lv_label_set_text(flood_label, "Flood routed advert");
  lv_obj_center(flood_label);
}

void AppUi::buildChatTab(lv_obj_t* parent) {
  lv_obj_set_style_bg_opa(parent, LV_OPA_TRANSP, 0);

  lv_obj_t* top_card = lv_obj_create(parent);
  lv_obj_add_style(top_card, &card_style_, 0);
  lv_obj_set_size(top_card, lv_pct(100), 96);
  lv_obj_align(top_card, LV_ALIGN_TOP_MID, 0, 8);

  lv_obj_t* chat_target = lv_label_create(top_card);
  lv_label_set_text(chat_target, "Conversations");
  lv_obj_set_style_text_font(chat_target, &lv_font_montserrat_18, 0);
  lv_obj_set_style_text_color(chat_target, lv_color_hex(0x173C3A), 0);
  lv_obj_align(chat_target, LV_ALIGN_TOP_LEFT, 8, 10);

  lv_obj_t* chat_subtitle = lv_label_create(top_card);
  lv_label_set_text(chat_subtitle, "Tap a channel or DM to open a full-screen thread.");
  lv_obj_set_style_text_color(chat_subtitle, lv_color_hex(0x5C6F6D), 0);
  lv_obj_align(chat_subtitle, LV_ALIGN_TOP_LEFT, 8, 40);

  lv_obj_t* pick_btn = lv_btn_create(top_card);
  lv_obj_add_style(pick_btn, &accent_btn_style_, 0);
  lv_obj_set_size(pick_btn, 92, 40);
  lv_obj_align(pick_btn, LV_ALIGN_RIGHT_MID, -214, 10);
  lv_obj_add_event_cb(pick_btn, onOpenChannelPicker, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* pick_label = lv_label_create(pick_btn);
  lv_label_set_text(pick_label, "Channels");
  lv_obj_center(pick_label);

  lv_obj_t* dm_btn = lv_btn_create(top_card);
  lv_obj_add_style(dm_btn, &accent_btn_style_, 0);
  lv_obj_set_size(dm_btn, 92, 40);
  lv_obj_align(dm_btn, LV_ALIGN_RIGHT_MID, -112, 10);
  lv_obj_add_event_cb(dm_btn, onOpenContactPicker, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* dm_label = lv_label_create(dm_btn);
  lv_label_set_text(dm_label, "Contacts");
  lv_obj_center(dm_label);

  lv_obj_t* qr_btn = lv_btn_create(top_card);
  lv_obj_add_style(qr_btn, &accent_btn_style_, 0);
  lv_obj_set_size(qr_btn, 98, 40);
  lv_obj_align(qr_btn, LV_ALIGN_RIGHT_MID, -10, 10);
  lv_obj_add_event_cb(qr_btn, onOpenContactExport, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* qr_label = lv_label_create(qr_btn);
  lv_label_set_text(qr_label, "Export");
  lv_obj_center(qr_label);

  conversation_list_ = lv_list_create(parent);
  lv_obj_set_size(conversation_list_, lv_pct(100), 288);
  lv_obj_align(conversation_list_, LV_ALIGN_TOP_MID, 0, 116);
  lv_obj_add_style(conversation_list_, &card_style_, 0);
}

void AppUi::buildNodesTab(lv_obj_t* parent) {
  lv_obj_set_style_bg_opa(parent, LV_OPA_TRANSP, 0);
  node_list_ = lv_list_create(parent);
  lv_obj_set_size(node_list_, lv_pct(100), lv_pct(100));
  lv_obj_center(node_list_);
  lv_obj_add_style(node_list_, &card_style_, 0);
}

void AppUi::buildRadioTab(lv_obj_t* parent) {
  lv_obj_set_style_bg_opa(parent, LV_OPA_TRANSP, 0);
  lv_obj_t* card = createCard(parent, "LoRa Profile", 100);
  lv_obj_set_size(card, lv_pct(100), lv_pct(100));
  radio_label_ = lv_label_create(card);
  lv_obj_align(radio_label_, LV_ALIGN_TOP_LEFT, 0, 36);

  radio_preset_label_ = lv_label_create(card);
  lv_label_set_text(radio_preset_label_, "Preset: Custom");
  lv_obj_set_style_text_color(radio_preset_label_, lv_color_hex(0x1E7A70), 0);
  lv_obj_align(radio_preset_label_, LV_ALIGN_BOTTOM_LEFT, 0, -10);

  lv_obj_t* preset_btn = lv_btn_create(card);
  lv_obj_add_style(preset_btn, &accent_btn_style_, 0);
  lv_obj_set_size(preset_btn, 180, 44);
  lv_obj_align(preset_btn, LV_ALIGN_BOTTOM_RIGHT, 0, -6);
  lv_obj_add_event_cb(preset_btn, onOpenRadioPresetPicker, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* preset_label = lv_label_create(preset_btn);
  lv_label_set_text(preset_label, "Region Presets");
  lv_obj_center(preset_label);
}

void AppUi::buildSettingsTab(lv_obj_t* parent) {
  Serial.println("UI: settings start");
  lv_obj_set_style_bg_opa(parent, LV_OPA_TRANSP, 0);

  lv_obj_t* name_label = lv_label_create(parent);
  lv_label_set_text(name_label, "Node name");
  lv_obj_align(name_label, LV_ALIGN_TOP_LEFT, 14, 14);

  node_name_textarea_ = lv_textarea_create(parent);
  lv_obj_set_size(node_name_textarea_, 360, 50);
  lv_obj_align(node_name_textarea_, LV_ALIGN_TOP_LEFT, 14, 42);
  lv_textarea_set_one_line(node_name_textarea_, true);
  lv_textarea_set_text(node_name_textarea_, service_->nodeName());
  lv_obj_add_event_cb(node_name_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);
  lv_obj_add_event_cb(node_name_textarea_, onSettingsChanged, LV_EVENT_DEFOCUSED, nullptr);

  lv_obj_t* ble_pin_label = lv_label_create(parent);
  lv_label_set_text(ble_pin_label, "BLE PIN");
  lv_obj_align(ble_pin_label, LV_ALIGN_TOP_LEFT, 390, 14);

  ble_pin_textarea_ = lv_textarea_create(parent);
  lv_obj_set_size(ble_pin_textarea_, 170, 50);
  lv_obj_align(ble_pin_textarea_, LV_ALIGN_TOP_LEFT, 390, 42);
  lv_textarea_set_one_line(ble_pin_textarea_, true);
  lv_textarea_set_accepted_chars(ble_pin_textarea_, "0123456789");
  lv_textarea_set_max_length(ble_pin_textarea_, 6);
  lv_textarea_set_text(ble_pin_textarea_, service_->blePin());
  lv_obj_add_event_cb(ble_pin_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);
  lv_obj_add_event_cb(ble_pin_textarea_, onSettingsChanged, LV_EVENT_DEFOCUSED, nullptr);

  lv_obj_t* save_settings_btn = lv_btn_create(parent);
  lv_obj_add_style(save_settings_btn, &accent_btn_style_, 0);
  lv_obj_set_size(save_settings_btn, 110, 50);
  lv_obj_align(save_settings_btn, LV_ALIGN_TOP_LEFT, 580, 42);
  lv_obj_add_event_cb(save_settings_btn, onSettingsSave, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* save_settings_label = lv_label_create(save_settings_btn);
  lv_label_set_text(save_settings_label, "Save");
  lv_obj_center(save_settings_label);

  lv_obj_t* dest_label = lv_label_create(parent);
  lv_label_set_text(dest_label, "Active target");
  lv_obj_align(dest_label, LV_ALIGN_TOP_LEFT, 14, 110);

  destination_value_ = lv_label_create(parent);
  lv_label_set_text(destination_value_, service_->destination());
  lv_obj_set_style_text_font(destination_value_, &lv_font_montserrat_18, 0);
  lv_obj_set_style_text_color(destination_value_, lv_color_hex(0x1E7A70), 0);
  lv_obj_align(destination_value_, LV_ALIGN_TOP_LEFT, 14, 142);

  lv_obj_t* channel_label = lv_label_create(parent);
  lv_label_set_text(channel_label, "Target tools");
  lv_obj_align(channel_label, LV_ALIGN_TOP_LEFT, 14, 188);

  settings_channel_label_ = lv_label_create(parent);
  lv_label_set_text(settings_channel_label_, "Channel: #Public");
  lv_obj_set_style_text_color(settings_channel_label_, lv_color_hex(0x173C3A), 0);
  lv_obj_align(settings_channel_label_, LV_ALIGN_TOP_LEFT, 14, 214);

    lv_obj_t* pick_btn = lv_btn_create(parent);
    lv_obj_add_style(pick_btn, &accent_btn_style_, 0);
    lv_obj_set_size(pick_btn, 118, 44);
    lv_obj_align(pick_btn, LV_ALIGN_TOP_LEFT, 14, 246);
  lv_obj_add_event_cb(pick_btn, onOpenChannelPicker, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* pick_label = lv_label_create(pick_btn);
  lv_label_set_text(pick_label, "Select");
  lv_obj_center(pick_label);

    lv_obj_t* create_btn = lv_btn_create(parent);
    lv_obj_add_style(create_btn, &accent_btn_style_, 0);
    lv_obj_set_size(create_btn, 118, 44);
    lv_obj_align(create_btn, LV_ALIGN_TOP_LEFT, 142, 246);
  lv_obj_add_event_cb(create_btn, onOpenChannelCreate, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* create_label = lv_label_create(create_btn);
  lv_label_set_text(create_label, "Create");
  lv_obj_center(create_label);

    lv_obj_t* export_btn = lv_btn_create(parent);
    lv_obj_add_style(export_btn, &accent_btn_style_, 0);
    lv_obj_set_size(export_btn, 118, 44);
    lv_obj_align(export_btn, LV_ALIGN_TOP_LEFT, 270, 246);
  lv_obj_add_event_cb(export_btn, onOpenChannelExport, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* export_label = lv_label_create(export_btn);
    lv_label_set_text(export_label, "Export");
  lv_obj_center(export_label);

    delete_channel_button_ = lv_btn_create(parent);
    lv_obj_add_style(delete_channel_button_, &accent_btn_style_, 0);
    lv_obj_set_size(delete_channel_button_, 118, 44);
    lv_obj_align(delete_channel_button_, LV_ALIGN_TOP_LEFT, 398, 246);
  lv_obj_set_style_bg_color(delete_channel_button_, lv_color_hex(0xA74646), 0);
  lv_obj_set_style_bg_grad_color(delete_channel_button_, lv_color_hex(0xC95F5F), 0);
  lv_obj_add_event_cb(delete_channel_button_, onDeleteChannel, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* delete_label = lv_label_create(delete_channel_button_);
  lv_label_set_text(delete_label, "Delete");
  lv_obj_center(delete_label);

    lv_obj_t* dm_pick_btn = lv_btn_create(parent);
    lv_obj_add_style(dm_pick_btn, &accent_btn_style_, 0);
    lv_obj_set_size(dm_pick_btn, 150, 44);
    lv_obj_align(dm_pick_btn, LV_ALIGN_TOP_LEFT, 14, 300);
  lv_obj_add_event_cb(dm_pick_btn, onOpenContactPicker, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* dm_pick_label = lv_label_create(dm_pick_btn);
  lv_label_set_text(dm_pick_label, "DM Select");
  lv_obj_center(dm_pick_label);

    lv_obj_t* dm_create_btn = lv_btn_create(parent);
    lv_obj_add_style(dm_create_btn, &accent_btn_style_, 0);
    lv_obj_set_size(dm_create_btn, 150, 44);
    lv_obj_align(dm_create_btn, LV_ALIGN_TOP_LEFT, 174, 300);
  lv_obj_add_event_cb(dm_create_btn, onOpenContactCreate, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* dm_create_label = lv_label_create(dm_create_btn);
  lv_label_set_text(dm_create_label, "DM Create");
  lv_obj_center(dm_create_label);

    lv_obj_t* ble_btn = lv_btn_create(parent);
    lv_obj_add_style(ble_btn, &accent_btn_style_, 0);
    lv_obj_set_size(ble_btn, 150, 44);
    lv_obj_align(ble_btn, LV_ALIGN_TOP_LEFT, 334, 300);
  lv_obj_add_event_cb(ble_btn, onOpenBlePicker, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* ble_label = lv_label_create(ble_btn);
  lv_label_set_text(ble_label, "BLE Devices");
  lv_obj_center(ble_label);

  lv_obj_t* note = lv_label_create(parent);
  lv_label_set_text(
      note,
      "Switch between channels and direct contacts from Chats or here in Settings.\n"
      "Leave the secret blank to generate a fresh random private channel key.\n"
      "This build connects to an external MeshCore node over BLE using the PIN above.");
    lv_obj_align(note, LV_ALIGN_TOP_LEFT, 14, 356);
  Serial.println("UI: settings done");
}

void AppUi::buildChatThreadModal(lv_obj_t* parent) {
  chat_thread_card_ = lv_obj_create(modal_backdrop_ != nullptr ? modal_backdrop_ : parent);
  lv_obj_add_style(chat_thread_card_, &card_style_, 0);
  lv_obj_set_size(chat_thread_card_, 780, 430);
  lv_obj_center(chat_thread_card_);
  lv_obj_add_flag(chat_thread_card_, LV_OBJ_FLAG_HIDDEN);

  chat_target_label_ = lv_label_create(chat_thread_card_);
  lv_label_set_text(chat_target_label_, "Channel: #Public");
  lv_obj_set_style_text_font(chat_target_label_, &lv_font_montserrat_18, 0);
  lv_obj_set_style_text_color(chat_target_label_, lv_color_hex(0x173C3A), 0);
  lv_obj_align(chat_target_label_, LV_ALIGN_TOP_LEFT, 8, 8);

  chat_subtitle_label_ = lv_label_create(chat_thread_card_);
  lv_label_set_text(chat_subtitle_label_, "Shared conversation on the active channel");
  lv_obj_set_style_text_color(chat_subtitle_label_, lv_color_hex(0x5C6F6D), 0);
  lv_obj_align(chat_subtitle_label_, LV_ALIGN_TOP_LEFT, 8, 36);

  lv_obj_t* close_btn = lv_btn_create(chat_thread_card_);
  lv_obj_set_size(close_btn, 82, 38);
  lv_obj_align(close_btn, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(close_btn, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* close_label = lv_label_create(close_btn);
  lv_label_set_text(close_label, "Back");
  lv_obj_center(close_label);

  clear_chat_button_ = lv_btn_create(chat_thread_card_);
  lv_obj_add_style(clear_chat_button_, &accent_btn_style_, 0);
  lv_obj_set_size(clear_chat_button_, 118, 38);
  lv_obj_align(clear_chat_button_, LV_ALIGN_TOP_RIGHT, -98, 8);
  lv_obj_set_style_bg_color(clear_chat_button_, lv_color_hex(0xA74646), 0);
  lv_obj_set_style_bg_grad_color(clear_chat_button_, lv_color_hex(0xC95F5F), 0);
  lv_obj_add_event_cb(clear_chat_button_, onClearChat, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* clear_chat_label = lv_label_create(clear_chat_button_);
  lv_label_set_text(clear_chat_label, "Delete Chat");
  lv_obj_center(clear_chat_label);

  chat_list_ = lv_list_create(chat_thread_card_);
  lv_obj_set_size(chat_list_, 760, 224);
  lv_obj_align(chat_list_, LV_ALIGN_TOP_MID, 0, 78);

  compose_textarea_ = lv_textarea_create(chat_thread_card_);
  lv_obj_set_size(compose_textarea_, 610, 92);
  lv_obj_align(compose_textarea_, LV_ALIGN_BOTTOM_LEFT, 10, -10);
  lv_textarea_set_placeholder_text(compose_textarea_, "Send a message to the active channel");
  lv_obj_add_event_cb(compose_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);

  send_button_ = lv_btn_create(chat_thread_card_);
  lv_obj_add_style(send_button_, &accent_btn_style_, 0);
  lv_obj_set_size(send_button_, 150, 92);
  lv_obj_align(send_button_, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
  lv_obj_add_event_cb(send_button_, onSendClicked, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* send_label = lv_label_create(send_button_);
  lv_label_set_text(send_label, "Send");
  lv_obj_center(send_label);
}

void AppUi::buildChannelModals(lv_obj_t* parent) {
  modal_backdrop_ = lv_obj_create(parent);
  lv_obj_remove_style_all(modal_backdrop_);
  lv_obj_set_size(modal_backdrop_, lv_pct(100), lv_pct(100));
  lv_obj_center(modal_backdrop_);
  lv_obj_set_style_bg_color(modal_backdrop_, lv_color_hex(0x0E1D1B), 0);
  lv_obj_set_style_bg_opa(modal_backdrop_, LV_OPA_60, 0);
  lv_obj_add_flag(modal_backdrop_, LV_OBJ_FLAG_HIDDEN);

  channel_picker_card_ = lv_obj_create(modal_backdrop_);
  lv_obj_add_style(channel_picker_card_, &card_style_, 0);
  lv_obj_set_size(channel_picker_card_, 520, 340);
  lv_obj_center(channel_picker_card_);
  lv_obj_add_flag(channel_picker_card_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* picker_title = lv_label_create(channel_picker_card_);
  lv_label_set_text(picker_title, "Select Channel");
  lv_obj_set_style_text_font(picker_title, &lv_font_montserrat_20, 0);
  lv_obj_align(picker_title, LV_ALIGN_TOP_LEFT, 8, 8);
  lv_obj_t* picker_close = lv_btn_create(channel_picker_card_);
  lv_obj_set_size(picker_close, 72, 38);
  lv_obj_align(picker_close, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(picker_close, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* picker_close_label = lv_label_create(picker_close);
  lv_label_set_text(picker_close_label, "Close");
  lv_obj_center(picker_close_label);
  channel_picker_list_ = lv_list_create(channel_picker_card_);
  lv_obj_set_size(channel_picker_list_, lv_pct(100), 262);
  lv_obj_align(channel_picker_list_, LV_ALIGN_BOTTOM_MID, 0, 0);

  channel_create_card_ = lv_obj_create(modal_backdrop_);
  lv_obj_add_style(channel_create_card_, &card_style_, 0);
  lv_obj_set_size(channel_create_card_, 560, 360);
  lv_obj_center(channel_create_card_);
  lv_obj_add_flag(channel_create_card_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* create_title = lv_label_create(channel_create_card_);
  lv_label_set_text(create_title, "Create Channel");
  lv_obj_set_style_text_font(create_title, &lv_font_montserrat_20, 0);
  lv_obj_align(create_title, LV_ALIGN_TOP_LEFT, 8, 8);
  lv_obj_t* create_close = lv_btn_create(channel_create_card_);
  lv_obj_set_size(create_close, 72, 38);
  lv_obj_align(create_close, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(create_close, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* create_close_label = lv_label_create(create_close);
  lv_label_set_text(create_close_label, "Close");
  lv_obj_center(create_close_label);
  lv_obj_t* name_label = lv_label_create(channel_create_card_);
  lv_label_set_text(name_label, "Channel name");
  lv_obj_align(name_label, LV_ALIGN_TOP_LEFT, 10, 58);
  channel_name_textarea_ = lv_textarea_create(channel_create_card_);
  lv_obj_set_size(channel_name_textarea_, 520, 48);
  lv_obj_align(channel_name_textarea_, LV_ALIGN_TOP_LEFT, 10, 82);
  lv_textarea_set_one_line(channel_name_textarea_, true);
  lv_textarea_set_placeholder_text(channel_name_textarea_, "#MyChannel");
  lv_obj_add_event_cb(channel_name_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);
  lv_obj_t* psk_label = lv_label_create(channel_create_card_);
  lv_label_set_text(psk_label, "Channel secret (optional: 32 hex or base64)");
  lv_obj_align(psk_label, LV_ALIGN_TOP_LEFT, 10, 144);
  channel_psk_textarea_ = lv_textarea_create(channel_create_card_);
  lv_obj_set_size(channel_psk_textarea_, 520, 86);
  lv_obj_align(channel_psk_textarea_, LV_ALIGN_TOP_LEFT, 10, 168);
  lv_textarea_set_placeholder_text(channel_psk_textarea_, "Leave blank for random");
  lv_obj_add_event_cb(channel_psk_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);
  lv_obj_t* create_confirm = lv_btn_create(channel_create_card_);
  lv_obj_add_style(create_confirm, &accent_btn_style_, 0);
  lv_obj_set_size(create_confirm, 180, 46);
  lv_obj_align(create_confirm, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
  lv_obj_add_event_cb(create_confirm, onCreateChannelConfirm, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* create_confirm_label = lv_label_create(create_confirm);
  lv_label_set_text(create_confirm_label, "Save Channel");
  lv_obj_center(create_confirm_label);

  channel_qr_card_ = lv_obj_create(modal_backdrop_);
  lv_obj_add_style(channel_qr_card_, &card_style_, 0);
  lv_obj_set_size(channel_qr_card_, 560, 400);
  lv_obj_center(channel_qr_card_);
  lv_obj_add_flag(channel_qr_card_, LV_OBJ_FLAG_HIDDEN);
  channel_qr_title_ = lv_label_create(channel_qr_card_);
  lv_label_set_text(channel_qr_title_, "QR Export");
  lv_obj_set_style_text_font(channel_qr_title_, &lv_font_montserrat_20, 0);
  lv_obj_align(channel_qr_title_, LV_ALIGN_TOP_LEFT, 8, 8);
  lv_obj_t* qr_close = lv_btn_create(channel_qr_card_);
  lv_obj_set_size(qr_close, 72, 38);
  lv_obj_align(qr_close, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(qr_close, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* qr_close_label = lv_label_create(qr_close);
  lv_label_set_text(qr_close_label, "Close");
  lv_obj_center(qr_close_label);
  channel_qr_widget_ = lv_qrcode_create(channel_qr_card_, 190, lv_color_hex(0x173C3A), lv_color_white());
  lv_obj_align(channel_qr_widget_, LV_ALIGN_TOP_LEFT, 10, 56);
  channel_qr_text_ = lv_label_create(channel_qr_card_);
  lv_obj_set_width(channel_qr_text_, 320);
  lv_label_set_long_mode(channel_qr_text_, LV_LABEL_LONG_WRAP);
  lv_obj_align(channel_qr_text_, LV_ALIGN_TOP_RIGHT, -12, 64);
}

void AppUi::buildContactModals(lv_obj_t* parent) {
  contact_picker_card_ = lv_obj_create(modal_backdrop_);
  lv_obj_add_style(contact_picker_card_, &card_style_, 0);
  lv_obj_set_size(contact_picker_card_, 560, 370);
  lv_obj_center(contact_picker_card_);
  lv_obj_add_flag(contact_picker_card_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* picker_title = lv_label_create(contact_picker_card_);
  lv_label_set_text(picker_title, "Select Contact");
  lv_obj_set_style_text_font(picker_title, &lv_font_montserrat_20, 0);
  lv_obj_align(picker_title, LV_ALIGN_TOP_LEFT, 8, 8);
  lv_obj_t* picker_close = lv_btn_create(contact_picker_card_);
  lv_obj_set_size(picker_close, 72, 38);
  lv_obj_align(picker_close, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(picker_close, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* picker_close_label = lv_label_create(picker_close);
  lv_label_set_text(picker_close_label, "Close");
  lv_obj_center(picker_close_label);
  contact_filter_relevant_btn_ = lv_btn_create(contact_picker_card_);
  lv_obj_add_style(contact_filter_relevant_btn_, &accent_btn_style_, 0);
  lv_obj_set_size(contact_filter_relevant_btn_, 104, 36);
  lv_obj_align(contact_filter_relevant_btn_, LV_ALIGN_TOP_LEFT, 8, 52);
  lv_obj_add_event_cb(contact_filter_relevant_btn_, onContactFilterRelevant, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* relevant_label = lv_label_create(contact_filter_relevant_btn_);
  lv_label_set_text(relevant_label, "Relevant");
  lv_obj_center(relevant_label);
  contact_filter_all_btn_ = lv_btn_create(contact_picker_card_);
  lv_obj_add_style(contact_filter_all_btn_, &accent_btn_style_, 0);
  lv_obj_set_size(contact_filter_all_btn_, 84, 36);
  lv_obj_align(contact_filter_all_btn_, LV_ALIGN_TOP_LEFT, 120, 52);
  lv_obj_add_event_cb(contact_filter_all_btn_, onContactFilterAll, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* all_label = lv_label_create(contact_filter_all_btn_);
  lv_label_set_text(all_label, "All");
  lv_obj_center(all_label);
  contact_search_textarea_ = lv_textarea_create(contact_picker_card_);
  lv_obj_set_size(contact_search_textarea_, 250, 36);
  lv_obj_align(contact_search_textarea_, LV_ALIGN_TOP_LEFT, 8, 96);
  lv_textarea_set_one_line(contact_search_textarea_, true);
  lv_textarea_set_placeholder_text(contact_search_textarea_, "Search contacts");
  lv_obj_add_event_cb(contact_search_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);
  lv_obj_add_event_cb(contact_search_textarea_, onContactSearchChanged, LV_EVENT_VALUE_CHANGED, nullptr);
  contact_picker_list_ = lv_list_create(contact_picker_card_);
  lv_obj_set_size(contact_picker_list_, lv_pct(100), 214);
  lv_obj_align(contact_picker_list_, LV_ALIGN_BOTTOM_MID, 0, 0);

  contact_create_card_ = lv_obj_create(modal_backdrop_);
  lv_obj_add_style(contact_create_card_, &card_style_, 0);
  lv_obj_set_size(contact_create_card_, 560, 380);
  lv_obj_center(contact_create_card_);
  lv_obj_add_flag(contact_create_card_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* create_title = lv_label_create(contact_create_card_);
  lv_label_set_text(create_title, "Create Contact");
  lv_obj_set_style_text_font(create_title, &lv_font_montserrat_20, 0);
  lv_obj_align(create_title, LV_ALIGN_TOP_LEFT, 8, 8);
  lv_obj_t* create_close = lv_btn_create(contact_create_card_);
  lv_obj_set_size(create_close, 72, 38);
  lv_obj_align(create_close, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(create_close, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* create_close_label = lv_label_create(create_close);
  lv_label_set_text(create_close_label, "Close");
  lv_obj_center(create_close_label);
  lv_obj_t* name_label = lv_label_create(contact_create_card_);
  lv_label_set_text(name_label, "Contact name");
  lv_obj_align(name_label, LV_ALIGN_TOP_LEFT, 10, 58);
  contact_name_textarea_ = lv_textarea_create(contact_create_card_);
  lv_obj_set_size(contact_name_textarea_, 520, 48);
  lv_obj_align(contact_name_textarea_, LV_ALIGN_TOP_LEFT, 10, 82);
  lv_textarea_set_one_line(contact_name_textarea_, true);
  lv_textarea_set_placeholder_text(contact_name_textarea_, "Example Contact");
  lv_obj_add_event_cb(contact_name_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);
  lv_obj_t* key_label = lv_label_create(contact_create_card_);
  lv_label_set_text(key_label, "Public key (64 hex)");
  lv_obj_align(key_label, LV_ALIGN_TOP_LEFT, 10, 144);
  contact_key_textarea_ = lv_textarea_create(contact_create_card_);
  lv_obj_set_size(contact_key_textarea_, 520, 86);
  lv_obj_align(contact_key_textarea_, LV_ALIGN_TOP_LEFT, 10, 168);
  lv_textarea_set_placeholder_text(contact_key_textarea_, "9cd8fcf22a47333b591d96a2b848b73f457b1bb1a3ea2453a885f9e5787765b1");
  lv_obj_add_event_cb(contact_key_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);
  lv_obj_t* type_label = lv_label_create(contact_create_card_);
  lv_label_set_text(type_label, "Type (1 companion, 2 repeater, 3 room, 4 sensor)");
  lv_obj_align(type_label, LV_ALIGN_TOP_LEFT, 10, 260);
  contact_type_textarea_ = lv_textarea_create(contact_create_card_);
  lv_obj_set_size(contact_type_textarea_, 96, 44);
  lv_obj_align(contact_type_textarea_, LV_ALIGN_TOP_LEFT, 10, 286);
  lv_textarea_set_one_line(contact_type_textarea_, true);
  lv_textarea_set_text(contact_type_textarea_, "1");
  lv_obj_add_event_cb(contact_type_textarea_, onTextAreaFocused, LV_EVENT_FOCUSED, nullptr);
  lv_obj_t* create_confirm = lv_btn_create(contact_create_card_);
  lv_obj_add_style(create_confirm, &accent_btn_style_, 0);
  lv_obj_set_size(create_confirm, 180, 46);
  lv_obj_align(create_confirm, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
  lv_obj_add_event_cb(create_confirm, onCreateContactConfirm, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* create_confirm_label = lv_label_create(create_confirm);
  lv_label_set_text(create_confirm_label, "Save Contact");
  lv_obj_center(create_confirm_label);

  contact_qr_card_ = lv_obj_create(modal_backdrop_);
  lv_obj_add_style(contact_qr_card_, &card_style_, 0);
  lv_obj_set_size(contact_qr_card_, 560, 400);
  lv_obj_center(contact_qr_card_);
  lv_obj_add_flag(contact_qr_card_, LV_OBJ_FLAG_HIDDEN);
  contact_qr_title_ = lv_label_create(contact_qr_card_);
  lv_label_set_text(contact_qr_title_, "Contact QR");
  lv_obj_set_style_text_font(contact_qr_title_, &lv_font_montserrat_20, 0);
  lv_obj_align(contact_qr_title_, LV_ALIGN_TOP_LEFT, 8, 8);
  lv_obj_t* qr_close = lv_btn_create(contact_qr_card_);
  lv_obj_set_size(qr_close, 72, 38);
  lv_obj_align(qr_close, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(qr_close, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* qr_close_label = lv_label_create(qr_close);
  lv_label_set_text(qr_close_label, "Close");
  lv_obj_center(qr_close_label);
  contact_qr_widget_ = lv_qrcode_create(contact_qr_card_, 190, lv_color_hex(0x173C3A), lv_color_white());
  lv_obj_align(contact_qr_widget_, LV_ALIGN_TOP_LEFT, 10, 56);
  contact_qr_text_ = lv_label_create(contact_qr_card_);
  lv_obj_set_width(contact_qr_text_, 320);
  lv_label_set_long_mode(contact_qr_text_, LV_LABEL_LONG_WRAP);
  lv_obj_align(contact_qr_text_, LV_ALIGN_TOP_RIGHT, -12, 64);
}

void AppUi::buildBleModal(lv_obj_t* parent) {
  ble_picker_card_ = lv_obj_create(modal_backdrop_ != nullptr ? modal_backdrop_ : parent);
  lv_obj_add_style(ble_picker_card_, &card_style_, 0);
  lv_obj_set_size(ble_picker_card_, 560, 360);
  lv_obj_center(ble_picker_card_);
  lv_obj_add_flag(ble_picker_card_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* title = lv_label_create(ble_picker_card_);
  lv_label_set_text(title, "Radio Wiring");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 8, 8);
  lv_obj_t* close_btn = lv_btn_create(ble_picker_card_);
  lv_obj_set_size(close_btn, 72, 38);
  lv_obj_align(close_btn, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(close_btn, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* close_label = lv_label_create(close_btn);
  lv_label_set_text(close_label, "Close");
  lv_obj_center(close_label);
  ble_picker_list_ = lv_list_create(ble_picker_card_);
  lv_obj_set_size(ble_picker_list_, lv_pct(100), 282);
  lv_obj_align(ble_picker_list_, LV_ALIGN_BOTTOM_MID, 0, 0);
}

void AppUi::buildRadioPresetModal(lv_obj_t* parent) {
  radio_preset_card_ = lv_obj_create(modal_backdrop_);
  lv_obj_add_style(radio_preset_card_, &card_style_, 0);
  lv_obj_set_size(radio_preset_card_, 560, 380);
  lv_obj_center(radio_preset_card_);
  lv_obj_add_flag(radio_preset_card_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_t* title = lv_label_create(radio_preset_card_);
  lv_label_set_text(title, "MeshCore Region Presets");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 8, 8);
  lv_obj_t* close_btn = lv_btn_create(radio_preset_card_);
  lv_obj_set_size(close_btn, 72, 38);
  lv_obj_align(close_btn, LV_ALIGN_TOP_RIGHT, -8, 8);
  lv_obj_add_event_cb(close_btn, onModalClose, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* close_label = lv_label_create(close_btn);
  lv_label_set_text(close_label, "Close");
  lv_obj_center(close_label);
  radio_preset_list_ = lv_list_create(radio_preset_card_);
  lv_obj_set_size(radio_preset_list_, lv_pct(100), 302);
  lv_obj_align(radio_preset_list_, LV_ALIGN_BOTTOM_MID, 0, 0);
}
