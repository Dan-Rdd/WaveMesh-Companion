#include "mesh_service.h"

#include "board_config.h"

#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLESecurity.h>
#include <BLERemoteService.h>
#include <SPIFFS.h>

#include <Mesh.h>
#include <helpers/BaseSerialInterface.h>
#include <target.h>

#include "DataStore.h"
#include "MyMesh.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <esp_system.h>

namespace {

constexpr char kMessageStorePath[] = "/wavemesh_messages.bin";
constexpr uint32_t kMessageStoreMagic = 0x574D5347;  // WMSG
constexpr uint16_t kMessageStoreVersion = 1;

MeshService* g_mesh_service = nullptr;
BLEScan* g_ble_scan = nullptr;

class LoopbackSerialInterface : public BaseSerialInterface {
 public:
  void enable() override {
    enabled_ = true;
    host_head_ = host_tail_ = 0;
    node_head_ = node_tail_ = 0;
  }

  void disable() override {
    enabled_ = false;
  }

  bool isEnabled() const override {
    return enabled_;
  }

  bool isConnected() const override {
    return enabled_;
  }

  bool isWriteBusy() const override {
    return false;
  }

  size_t writeFrame(const uint8_t src[], size_t len) override {
    return enqueue(node_queue_, node_head_, node_tail_, src, len) ? len : 0;
  }

  size_t checkRecvFrame(uint8_t dest[]) override {
    size_t len = 0;
    if (!dequeue(host_queue_, host_head_, host_tail_, dest, &len)) {
      return 0;
    }
    return len;
  }

  bool pushHostFrame(const uint8_t src[], size_t len) {
    return enqueue(host_queue_, host_head_, host_tail_, src, len);
  }

  bool popHostFrame(uint8_t dest[], size_t* len) {
    return dequeue(node_queue_, node_head_, node_tail_, dest, len);
  }

 private:
  static constexpr uint8_t kDepth = 16;

  struct Frame {
    uint8_t data[MAX_FRAME_SIZE] {};
    size_t len = 0;
  };

  bool enqueue(Frame queue[], volatile uint8_t& head, volatile uint8_t& tail, const uint8_t src[], size_t len) {
    if (!enabled_ || src == nullptr || len == 0 || len > MAX_FRAME_SIZE) {
      return false;
    }
    uint8_t next = static_cast<uint8_t>((head + 1) % kDepth);
    if (next == tail) {
      return false;
    }
    memcpy(queue[head].data, src, len);
    queue[head].len = len;
    head = next;
    return true;
  }

  bool dequeue(Frame queue[], volatile uint8_t& head, volatile uint8_t& tail, uint8_t dest[], size_t* len) {
    if (!enabled_ || dest == nullptr || len == nullptr || tail == head) {
      return false;
    }
    memcpy(dest, queue[tail].data, queue[tail].len);
    *len = queue[tail].len;
    tail = static_cast<uint8_t>((tail + 1) % kDepth);
    return true;
  }

  bool enabled_ = false;
  Frame host_queue_[kDepth] {};
  Frame node_queue_[kDepth] {};
  volatile uint8_t host_head_ = 0;
  volatile uint8_t host_tail_ = 0;
  volatile uint8_t node_head_ = 0;
  volatile uint8_t node_tail_ = 0;
};

LoopbackSerialInterface g_loopback_serial;
StdRNG* g_fast_rng = nullptr;
SimpleMeshTables* g_tables = nullptr;
DataStore* g_store = nullptr;
MyMesh* g_runtime_mesh = nullptr;
TaskHandle_t g_radio_init_task = nullptr;

constexpr MeshRadioPreset kRadioPresets[] = {
    {"AU", "Australia", "915.800MHz / SF10 / BW250 / CR5", 915.800f, 250.0f, 10, 5},
    {"AU-N", "Australia (Narrow)", "916.575MHz / SF7 / BW62.5 / CR8", 916.575f, 62.5f, 7, 8},
    {"AU-M", "Australia (Mid)", "915.075MHz / SF9 / BW125 / CR5", 915.075f, 125.0f, 9, 5},
    {"AU-SA/WA", "Australia: SA, WA", "923.125MHz / SF8 / BW62.5 / CR8", 923.125f, 62.5f, 8, 8},
    {"AU-QLD", "Australia: QLD", "923.125MHz / SF8 / BW62.5 / CR5", 923.125f, 62.5f, 8, 5},
    {"EU/UK-N", "EU/UK (Narrow)", "869.618MHz / SF8 / BW62.5 / CR8", 869.618f, 62.5f, 8, 8},
    {"EU/UK-OLD", "EU/UK (Deprecated)", "869.525MHz / SF11 / BW250 / CR5", 869.525f, 250.0f, 11, 5},
    {"CZ-N", "Czech Republic (Narrow)", "869.432MHz / SF7 / BW62.5 / CR5", 869.432f, 62.5f, 7, 5},
    {"EU433-LR", "EU 433MHz (Long Range)", "433.650MHz / SF11 / BW250 / CR5", 433.650f, 250.0f, 11, 5},
    {"EU433-N", "EU 433MHz (Narrow)", "433.650MHz / SF8 / BW62.5 / CR8", 433.650f, 62.5f, 8, 8},
    {"NZ", "New Zealand", "917.375MHz / SF11 / BW250 / CR5", 917.375f, 250.0f, 11, 5},
    {"NZ-N", "New Zealand (Narrow)", "917.375MHz / SF7 / BW62.5 / CR5", 917.375f, 62.5f, 7, 5},
    {"PT-433", "Portugal 433", "433.375MHz / SF9 / BW62.5 / CR6", 433.375f, 62.5f, 9, 6},
    {"PT-868", "Portugal 868", "869.618MHz / SF7 / BW62.5 / CR6", 869.618f, 62.5f, 7, 6},
    {"CH", "Switzerland", "869.618MHz / SF8 / BW62.5 / CR8", 869.618f, 62.5f, 8, 8},
    {"US/CA", "USA/Canada (Recommended)", "910.525MHz / SF7 / BW62.5 / CR5", 910.525f, 62.5f, 7, 5},
    {"VN-N", "Vietnam (Narrow)", "920.250MHz / SF8 / BW62.5 / CR5", 920.250f, 62.5f, 8, 5},
    {"VN-OLD", "Vietnam (Deprecated)", "920.250MHz / SF11 / BW250 / CR5", 920.250f, 250.0f, 11, 5},
};

constexpr char kMeshcoreServiceUuid[] = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr char kMeshcoreRxUuid[] = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr char kMeshcoreTxUuid[] = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";

class CompanionAdvertisedDeviceCallbacks : public BLEAdvertisedDeviceCallbacks {
 public:
  void onResult(BLEAdvertisedDevice advertisedDevice) override {
    if (!advertisedDevice.isAdvertisingService(BLEUUID(kMeshcoreServiceUuid))) {
      return;
    }

    if (g_mesh_service == nullptr) {
      return;
    }

    std::string name = advertisedDevice.haveName() ? advertisedDevice.getName() : "MeshCore";
    std::string address = advertisedDevice.getAddress().toString();
    g_mesh_service->upsertBlePeer(name.c_str(), address.c_str(), advertisedDevice.getRSSI(),
                                  static_cast<uint8_t>(advertisedDevice.getAddressType()), false);
  }
};

class CompanionClientCallbacks : public BLEClientCallbacks {
 public:
  void onConnect(BLEClient* client) override {
    (void)client;
  }

  void onDisconnect(BLEClient* client) override {
    (void)client;
    if (g_mesh_service != nullptr) {
      g_mesh_service->handleBleDisconnect();
    }
  }
};

class CompanionSecurityCallbacks : public BLESecurityCallbacks {
 public:
  uint32_t onPassKeyRequest() override {
    if (g_mesh_service != nullptr) {
      g_mesh_service->handleBlePasskeyRequest();
      return g_mesh_service->blePinValue();
    }
    return 123456;
  }

  void onPassKeyNotify(uint32_t pass_key) override {
    if (g_mesh_service != nullptr) {
      g_mesh_service->handleBlePasskeyNotify(pass_key);
    }
  }

  bool onSecurityRequest() override {
    if (g_mesh_service != nullptr) {
      return g_mesh_service->handleBleSecurityRequest();
    }
    return true;
  }

  void onAuthenticationComplete(esp_ble_auth_cmpl_t cmpl) override {
    if (g_mesh_service != nullptr) {
      g_mesh_service->handleBleAuthenticationComplete(cmpl.success);
    }
  }

  bool onConfirmPIN(uint32_t pass_key) override {
    if (g_mesh_service != nullptr) {
      return g_mesh_service->handleBleConfirmPin(pass_key);
    }
    return true;
  }
};

CompanionAdvertisedDeviceCallbacks g_scan_callbacks;
CompanionClientCallbacks g_client_callbacks;
CompanionSecurityCallbacks g_security_callbacks;

void onBleScanComplete(BLEScanResults results) {
  (void)results;
  if (g_mesh_service != nullptr) {
    g_mesh_service->handleScanComplete();
  }
}

constexpr uint8_t kCmdAppStart = 1;
constexpr uint8_t kCmdSendTxtMsg = 2;
constexpr uint8_t kCmdSendChannelTxtMsg = 3;
constexpr uint8_t kCmdGetContacts = 4;
constexpr uint8_t kCmdSetDeviceTime = 6;
constexpr uint8_t kCmdSendSelfAdvert = 7;
constexpr uint8_t kCmdSetAdvertName = 8;
constexpr uint8_t kCmdAddUpdateContact = 9;
constexpr uint8_t kCmdSyncNextMessage = 10;
constexpr uint8_t kCmdSetRadioParams = 11;
constexpr uint8_t kCmdGetBatteryAndStorage = 20;
constexpr uint8_t kCmdDeviceQuery = 22;
constexpr uint8_t kCmdGetChannel = 31;
constexpr uint8_t kCmdSetChannel = 32;

constexpr uint8_t kRespOk = 0x00;
constexpr uint8_t kRespError = 0x01;
constexpr uint8_t kRespContactsStart = 0x02;
constexpr uint8_t kRespContact = 0x03;
constexpr uint8_t kRespContactsEnd = 0x04;
constexpr uint8_t kRespSelfInfo = 0x05;
constexpr uint8_t kRespSent = 0x06;
constexpr uint8_t kRespContactMsg = 0x07;
constexpr uint8_t kRespChannelMsg = 0x08;
constexpr uint8_t kRespNoMoreMessages = 0x0A;
constexpr uint8_t kRespBattery = 0x0C;
constexpr uint8_t kRespDeviceInfo = 0x0D;
constexpr uint8_t kRespContactMsgV3 = 0x10;
constexpr uint8_t kRespChannelMsgV3 = 0x11;
constexpr uint8_t kRespChannelInfo = 0x12;

constexpr uint8_t kPushAdvert = 0x80;
constexpr uint8_t kPushMessagesWaiting = 0x83;
constexpr uint8_t kPushNewAdvert = 0x8A;

constexpr uint8_t kTxtTypePlain = 0;

constexpr uint32_t kBootKickMs = 250;
constexpr uint32_t kBootstrapTimeoutMs = 4000;
constexpr uint32_t kActionTimeoutMs = 5000;
constexpr uint32_t kLinkStaleMs = 20000;
constexpr uint32_t kScanRestartMs = 3000;
constexpr uint32_t kMessagePollMs = 3000;
constexpr uint8_t kProtocolVersion = 10;

uint32_t readLe32(const uint8_t* src) {
  uint32_t value = 0;
  memcpy(&value, src, sizeof(value));
  return value;
}

const char* kCompanionAppName = "WaveMesh Companion";

void radioInitTask(void* arg) {
  MeshService* service = static_cast<MeshService*>(arg);
  if (service == nullptr) {
    vTaskDelete(nullptr);
    return;
  }

  service->setRadioStage("SPIFFS");
  Serial.println("[WaveMesh] radio init: starting");

  if (!SPIFFS.begin(true)) {
    Serial.println("[WaveMesh] radio init: SPIFFS mount failed");
    service->markRadioRuntimeFailed();
    g_radio_init_task = nullptr;
    vTaskDelete(nullptr);
    return;
  }

  Serial.println("[WaveMesh] radio init: SPIFFS ready");

  service->setRadioStage("Radio init");
  if (!radio_init()) {
    service->setRadioStage(radio_last_stage());
    Serial.println("[WaveMesh] radio init: radio_init() failed");
    service->markRadioRuntimeFailed();
    g_radio_init_task = nullptr;
    vTaskDelete(nullptr);
    return;
  }

  Serial.println("[WaveMesh] radio init: radio ready");

  service->setRadioStage("Store init");
  g_fast_rng = new StdRNG();
  g_fast_rng->begin(radio_get_rng_seed());
  g_store = new DataStore(SPIFFS, rtc_clock);
  g_store->begin();
  g_tables = new SimpleMeshTables();
  g_runtime_mesh = new MyMesh(radio_driver, *g_fast_rng, rtc_clock, *g_tables, *g_store);
  service->setRadioStage("Mesh begin");
  g_runtime_mesh->begin(false);
  service->setRadioStage("Iface start");
  g_runtime_mesh->startInterface(g_loopback_serial);
  sensors.begin();

  service->markRadioRuntimeReady();
  g_radio_init_task = nullptr;
  vTaskDelete(nullptr);
}

}  // namespace

MeshService::MeshService() {
  copyText(node_name_, sizeof(node_name_), board_config::kDefaultNodeName);
  copyText(destination_, sizeof(destination_), board_config::kDefaultDestination);
  copyText(ble_pin_, sizeof(ble_pin_), board_config::kDefaultBlePin);
  remembered_ble_address_[0] = '\0';
  copyText(stats_.mode, sizeof(stats_.mode), "Booting");
}

void MeshService::begin(bool demo_mode) {
  if (started_) {
    return;
  }

  started_ = true;
  demo_mode_ = demo_mode;
  g_mesh_service = this;
  bool panel_ready = stats_.panel_ready;
  stats_.panel_ready = panel_ready;
  stats_.lora_ready = false;
  stats_.upstream_meshcore_present = false;
  stats_.frequency_mhz = board_config::kLoraFrequencyMhz;
  stats_.bandwidth_khz = board_config::kLoraBandwidthKhz;
  stats_.spreading_factor = board_config::kLoraSpreadingFactor;
  stats_.coding_rate = board_config::kLoraCodingRate;
  stats_.tx_power_dbm = board_config::kLoraTxPowerDbm;
  stats_.sent_packets = 0;
  stats_.seen_nodes = 0;
  stats_.queued_messages = 0;
  stats_.last_rssi = 0;
  stats_.last_snr = 0;
  copyText(stats_.mode, sizeof(stats_.mode), "Radio boot");

  loadPersistedNodeName();
  loadPersistedBlePin();
  loadPersistedBlePeer();
  loadPersistedRadioSettings();
  loadPersistedMessages();
  ensurePublicChannel();
  beginBle();
  updateStatsSummary();
}

void MeshService::loop() {
  if (!started_ || !ble_initialized_) {
    return;
  }

  driveBleConnection();

  size_t frame_len = 0;
  while (popIncomingFrame(rx_queue_[0].data, &frame_len)) {
    last_rx_ms_ = millis();
    stats_.upstream_meshcore_present = true;
    handleIncomingFrame(rx_queue_[0].data, frame_len);
  }

  handleTimeout();
  if (connected_ &&
      pending_.kind == PendingKind::kNone &&
      queued_radio_preset_index_ >= 0 &&
      boot_phase_ == BootPhase::kReady) {
    applyRadioPreset(static_cast<size_t>(queued_radio_preset_index_));
    queued_radio_preset_index_ = kCustomPresetIndex;
  }
  if (connected_ && pending_.kind == PendingKind::kNone) {
    driveBootstrap();
  }

  if (radio_runtime_ready_ && g_runtime_mesh != nullptr) {
    g_runtime_mesh->loop();
    sensors.loop();
    rtc_clock.tick();
  }

  updateStatsSummary();
}

void MeshService::setPanelReady(bool ready) {
  stats_.panel_ready = ready;
}

void MeshService::setNodeName(const char* value) {
  if (value == nullptr || value[0] == '\0' || pending_.kind != PendingKind::kNone || !connected_) {
    return;
  }

  uint8_t frame[kFrameMax] {};
  size_t len = 1;
  frame[0] = kCmdSetAdvertName;
  size_t name_len = strnlen(value, sizeof(node_name_) - 1);
  memcpy(&frame[len], value, name_len);
  len += name_len;

  if (beginCommand(PendingKind::kSetName, frame, len, kActionTimeoutMs)) {
    copyText(node_name_, sizeof(node_name_), value);
    savePersistedNodeName();
  }
}

void MeshService::setDestination(const char* value) {
  if (value == nullptr || value[0] == '\0') {
    return;
  }
  copyText(destination_, sizeof(destination_), value);
}

bool MeshService::setActiveChannel(size_t index) {
  if (index >= channel_count_ || !isChannelSlotUsable(index)) {
    return false;
  }
  active_channel_index_ = index;
  active_target_is_channel_ = true;
  copyText(destination_, sizeof(destination_), channels_[index].name);
  return true;
}

bool MeshService::createChannel(const char* name, const char* psk_base64) {
  if (name == nullptr || name[0] == '\0' || pending_.kind != PendingKind::kNone || !connected_) {
    return false;
  }

  int target_index = nextFreeChannelIndex();
  if (target_index < 1 || target_index >= static_cast<int>(kMaxChannels)) {
    return false;
  }

  char normalized_secret[33] {};
  if (psk_base64 == nullptr || psk_base64[0] == '\0') {
    if (!generateRandomSecret(normalized_secret, sizeof(normalized_secret))) {
      return false;
    }
  } else if (!normalizeSecret(psk_base64, normalized_secret, sizeof(normalized_secret))) {
    return false;
  }

  uint8_t secret[16] {};
  if (!decodeHex16(normalized_secret, secret, sizeof(secret))) {
    return false;
  }

  uint8_t frame[50] {};
  frame[0] = kCmdSetChannel;
  frame[1] = static_cast<uint8_t>(target_index);
  copyText(reinterpret_cast<char*>(&frame[2]), 32, name);
  memcpy(&frame[34], secret, sizeof(secret));

  if (!beginCommand(PendingKind::kSetChannel, frame, sizeof(frame), kActionTimeoutMs, target_index)) {
    return false;
  }

  copyText(channels_[target_index].name, sizeof(channels_[target_index].name), name);
  copyText(channels_[target_index].secret_hex, sizeof(channels_[target_index].secret_hex), normalized_secret);
  if (static_cast<size_t>(target_index) >= channel_count_) {
    channel_count_ = static_cast<size_t>(target_index + 1);
  }
  return setActiveChannel(static_cast<size_t>(target_index));
}

bool MeshService::deleteChannel(size_t index) {
  if (!canDeleteChannel(index)) {
    return false;
  }

  memset(&channels_[index], 0, sizeof(channels_[index]));
  while (channel_count_ > 0 && channels_[channel_count_ - 1].name[0] == '\0') {
    --channel_count_;
  }
  ensurePublicChannel();
  if (!isChannelSlotUsable(active_channel_index_)) {
    active_channel_index_ = firstUsableChannelIndex();
  }
  if (active_channel_index_ < channel_count_ && isChannelSlotUsable(active_channel_index_)) {
    copyText(destination_, sizeof(destination_), channels_[active_channel_index_].name);
  }
  return true;
}

bool MeshService::canDeleteChannel(size_t index) const {
  if (index >= channel_count_ || !isChannelSlotUsable(index)) {
    return false;
  }
  return strcmp(channels_[index].name, "#Public") != 0;
}

bool MeshService::setActiveContact(size_t index) {
  if (index >= contact_count_) {
    return false;
  }
  active_contact_index_ = index;
  active_target_is_channel_ = false;
  copyText(destination_, sizeof(destination_), contacts_[index].name);
  return true;
}

bool MeshService::createContact(const char* name, const char* public_key_hex, uint8_t type, const char* channel_tag) {
  if (name == nullptr || name[0] == '\0' || public_key_hex == nullptr || !isHexString(public_key_hex, 64) ||
      pending_.kind != PendingKind::kNone || !connected_) {
    return false;
  }

  uint8_t pubkey[32] {};
  if (!hexToBytes(public_key_hex, pubkey, sizeof(pubkey))) {
    return false;
  }

  const char* resolved_channel = channel_tag;
  if (resolved_channel == nullptr || resolved_channel[0] == '\0') {
    resolved_channel = activeChannelName();
  }

  uint8_t frame[1 + 32 + 1 + 1 + 1 + 64 + 32 + 4 + 4 + 4 + 4] {};
  size_t pos = 0;
  frame[pos++] = kCmdAddUpdateContact;
  memcpy(&frame[pos], pubkey, sizeof(pubkey));
  pos += sizeof(pubkey);
  frame[pos++] = type;
  frame[pos++] = 0;
  frame[pos++] = kOutPathUnknown;
  memset(&frame[pos], 0, 64);
  pos += 64;
  copyText(reinterpret_cast<char*>(&frame[pos]), 32, name);
  pos += 32;
  uint32_t zero = 0;
  memcpy(&frame[pos], &zero, 4);
  pos += 4;
  memcpy(&frame[pos], &zero, 4);
  pos += 4;
  memcpy(&frame[pos], &zero, 4);
  pos += 4;
  uint32_t last_mod = millis() / 1000;
  memcpy(&frame[pos], &last_mod, 4);
  pos += 4;

  if (!beginCommand(PendingKind::kAddContact, frame, pos, kActionTimeoutMs)) {
    return false;
  }

  MeshContact contact {};
  copyText(contact.name, sizeof(contact.name), name);
  copyText(contact.public_key_hex, sizeof(contact.public_key_hex), public_key_hex);
  contact.type = type;
  copyText(contact.channel_tag, sizeof(contact.channel_tag), resolved_channel);
  upsertContact(contact);
  return setActiveContact(contact_count_ - 1);
}

const char* MeshService::nodeName() {
  return node_name_;
}

const char* MeshService::destination() {
  return destination_;
}

const char* MeshService::activeChannelName() const {
  if (!isChannelSlotUsable(active_channel_index_)) {
    size_t fallback = firstUsableChannelIndex();
    if (isChannelSlotUsable(fallback)) {
      return channels_[fallback].name;
    }
    return destination_;
  }
  return channels_[active_channel_index_].name;
}

size_t MeshService::activeChannelIndex() const {
  return active_channel_index_;
}

const char* MeshService::activeContactName() const {
  if (active_contact_index_ >= contact_count_) {
    return destination_;
  }
  return contacts_[active_contact_index_].name;
}

size_t MeshService::activeContactIndex() const {
  return active_contact_index_;
}

bool MeshService::activeTargetIsChannel() const {
  return active_target_is_channel_;
}

const char* MeshService::activeTargetName() const {
  return active_target_is_channel_ ? activeChannelName() : activeContactName();
}

const char* MeshService::blePin() const {
  return ble_pin_;
}

bool MeshService::sendMessage(const char* body) {
  if (body == nullptr || body[0] == '\0' || pending_.kind != PendingKind::kNone || !connected_) {
    return false;
  }

  const size_t text_len = strnlen(body, 160);
  if (text_len == 0) {
    return false;
  }

  const uint32_t stamp = millis() / 1000;
  if (active_target_is_channel_) {
    size_t channel_index = active_channel_index_;
    if (!isChannelSlotUsable(channel_index)) {
      channel_index = firstUsableChannelIndex();
    }
    if (!isChannelSlotUsable(channel_index)) {
      return false;
    }
    active_channel_index_ = channel_index;
    copyText(destination_, sizeof(destination_), channels_[channel_index].name);

    uint8_t frame[kFrameMax] {};
    size_t pos = 0;
    frame[pos++] = kCmdSendChannelTxtMsg;
    frame[pos++] = kTxtTypePlain;
    frame[pos++] = static_cast<uint8_t>(channel_index);
    memcpy(&frame[pos], &stamp, 4);
    pos += 4;
    memcpy(&frame[pos], body, text_len);
    pos += text_len;
    if (!beginCommand(PendingKind::kSendChannelMessage, frame, pos, kActionTimeoutMs)) {
      return false;
    }
  } else {
    if (active_contact_index_ >= contact_count_) {
      return false;
    }
    uint8_t pubkey[32] {};
    if (!hexToBytes(contacts_[active_contact_index_].public_key_hex, pubkey, sizeof(pubkey))) {
      return false;
    }

    uint8_t frame[kFrameMax] {};
    size_t pos = 0;
    frame[pos++] = kCmdSendTxtMsg;
    frame[pos++] = kTxtTypePlain;
    frame[pos++] = 0;
    memcpy(&frame[pos], &stamp, 4);
    pos += 4;
    memcpy(&frame[pos], pubkey, 6);
    pos += 6;
    memcpy(&frame[pos], body, text_len);
    pos += text_len;
    if (!beginCommand(PendingKind::kSendContactMessage, frame, pos, kActionTimeoutMs)) {
      return false;
    }
  }

  appendMessage(node_name_, activeTargetName(), body, true, stamp);
  stats_.sent_packets++;
  return true;
}

bool MeshService::exportChannelPayload(size_t index, char* out, size_t out_size) const {
  if (out == nullptr || out_size == 0 || index >= channel_count_) {
    return false;
  }

  const MeshChannel& channel = channels_[index];
  char encoded_name[96] {};
  if (!urlEncode(channel.name, encoded_name, sizeof(encoded_name))) {
    return false;
  }

  int written = snprintf(out, out_size, "meshcore://channel/add?name=%s&secret=%s", encoded_name, channel.secret_hex);
  if (written < 0 || static_cast<size_t>(written) >= out_size) {
    out[0] = '\0';
    return false;
  }
  return true;
}

bool MeshService::exportContactPayload(size_t index, char* out, size_t out_size) const {
  if (out == nullptr || out_size == 0 || index >= contact_count_) {
    return false;
  }

  const MeshContact& contact = contacts_[index];
  char encoded_name[96] {};
  if (!urlEncode(contact.name, encoded_name, sizeof(encoded_name))) {
    return false;
  }

  int written = snprintf(out, out_size, "meshcore://contact/add?name=%s&public_key=%s&type=%u", encoded_name,
                         contact.public_key_hex, static_cast<unsigned>(contact.type));
  if (written < 0 || static_cast<size_t>(written) >= out_size) {
    out[0] = '\0';
    return false;
  }
  return true;
}

bool MeshService::applyRadioPreset(size_t index) {
  if (index >= radioPresetCount() || !connected_) {
    return false;
  }

  if (pending_.kind != PendingKind::kNone || boot_phase_ != BootPhase::kReady) {
    queued_radio_preset_index_ = static_cast<int>(index);
    drain_messages_ = false;
    copyText(stats_.mode, sizeof(stats_.mode), "Radio wait");
    return true;
  }

  const MeshRadioPreset& preset = kRadioPresets[index];
  uint8_t frame[12] {};
  size_t pos = 0;
  frame[pos++] = kCmdSetRadioParams;
  uint32_t freq = packFrequencyKhz1000(preset.frequency_mhz);
  uint32_t bw = static_cast<uint32_t>(preset.bandwidth_khz * 1000.0f);
  memcpy(&frame[pos], &freq, 4);
  pos += 4;
  memcpy(&frame[pos], &bw, 4);
  pos += 4;
  frame[pos++] = preset.spreading_factor;
  frame[pos++] = preset.coding_rate;
  frame[pos++] = 0;

  if (!beginCommand(PendingKind::kSetRadioParams, frame, pos, kActionTimeoutMs, static_cast<int>(index))) {
    return false;
  }
  copyText(stats_.mode, sizeof(stats_.mode), "Radio apply");
  return true;
}

bool MeshService::sendSelfAdvert(bool flood) {
  if (!connected_ || pending_.kind != PendingKind::kNone || boot_phase_ != BootPhase::kReady) {
    return false;
  }

  uint8_t frame[2] {};
  frame[0] = kCmdSendSelfAdvert;
  frame[1] = flood ? 1 : 0;
  if (!beginCommand(PendingKind::kSendSelfAdvert, frame, sizeof(frame), kActionTimeoutMs, flood ? 1 : 0)) {
    return false;
  }

  copyText(stats_.mode, sizeof(stats_.mode), flood ? "Flood advert" : "Zerohop advert");
  return true;
}

bool MeshService::setBlePin(const char* value) {
  if (!isValidBlePin(value)) {
    return false;
  }
  copyText(ble_pin_, sizeof(ble_pin_), value);
  savePersistedBlePin();
  configureBleSecurity();
  return true;
}

bool MeshService::clearActiveConversationHistory() {
  size_t write_index = 0;
  bool removed = false;
  for (size_t i = 0; i < message_count_; ++i) {
    const MeshMessage& msg = messages_[i];
    bool belongs = false;
    if (active_target_is_channel_) {
      belongs = strcmp(msg.to, activeChannelName()) == 0;
    } else {
      const char* contact = activeContactName();
      const bool inbound = !msg.outgoing && strcmp(msg.from, contact) == 0 && strcmp(msg.to, node_name_) == 0;
      const bool outbound = msg.outgoing && strcmp(msg.to, contact) == 0;
      belongs = inbound || outbound;
    }

    if (belongs) {
      removed = true;
      continue;
    }
    if (write_index != i) {
      messages_[write_index] = messages_[i];
    }
    ++write_index;
  }

  if (!removed) {
    return false;
  }

  message_count_ = write_index;
  stats_.queued_messages = message_count_;
  if (message_count_ == 0) {
    clearPersistedMessages();
  } else {
    savePersistedMessages();
  }
  return true;
}

const MeshStats& MeshService::stats() const {
  return stats_;
}

size_t MeshService::messageCount() const {
  return message_count_;
}

size_t MeshService::nodeCount() const {
  return node_count_;
}

size_t MeshService::channelCount() const {
  return channel_count_;
}

size_t MeshService::contactCount() const {
  return contact_count_;
}

uint32_t MeshService::reportedContactCount() const {
  return reported_contact_count_;
}

uint32_t MeshService::receivedContactFrameCount() const {
  return received_contact_frames_;
}

uint32_t MeshService::storedContactFrameCount() const {
  return stored_contact_frames_;
}

uint32_t MeshService::droppedBleFrameCount() const {
  return dropped_ble_frames_;
}

uint32_t MeshService::contactEndCount() const {
  return contact_end_count_;
}

uint32_t MeshService::timeoutCount() const {
  return timeout_count_;
}

uint8_t MeshService::lastResponseCode() const {
  return last_response_code_;
}

uint8_t MeshService::lastErrorCode() const {
  return last_error_code_;
}

uint32_t MeshService::lastContactLastmod() const {
  return last_contact_lastmod_;
}

uint32_t MeshService::lastContactFrameLen() const {
  return last_contact_frame_len_;
}

const char* MeshService::lastContactPreview() const {
  return last_contact_preview_;
}

size_t MeshService::radioPresetCount() const {
  return sizeof(kRadioPresets) / sizeof(kRadioPresets[0]);
}

const MeshRadioPreset& MeshService::radioPresetAt(size_t index) const {
  return kRadioPresets[index];
}

int MeshService::activeRadioPresetIndex() const {
  constexpr float kFreqToleranceMhz = 0.01f;
  constexpr float kBandwidthToleranceKhz = 0.1f;
  for (size_t i = 0; i < radioPresetCount(); ++i) {
    const MeshRadioPreset& preset = kRadioPresets[i];
    if (std::fabs(preset.frequency_mhz - stats_.frequency_mhz) < kFreqToleranceMhz &&
        std::fabs(preset.bandwidth_khz - stats_.bandwidth_khz) < kBandwidthToleranceKhz &&
        preset.spreading_factor == stats_.spreading_factor && preset.coding_rate == stats_.coding_rate) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

const MeshMessage& MeshService::messageAt(size_t index) const {
  return messages_[index];
}

const MeshNode& MeshService::nodeAt(size_t index) const {
  return nodes_[index];
}

const MeshChannel& MeshService::channelAt(size_t index) const {
  return channels_[index];
}

const MeshContact& MeshService::contactAt(size_t index) const {
  return contacts_[index];
}

size_t MeshService::blePeerCount() const {
  return ble_peer_count_;
}

const MeshBlePeer& MeshService::blePeerAt(size_t index) const {
  return ble_peers_[index];
}

bool MeshService::connectBlePeer(size_t index) {
  if (index >= ble_peer_count_) {
    return false;
  }

  if (ble_client_ == nullptr) {
    ble_client_ = BLEDevice::createClient();
    ble_client_->setClientCallbacks(&g_client_callbacks);
  }

  if (ble_client_ != nullptr && ble_client_->isConnected()) {
    ble_client_->disconnect();
  }

  BLEAddress address(std::string(ble_peers_[index].address));
  copyText(radio_stage_, sizeof(radio_stage_), "BLE connect");
  ble_auth_complete_ = false;
  ble_auth_success_ = false;
  if (!ble_client_->connect(address, static_cast<esp_ble_addr_type_t>(ble_peers_[index].address_type))) {
    copyText(radio_stage_, sizeof(radio_stage_), "BLE retry");
    return false;
  }

  if (!ble_client_->setMTU(185)) {
    ble_client_->disconnect();
    copyText(radio_stage_, sizeof(radio_stage_), "BLE mtu");
    return false;
  }

  const uint32_t auth_started = millis();
  while (ble_client_->isConnected() && !ble_auth_complete_ && millis() - auth_started < 8000) {
    delay(10);
  }
  if (!ble_auth_complete_ || !ble_auth_success_) {
    if (ble_client_->isConnected()) {
      ble_client_->disconnect();
    }
    copyText(radio_stage_, sizeof(radio_stage_), ble_auth_complete_ ? "BLE auth" : "BLE pin?");
    return false;
  }

  BLERemoteService* service = ble_client_->getService(BLEUUID(kMeshcoreServiceUuid));
  if (service == nullptr) {
    ble_client_->disconnect();
    copyText(radio_stage_, sizeof(radio_stage_), "BLE svc");
    return false;
  }

  ble_rx_char_ = service->getCharacteristic(BLEUUID(kMeshcoreRxUuid));
  ble_tx_char_ = service->getCharacteristic(BLEUUID(kMeshcoreTxUuid));
  if (ble_rx_char_ == nullptr || ble_tx_char_ == nullptr) {
    ble_client_->disconnect();
    ble_rx_char_ = nullptr;
    ble_tx_char_ = nullptr;
    copyText(radio_stage_, sizeof(radio_stage_), "BLE char");
    return false;
  }

  if (ble_tx_char_->canNotify()) {
    ble_tx_char_->registerForNotify(
        [](BLERemoteCharacteristic* characteristic, uint8_t* data, size_t len, bool is_notify) {
          (void)characteristic;
          (void)is_notify;
          if (g_mesh_service != nullptr) {
            g_mesh_service->onBleNotification(data, len);
          }
        },
        true, true);
  }

  connected_ = true;
  stats_.upstream_meshcore_present = true;
  boot_phase_ = BootPhase::kSendAppStart;
  clearPendingCommand();
  last_rx_ms_ = millis();
  last_message_poll_ms_ = 0;
  for (size_t i = 0; i < ble_peer_count_; ++i) {
    ble_peers_[i].connected = (i == index);
  }
  copyText(remembered_ble_address_, sizeof(remembered_ble_address_), ble_peers_[index].address);
  savePersistedBlePeer();
  auto_connect_armed_ = false;
  copyText(radio_stage_, sizeof(radio_stage_), "BLE linked");
  copyText(stats_.mode, sizeof(stats_.mode), "BLE linked");
  return true;
}

void MeshService::markRadioRuntimeFailed() {
  radio_runtime_failed_ = true;
}

void MeshService::markRadioRuntimeReady() {
  radio_runtime_ready_ = true;
  copyText(radio_stage_, sizeof(radio_stage_), "Radio ready");
}

void MeshService::setRadioStage(const char* value) {
  copyText(radio_stage_, sizeof(radio_stage_), value);
}

void MeshService::handleScanComplete() {
  scan_active_ = false;
  last_scan_start_ms_ = millis();
  if (!connected_ && remembered_ble_address_[0] != '\0') {
    for (size_t i = 0; i < ble_peer_count_; ++i) {
      if (strcmp(ble_peers_[i].address, remembered_ble_address_) == 0) {
        copyText(radio_stage_, sizeof(radio_stage_), "Auto BLE");
        auto_connect_armed_ = true;
        return;
      }
    }
  }
  if (!connected_) {
    copyText(radio_stage_, sizeof(radio_stage_), ble_peer_count_ > 0 ? "BLE found" : "BLE scan");
  }
}

void MeshService::copyText(char* dest, size_t dest_size, const char* src) {
  if (dest_size == 0) {
    return;
  }
  strncpy(dest, src ? src : "", dest_size - 1);
  dest[dest_size - 1] = '\0';
}

bool MeshService::isValidBlePin(const char* value) const {
  if (value == nullptr || strlen(value) != 6) {
    return false;
  }
  for (size_t i = 0; i < 6; ++i) {
    if (value[i] < '0' || value[i] > '9') {
      return false;
    }
  }
  return true;
}

uint32_t MeshService::blePinValue() const {
  return static_cast<uint32_t>(strtoul(ble_pin_, nullptr, 10));
}

bool MeshService::normalizeSecret(const char* input, char* out_hex, size_t out_size) const {
  if (out_hex == nullptr || out_size < 33 || input == nullptr) {
    return false;
  }

  uint8_t bytes[16] {};
  if (!decodeHex16(input, bytes, sizeof(bytes)) && !decodeBase6416(input, bytes, sizeof(bytes))) {
    return false;
  }

  bytesToHex(bytes, sizeof(bytes), out_hex, out_size);
  return true;
}

bool MeshService::generateRandomSecret(char* out_hex, size_t out_size) const {
  if (out_hex == nullptr || out_size < 33) {
    return false;
  }

  uint8_t bytes[16] {};
  esp_fill_random(bytes, sizeof(bytes));
  bytesToHex(bytes, sizeof(bytes), out_hex, out_size);
  return true;
}

bool MeshService::decodeHex16(const char* input, uint8_t* out, size_t out_len) const {
  return hexToBytes(input, out, out_len);
}

bool MeshService::isHexString(const char* input, size_t exact_len) const {
  if (input == nullptr || strlen(input) != exact_len) {
    return false;
  }
  for (size_t i = 0; i < exact_len; ++i) {
    char c = input[i];
    bool is_hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    if (!is_hex) {
      return false;
    }
  }
  return true;
}

bool MeshService::decodeBase6416(const char* input, uint8_t* out, size_t out_len) const {
  if (input == nullptr || out == nullptr || out_len != 16) {
    return false;
  }

  auto base64Value = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    if (c == '=') return -2;
    return -1;
  };

  uint32_t acc = 0;
  int bits = 0;
  size_t out_index = 0;
  for (size_t i = 0; input[i] != '\0'; ++i) {
    int value = base64Value(input[i]);
    if (value == -1) {
      if (isspace(static_cast<unsigned char>(input[i])) != 0) {
        continue;
      }
      return false;
    }
    if (value == -2) {
      break;
    }
    acc = (acc << 6) | static_cast<uint32_t>(value);
    bits += 6;
    while (bits >= 8) {
      bits -= 8;
      if (out_index >= out_len) {
        return false;
      }
      out[out_index++] = static_cast<uint8_t>((acc >> bits) & 0xFF);
    }
  }
  return out_index == out_len;
}

bool MeshService::urlEncode(const char* input, char* out, size_t out_size) const {
  if (input == nullptr || out == nullptr || out_size == 0) {
    return false;
  }

  static constexpr char kHex[] = "0123456789ABCDEF";
  size_t pos = 0;
  for (size_t i = 0; input[i] != '\0'; ++i) {
    unsigned char c = static_cast<unsigned char>(input[i]);
    bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                c == '_' || c == '.' || c == '~';
    if (safe) {
      if (pos + 1 >= out_size) {
        return false;
      }
      out[pos++] = static_cast<char>(c);
    } else {
      if (pos + 3 >= out_size) {
        return false;
      }
      out[pos++] = '%';
      out[pos++] = kHex[(c >> 4) & 0x0F];
      out[pos++] = kHex[c & 0x0F];
    }
  }
  out[pos] = '\0';
  return true;
}

bool MeshService::hexToBytes(const char* input, uint8_t* out, size_t out_len) const {
  if (input == nullptr || out == nullptr || strlen(input) != out_len * 2) {
    return false;
  }

  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };

  for (size_t i = 0; i < out_len; ++i) {
    int hi = nibble(input[i * 2]);
    int lo = nibble(input[i * 2 + 1]);
    if (hi < 0 || lo < 0) {
      return false;
    }
    out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return true;
}

void MeshService::bytesToHex(const uint8_t* input, size_t len, char* out, size_t out_size) const {
  static constexpr char kHex[] = "0123456789abcdef";
  if (out_size < len * 2 + 1) {
    if (out_size > 0) {
      out[0] = '\0';
    }
    return;
  }
  for (size_t i = 0; i < len; ++i) {
    out[i * 2] = kHex[(input[i] >> 4) & 0x0F];
    out[i * 2 + 1] = kHex[input[i] & 0x0F];
  }
  out[len * 2] = '\0';
}

uint32_t MeshService::packFrequencyKhz1000(float mhz) const {
  return static_cast<uint32_t>(mhz * 1000.0f);
}

void MeshService::loadPersistedRadioSettings() {
  if (!prefs_.begin("wavemesh", true)) {
    return;
  }

  int preset_index = prefs_.getInt("rf_preset", kCustomPresetIndex);
  float freq = prefs_.getFloat("rf_freq", stats_.frequency_mhz);
  float bw = prefs_.getFloat("rf_bw", stats_.bandwidth_khz);
  uint8_t sf = prefs_.getUChar("rf_sf", static_cast<uint8_t>(stats_.spreading_factor));
  uint8_t cr = prefs_.getUChar("rf_cr", static_cast<uint8_t>(stats_.coding_rate));
  prefs_.end();

  if (preset_index >= 0 && static_cast<size_t>(preset_index) < radioPresetCount()) {
    const MeshRadioPreset& preset = kRadioPresets[preset_index];
    stats_.frequency_mhz = preset.frequency_mhz;
    stats_.bandwidth_khz = preset.bandwidth_khz;
    stats_.spreading_factor = preset.spreading_factor;
    stats_.coding_rate = preset.coding_rate;
    return;
  }

  stats_.frequency_mhz = freq;
  stats_.bandwidth_khz = bw;
  stats_.spreading_factor = sf;
  stats_.coding_rate = cr;
}

void MeshService::loadPersistedNodeName() {
  if (!prefs_.begin("wavemesh", true)) {
    return;
  }

  String saved_name = prefs_.getString("node_name", "");
  prefs_.end();

  if (!saved_name.isEmpty()) {
    copyText(node_name_, sizeof(node_name_), saved_name.c_str());
  }
}

void MeshService::loadPersistedBlePin() {
  if (!prefs_.begin("wavemesh", true)) {
    return;
  }

  String saved_pin = prefs_.getString("ble_pin", board_config::kDefaultBlePin);
  prefs_.end();

  if (isValidBlePin(saved_pin.c_str())) {
    copyText(ble_pin_, sizeof(ble_pin_), saved_pin.c_str());
  } else {
    copyText(ble_pin_, sizeof(ble_pin_), board_config::kDefaultBlePin);
  }
}

void MeshService::loadPersistedBlePeer() {
  if (!prefs_.begin("wavemesh", true)) {
    return;
  }

  String saved_peer = prefs_.getString("ble_peer", "");
  prefs_.end();

  copyText(remembered_ble_address_, sizeof(remembered_ble_address_), saved_peer.c_str());
}

void MeshService::savePersistedNodeName() {
  if (!prefs_.begin("wavemesh", false)) {
    return;
  }
  prefs_.putString("node_name", node_name_);
  prefs_.end();
}

void MeshService::savePersistedBlePin() {
  if (!prefs_.begin("wavemesh", false)) {
    return;
  }
  prefs_.putString("ble_pin", ble_pin_);
  prefs_.end();
}

void MeshService::savePersistedBlePeer() {
  if (!prefs_.begin("wavemesh", false)) {
    return;
  }
  prefs_.putString("ble_peer", remembered_ble_address_);
  prefs_.end();
}

void MeshService::savePersistedRadioSettings() {
  if (!prefs_.begin("wavemesh", false)) {
    return;
  }

  prefs_.putInt("rf_preset", activeRadioPresetIndex());
  prefs_.putFloat("rf_freq", stats_.frequency_mhz);
  prefs_.putFloat("rf_bw", stats_.bandwidth_khz);
  prefs_.putUChar("rf_sf", static_cast<uint8_t>(stats_.spreading_factor));
  prefs_.putUChar("rf_cr", static_cast<uint8_t>(stats_.coding_rate));
  prefs_.end();
}

bool MeshService::ensureMessageStorageReady() {
  if (message_storage_ready_) {
    return true;
  }
  message_storage_ready_ = SPIFFS.begin(true);
  return message_storage_ready_;
}

void MeshService::loadPersistedMessages() {
  message_count_ = 0;
  if (!ensureMessageStorageReady()) {
    return;
  }

  File file = SPIFFS.open(kMessageStorePath, FILE_READ);
  if (!file) {
    return;
  }

  struct Header {
    uint32_t magic;
    uint16_t version;
    uint16_t count;
  } header {};

  if (file.read(reinterpret_cast<uint8_t*>(&header), sizeof(header)) != sizeof(header) ||
      header.magic != kMessageStoreMagic ||
      header.version != kMessageStoreVersion) {
    file.close();
    SPIFFS.remove(kMessageStorePath);
    return;
  }

  size_t count = header.count;
  if (count > kMaxMessages) {
    count = kMaxMessages;
  }

  for (size_t i = 0; i < count; ++i) {
    if (file.read(reinterpret_cast<uint8_t*>(&messages_[i]), sizeof(MeshMessage)) != sizeof(MeshMessage)) {
      message_count_ = i;
      file.close();
      savePersistedMessages();
      stats_.queued_messages = message_count_;
      return;
    }
  }

  message_count_ = count;
  stats_.queued_messages = message_count_;
  file.close();
}

void MeshService::savePersistedMessages() {
  if (!ensureMessageStorageReady()) {
    return;
  }

  File file = SPIFFS.open(kMessageStorePath, FILE_WRITE);
  if (!file) {
    return;
  }

  struct Header {
    uint32_t magic;
    uint16_t version;
    uint16_t count;
  } header {
      kMessageStoreMagic,
      kMessageStoreVersion,
      static_cast<uint16_t>(message_count_ > kMaxMessages ? kMaxMessages : message_count_),
  };

  file.write(reinterpret_cast<const uint8_t*>(&header), sizeof(header));
  for (size_t i = 0; i < message_count_; ++i) {
    file.write(reinterpret_cast<const uint8_t*>(&messages_[i]), sizeof(MeshMessage));
  }
  file.close();
}

void MeshService::clearPersistedMessages() {
  if (!ensureMessageStorageReady()) {
    return;
  }
  SPIFFS.remove(kMessageStorePath);
}

void MeshService::configureBleSecurity() {
  BLEDevice::setSecurityCallbacks(&g_security_callbacks);
  BLEDevice::setEncryptionLevel(ESP_BLE_SEC_ENCRYPT_MITM);

  BLESecurity sec;
  sec.setStaticPIN(blePinValue());
  sec.setAuthenticationMode(ESP_LE_AUTH_REQ_SC_MITM_BOND);
  sec.setCapability(ESP_IO_CAP_IN);
  sec.setKeySize(16);
  sec.setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
  sec.setRespEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
}

void MeshService::beginBle() {
  if (ble_initialized_) {
    return;
  }

  BLEDevice::init("WaveMesh Companion");
  BLEDevice::setMTU(185);
  configureBleSecurity();
  g_ble_scan = BLEDevice::getScan();
  g_ble_scan->setAdvertisedDeviceCallbacks(&g_scan_callbacks, false, true);
  g_ble_scan->setActiveScan(true);
  g_ble_scan->setInterval(160);
  g_ble_scan->setWindow(80);

  ble_initialized_ = true;
  radio_runtime_failed_ = false;
  radio_runtime_ready_ = false;
  radio_runtime_task_started_ = false;
  connected_ = false;
  scan_active_ = false;
  copyText(radio_stage_, sizeof(radio_stage_), "BLE scan");
  copyText(stats_.mode, sizeof(stats_.mode), "BLE scan");
}

void MeshService::driveBleConnection() {
  if (!ble_initialized_) {
    return;
  }

  if (connected_) {
    return;
  }

  if (auto_connect_armed_) {
    auto_connect_armed_ = false;
    for (size_t i = 0; i < ble_peer_count_; ++i) {
      if (strcmp(ble_peers_[i].address, remembered_ble_address_) == 0) {
        connectBlePeer(i);
        return;
      }
    }
  }

  const uint32_t now = millis();
  if (!scan_active_ && (last_scan_start_ms_ == 0 || now - last_scan_start_ms_ >= kScanRestartMs)) {
    if (g_ble_scan != nullptr) {
      ble_peer_count_ = 0;
      copyText(radio_stage_, sizeof(radio_stage_), "BLE scan");
      scan_active_ = true;
      last_scan_start_ms_ = now;
      g_ble_scan->clearResults();
      g_ble_scan->start(4, onBleScanComplete, false);
    }
  }
}

void MeshService::resetBleSession() {
  stats_.upstream_meshcore_present = false;
  stats_.lora_ready = false;
  boot_phase_ = BootPhase::kSendAppStart;
  contact_sync_resuming_ = false;
  contact_sync_since_ = 0;
  clearPendingCommand();
  connected_ = false;
  last_message_poll_ms_ = 0;
  ble_auth_complete_ = false;
  ble_auth_success_ = false;
  ble_rx_char_ = nullptr;
  ble_tx_char_ = nullptr;
  for (size_t i = 0; i < ble_peer_count_; ++i) {
    ble_peers_[i].connected = false;
  }
  copyText(radio_stage_, sizeof(radio_stage_), "BLE scan");
  copyText(stats_.mode, sizeof(stats_.mode), "BLE scan");
}

void MeshService::handleBleDisconnect() {
  resetBleSession();
}

void MeshService::handleBlePasskeyRequest() {
  char stage[24] {};
  snprintf(stage, sizeof(stage), "PIN %s", ble_pin_);
  copyText(radio_stage_, sizeof(radio_stage_), stage);
}

void MeshService::handleBlePasskeyNotify(uint32_t pass_key) {
  char stage[24] {};
  snprintf(stage, sizeof(stage), "Pair %06lu", static_cast<unsigned long>(pass_key % 1000000UL));
  copyText(radio_stage_, sizeof(radio_stage_), stage);
}

bool MeshService::handleBleConfirmPin(uint32_t pass_key) {
  char stage[24] {};
  snprintf(stage, sizeof(stage), "OK %06lu", static_cast<unsigned long>(pass_key % 1000000UL));
  copyText(radio_stage_, sizeof(radio_stage_), stage);
  return true;
}

bool MeshService::handleBleSecurityRequest() {
  copyText(radio_stage_, sizeof(radio_stage_), "BLE pair");
  return true;
}

void MeshService::handleBleAuthenticationComplete(bool success) {
  ble_auth_complete_ = true;
  ble_auth_success_ = success;
  copyText(radio_stage_, sizeof(radio_stage_), success ? "BLE auth ok" : "BLE auth no");
}

void MeshService::onBleNotification(const uint8_t* data, size_t len) {
  if (data == nullptr || len == 0 || len > kFrameMax) {
    return;
  }

  uint8_t next = static_cast<uint8_t>((rx_queue_head_ + 1) % kRxQueueDepth);
  if (next == rx_queue_tail_) {
    dropped_ble_frames_++;
    rx_queue_tail_ = static_cast<uint8_t>((rx_queue_tail_ + 1) % kRxQueueDepth);
  }

  memcpy(rx_queue_[rx_queue_head_].data, data, len);
  rx_queue_[rx_queue_head_].len = len;
  rx_queue_head_ = next;
}

bool MeshService::popIncomingFrame(uint8_t* out, size_t* out_len) {
  if (out == nullptr || out_len == nullptr || rx_queue_tail_ == rx_queue_head_) {
    return false;
  }

  memcpy(out, rx_queue_[rx_queue_tail_].data, rx_queue_[rx_queue_tail_].len);
  *out_len = rx_queue_[rx_queue_tail_].len;
  rx_queue_tail_ = static_cast<uint8_t>((rx_queue_tail_ + 1) % kRxQueueDepth);
  return true;
}

void MeshService::driveBootstrap() {
  const uint32_t now = millis();
  if (now - last_boot_kick_ms_ < kBootKickMs) {
    return;
  }
  last_boot_kick_ms_ = now;

  uint8_t frame[kFrameMax] {};
  size_t len = 0;

  switch (boot_phase_) {
    case BootPhase::kSendAppStart:
      memset(frame, 0, 8);
      frame[0] = kCmdAppStart;
      len = 8;
      {
        size_t app_len = strnlen(kCompanionAppName, sizeof(frame) - len);
        memcpy(&frame[len], kCompanionAppName, app_len);
        len += app_len;
      }
      beginCommand(PendingKind::kAppStart, frame, len, kBootstrapTimeoutMs);
      break;

    case BootPhase::kSendDeviceQuery:
      frame[0] = kCmdDeviceQuery;
      frame[1] = kProtocolVersion;
      beginCommand(PendingKind::kDeviceQuery, frame, 2, kBootstrapTimeoutMs);
      break;

    case BootPhase::kSendDeviceTime: {
      frame[0] = kCmdSetDeviceTime;
      uint32_t epoch = millis() / 1000;
      memcpy(&frame[1], &epoch, 4);
      beginCommand(PendingKind::kSetTime, frame, 5, kBootstrapTimeoutMs);
      break;
    }

    case BootPhase::kSendContacts:
      frame[0] = kCmdGetContacts;
      if (!contact_sync_resuming_) {
        contact_count_ = 0;
        node_count_ = 0;
        reported_contact_count_ = 0;
        received_contact_frames_ = 0;
        stored_contact_frames_ = 0;
        dropped_ble_frames_ = 0;
        contact_end_count_ = 0;
        last_response_code_ = 0;
        last_error_code_ = 0;
        last_contact_lastmod_ = 0;
        contact_sync_since_ = 0;
        last_contact_frame_len_ = 0;
        copyText(last_contact_preview_, sizeof(last_contact_preview_), "");
        beginCommand(PendingKind::kGetContacts, frame, 1, 60000);
      } else {
        memcpy(&frame[1], &contact_sync_since_, 4);
        beginCommand(PendingKind::kGetContacts, frame, 5, 60000);
      }
      break;

    case BootPhase::kSendChannels:
      if (next_channel_query_index_ >= max_channels_supported_ || next_channel_query_index_ >= kMaxChannels) {
        boot_phase_ = BootPhase::kSendBattery;
        break;
      }
      frame[0] = kCmdGetChannel;
      frame[1] = next_channel_query_index_;
      beginCommand(PendingKind::kGetChannel, frame, 2, kBootstrapTimeoutMs, next_channel_query_index_);
      break;

    case BootPhase::kSendBattery:
      frame[0] = kCmdGetBatteryAndStorage;
      beginCommand(PendingKind::kGetBattery, frame, 1, kBootstrapTimeoutMs);
      break;

    case BootPhase::kReady:
      if (drain_messages_ || last_message_poll_ms_ == 0 || millis() - last_message_poll_ms_ >= kMessagePollMs) {
        frame[0] = kCmdSyncNextMessage;
        if (beginCommand(PendingKind::kSyncMessage, frame, 1, kBootstrapTimeoutMs)) {
          last_message_poll_ms_ = millis();
        }
      }
      break;
  }
}

bool MeshService::beginCommand(PendingKind kind, const uint8_t* frame, size_t len, uint32_t timeout_ms, int aux_index) {
  if (!connected_ || kind == PendingKind::kNone || frame == nullptr || len == 0 || len > kFrameMax ||
      pending_.kind != PendingKind::kNone) {
    return false;
  }

  pending_.kind = kind;
  pending_.len = len;
  pending_.timeout_ms = timeout_ms;
  pending_.started_ms = millis();
  pending_.aux_index = aux_index;
  memcpy(pending_.buffer, frame, len);
  sendFrameRaw(frame, len);
  return true;
}

void MeshService::clearPendingCommand() {
  pending_ = PendingCommand {};
}

void MeshService::handleTimeout() {
  if (pending_.kind == PendingKind::kNone) {
    return;
  }

  if (millis() - pending_.started_ms < pending_.timeout_ms) {
    return;
  }

  switch (pending_.kind) {
    case PendingKind::kAppStart:
    case PendingKind::kDeviceQuery:
    case PendingKind::kSetTime:
    case PendingKind::kGetChannel:
    case PendingKind::kGetBattery:
      timeout_count_++;
      copyText(stats_.mode, sizeof(stats_.mode), "Radio timeout");
      boot_phase_ = BootPhase::kSendAppStart;
      clearPendingCommand();
      break;

    case PendingKind::kGetContacts:
      timeout_count_++;
      if (stored_contact_frames_ > 0 &&
          reported_contact_count_ > stored_contact_frames_ &&
          last_contact_lastmod_ > contact_sync_since_) {
        contact_sync_since_ = last_contact_lastmod_;
        contact_sync_resuming_ = true;
        boot_phase_ = BootPhase::kSendContacts;
        clearPendingCommand();
        break;
      }
      contact_sync_resuming_ = false;
      copyText(stats_.mode, sizeof(stats_.mode), "Radio timeout");
      boot_phase_ = BootPhase::kSendAppStart;
      clearPendingCommand();
      break;

    case PendingKind::kSyncMessage:
      drain_messages_ = false;
      clearPendingCommand();
      break;

    default:
      clearPendingCommand();
      break;
  }
}

void MeshService::sendFrameRaw(const uint8_t* payload, size_t len) {
  if (!connected_ || ble_rx_char_ == nullptr || payload == nullptr || len == 0 || len > kFrameMax) {
    return;
  }
  ble_rx_char_->writeValue(const_cast<uint8_t*>(payload), len, false);
}

void MeshService::handleIncomingFrame(const uint8_t* frame, size_t len) {
  if (frame == nullptr || len == 0) {
    return;
  }

  const uint8_t code = frame[0];
  last_response_code_ = code;
  switch (code) {
    case kRespSelfInfo:
      parseSelfInfo(frame, len);
      if (pending_.kind == PendingKind::kAppStart) {
        boot_phase_ = BootPhase::kSendDeviceQuery;
        clearPendingCommand();
      }
      break;

    case kRespDeviceInfo:
      parseDeviceInfo(frame, len);
      if (pending_.kind == PendingKind::kDeviceQuery) {
        boot_phase_ = BootPhase::kSendDeviceTime;
        clearPendingCommand();
      }
      break;

    case kRespContactsStart:
      if (pending_.kind == PendingKind::kGetContacts) {
        if (len >= 5) {
          reported_contact_count_ = readLe32(&frame[1]);
        }
        Serial.printf("[WaveMesh] contacts start: reported=%lu\n", static_cast<unsigned long>(reported_contact_count_));
        pending_.started_ms = millis();
        pending_.timeout_ms = 60000;
      }
      break;

    case kRespContact:
      received_contact_frames_++;
      last_contact_frame_len_ = static_cast<uint32_t>(len);
      if ((received_contact_frames_ % 25) == 1) {
        Serial.printf("[WaveMesh] contact frame #%lu len=%u\n",
                      static_cast<unsigned long>(received_contact_frames_),
                      static_cast<unsigned>(len));
      }
      parseContactFrame(frame, len);
      if (pending_.kind == PendingKind::kGetContacts) {
        pending_.started_ms = millis();
        pending_.timeout_ms = 60000;
      }
      break;

    case kRespContactsEnd:
      if (pending_.kind == PendingKind::kGetContacts) {
        contact_end_count_++;
        contact_sync_resuming_ = false;
        Serial.printf("[WaveMesh] contacts end: reported=%lu received=%lu stored=%lu\n",
                      static_cast<unsigned long>(reported_contact_count_),
                      static_cast<unsigned long>(received_contact_frames_),
                      static_cast<unsigned long>(stored_contact_frames_));
        boot_phase_ = BootPhase::kSendChannels;
        next_channel_query_index_ = 0;
        clearPendingCommand();
      }
      break;

    case kRespChannelInfo:
      parseChannelInfo(frame, len);
      if (pending_.kind == PendingKind::kGetChannel) {
        next_channel_query_index_ = static_cast<uint8_t>(pending_.aux_index + 1);
        if (next_channel_query_index_ >= max_channels_supported_ || next_channel_query_index_ >= kMaxChannels) {
          boot_phase_ = BootPhase::kSendBattery;
        }
        clearPendingCommand();
      }
      break;

    case kRespBattery:
      parseBatteryInfo(frame, len);
      if (pending_.kind == PendingKind::kGetBattery) {
        boot_phase_ = BootPhase::kReady;
        drain_messages_ = true;
        clearPendingCommand();
      }
      break;

    case kRespContactMsg:
      parseContactMessage(frame, len, false);
      if (pending_.kind == PendingKind::kSyncMessage) {
        clearPendingCommand();
        drain_messages_ = queued_radio_preset_index_ < 0;
      }
      break;

    case kRespContactMsgV3:
      parseContactMessage(frame, len, true);
      if (pending_.kind == PendingKind::kSyncMessage) {
        clearPendingCommand();
        drain_messages_ = queued_radio_preset_index_ < 0;
      }
      break;

    case kRespChannelMsg:
      parseChannelMessage(frame, len, false);
      if (pending_.kind == PendingKind::kSyncMessage) {
        clearPendingCommand();
        drain_messages_ = queued_radio_preset_index_ < 0;
      }
      break;

    case kRespChannelMsgV3:
      parseChannelMessage(frame, len, true);
      if (pending_.kind == PendingKind::kSyncMessage) {
        clearPendingCommand();
        drain_messages_ = queued_radio_preset_index_ < 0;
      }
      break;

    case kRespNoMoreMessages:
      if (pending_.kind == PendingKind::kSyncMessage) {
        drain_messages_ = false;
        clearPendingCommand();
      }
      break;

    case kRespOk:
    case kRespSent:
    case kRespError:
      if (code == kRespError && len >= 2) {
        last_error_code_ = frame[1];
      }
      if (pending_.kind == PendingKind::kSetTime) {
        boot_phase_ = BootPhase::kSendContacts;
      } else if (pending_.kind == PendingKind::kSetRadioParams) {
        if (code == kRespOk && pending_.aux_index >= 0 &&
            static_cast<size_t>(pending_.aux_index) < radioPresetCount()) {
          const MeshRadioPreset& preset = kRadioPresets[pending_.aux_index];
          stats_.frequency_mhz = preset.frequency_mhz;
          stats_.bandwidth_khz = preset.bandwidth_khz;
          stats_.spreading_factor = preset.spreading_factor;
          stats_.coding_rate = preset.coding_rate;
          savePersistedRadioSettings();
          queued_radio_preset_index_ = kCustomPresetIndex;
          copyText(stats_.mode, sizeof(stats_.mode), "Radio set");
        } else if (code == kRespError) {
          queued_radio_preset_index_ = kCustomPresetIndex;
          copyText(stats_.mode, sizeof(stats_.mode), "Radio reject");
        }
      } else if (pending_.kind == PendingKind::kSendSelfAdvert) {
        if (code == kRespOk) {
          copyText(stats_.mode, sizeof(stats_.mode), pending_.aux_index == 1 ? "Flood advert sent" : "Zerohop sent");
        } else if (code == kRespError) {
          copyText(stats_.mode, sizeof(stats_.mode), "Advert failed");
        }
      } else if (pending_.kind == PendingKind::kGetChannel) {
        next_channel_query_index_ = static_cast<uint8_t>(pending_.aux_index + 1);
        if (next_channel_query_index_ >= max_channels_supported_ || next_channel_query_index_ >= kMaxChannels) {
          boot_phase_ = BootPhase::kSendBattery;
        }
      }
      clearPendingCommand();
      break;

    case kPushMessagesWaiting:
      drain_messages_ = true;
      break;

    case kPushAdvert:
    case kPushNewAdvert:
      parseAdvertFrame(frame, len);
      break;

    default:
      break;
  }
}

void MeshService::parseSelfInfo(const uint8_t* frame, size_t len) {
  if (len < 58) {
    return;
  }

  stats_.tx_power_dbm = static_cast<int8_t>(frame[2]);
  bytesToHex(&frame[4], kPubKeySize, self_public_key_hex_, sizeof(self_public_key_hex_));
  stats_.frequency_mhz = static_cast<float>(readLe32(&frame[48])) / 1000.0f;
  stats_.bandwidth_khz = static_cast<float>(readLe32(&frame[52])) / 1000.0f;
  stats_.spreading_factor = frame[56];
  stats_.coding_rate = frame[57];
  if (len > 58) {
    copyText(node_name_, sizeof(node_name_), reinterpret_cast<const char*>(&frame[58]));
    savePersistedNodeName();
  }
  stats_.lora_ready = true;
}

void MeshService::parseDeviceInfo(const uint8_t* frame, size_t len) {
  if (len >= 80) {
    max_channels_supported_ = frame[3];
    if (max_channels_supported_ == 0 || max_channels_supported_ > kMaxChannels) {
      max_channels_supported_ = kMaxChannels;
    }
  }
}

void MeshService::parseBatteryInfo(const uint8_t* frame, size_t len) {
  (void)frame;
  (void)len;
}

void MeshService::parseContactFrame(const uint8_t* frame, size_t len) {
  constexpr size_t kContactNameOffset = 1 + 32 + 1 + 1 + 1 + 64;
  constexpr size_t kContactFrameMinLen = kContactNameOffset + 32;
  constexpr size_t kContactLastmodOffset = kContactNameOffset + 32 + 4 + 4 + 4;
  if (len < kContactFrameMinLen) {
    Serial.printf("[WaveMesh] contact drop: short len=%u\n", static_cast<unsigned>(len));
    return;
  }

  MeshContact contact {};
  bytesToHex(&frame[1], 32, contact.public_key_hex, sizeof(contact.public_key_hex));
  contact.type = frame[33];
  copyText(contact.name, sizeof(contact.name), reinterpret_cast<const char*>(&frame[kContactNameOffset]));
  copyText(contact.channel_tag, sizeof(contact.channel_tag), "");
  if (contact.name[0] == '\0') {
    char short_hex[13] {};
    bytesToHex(&frame[1], 6, short_hex, sizeof(short_hex));
    snprintf(contact.name, sizeof(contact.name), "Peer %s", short_hex);
    Serial.printf("[WaveMesh] contact fallback name=%s\n", contact.name);
  }
  if (len >= kContactLastmodOffset + 4) {
    last_contact_lastmod_ = readLe32(&frame[kContactLastmodOffset]);
  }
  snprintf(last_contact_preview_, sizeof(last_contact_preview_), "%s / %.12s", contact.name, contact.public_key_hex);
  upsertContact(contact);

  const uint8_t out_path_len = frame[35];
  char route[32] {};
  if (out_path_len == kOutPathUnknown) {
    copyText(route, sizeof(route), "path unknown");
  } else {
    snprintf(route, sizeof(route), "hops %u", static_cast<unsigned>(out_path_len));
  }
  upsertNode(contact.name, route, stats_.last_rssi, stats_.last_snr);
}

void MeshService::parseChannelInfo(const uint8_t* frame, size_t len) {
  if (len < 50) {
    return;
  }

  const uint8_t idx = frame[1];
  if (idx >= kMaxChannels) {
    return;
  }

  char name[32] {};
  copyText(name, sizeof(name), reinterpret_cast<const char*>(&frame[2]));
  if (name[0] == '\0') {
    return;
  }

  copyText(channels_[idx].name, sizeof(channels_[idx].name), name);
  bytesToHex(&frame[34], 16, channels_[idx].secret_hex, sizeof(channels_[idx].secret_hex));
  if (idx >= channel_count_) {
    channel_count_ = idx + 1;
  }
  ensurePublicChannel();
}

void MeshService::parseContactMessage(const uint8_t* frame, size_t len, bool has_snr) {
  size_t offset = has_snr ? 4 : 1;
  if (len < offset + 6 + 2 + 4) {
    return;
  }

  int8_t snr = 0;
  if (has_snr) {
    snr = static_cast<int8_t>(frame[1]) / 4;
  }
  stats_.last_snr = snr;

  const MeshContact* contact = findContactByPrefix(&frame[offset], 6);
  char fallback_name[32] {};
  if (contact == nullptr) {
    char short_hex[13] {};
    bytesToHex(&frame[offset], 6, short_hex, sizeof(short_hex));
    snprintf(fallback_name, sizeof(fallback_name), "DM %s", short_hex);
  }
  offset += 6;
  const uint8_t path_len = frame[offset++];
  const uint8_t txt_type = frame[offset++];
  uint32_t stamp = readLe32(&frame[offset]);
  offset += 4;
  if (txt_type == 2 && len >= offset + 4) {
    offset += 4;
  }
  if (offset > len) {
    return;
  }

  char text[161] {};
  size_t text_len = len > offset ? (len - offset) : 0;
  if (text_len >= sizeof(text)) {
    text_len = sizeof(text) - 1;
  }
  if (text_len > 0) {
    memcpy(text, &frame[offset], text_len);
  }
  text[text_len] = '\0';
  const char* from = (contact != nullptr) ? contact->name : fallback_name;
  appendMessage(from, node_name_, text, false, stamp);

  char route[32] {};
  if (path_len == kOutPathUnknown) {
    copyText(route, sizeof(route), "dm flood");
  } else {
    snprintf(route, sizeof(route), "dm hops %u", static_cast<unsigned>(path_len));
  }
  upsertNode(from, route, stats_.last_rssi, snr);
}

void MeshService::parseChannelMessage(const uint8_t* frame, size_t len, bool has_snr) {
  size_t offset = has_snr ? 4 : 1;
  if (len < offset + 3 + 4) {
    return;
  }

  int8_t snr = 0;
  if (has_snr) {
    snr = static_cast<int8_t>(frame[1]) / 4;
  }
  stats_.last_snr = snr;

  const uint8_t channel_idx = frame[offset++];
  const uint8_t path_len = frame[offset++];
  (void)path_len;
  const uint8_t txt_type = frame[offset++];
  (void)txt_type;
  uint32_t stamp = readLe32(&frame[offset]);
  offset += 4;
  if (offset > len) {
    return;
  }

  char text[161] {};
  size_t text_len = len > offset ? (len - offset) : 0;
  if (text_len >= sizeof(text)) {
    text_len = sizeof(text) - 1;
  }
  if (text_len > 0) {
    memcpy(text, &frame[offset], text_len);
  }
  text[text_len] = '\0';
  const char* to = "#Unknown";
  if (channel_idx < channel_count_ && channels_[channel_idx].name[0] != '\0') {
    to = channels_[channel_idx].name;
  } else {
    size_t fallback = firstUsableChannelIndex();
    if (isChannelSlotUsable(fallback) && strcmp(channels_[fallback].name, "#Public") == 0) {
      to = channels_[fallback].name;
    }
  }
  appendMessage("Mesh", to, text, false, stamp);
  upsertNode(to, "channel traffic", stats_.last_rssi, snr);
}

void MeshService::parseAdvertFrame(const uint8_t* frame, size_t len) {
  parseContactFrame(frame, len);
}

void MeshService::ensurePublicChannel() {
  bool has_real_public = false;
  for (size_t i = 0; i < channel_count_; ++i) {
    if (channels_[i].name[0] == '\0') {
      continue;
    }
    if (strcmp(channels_[i].name, "#Public") == 0) {
      if (i == 0 && isSyntheticPublicChannel(i) && has_real_public) {
        memset(&channels_[i], 0, sizeof(channels_[i]));
        continue;
      }
      if (!isSyntheticPublicChannel(i)) {
        has_real_public = true;
      }
    }
  }

  if (has_real_public && isSyntheticPublicChannel(0)) {
    memset(&channels_[0], 0, sizeof(channels_[0]));
  }

  if (!has_real_public && channel_count_ == 0) {
    copyText(channels_[0].name, sizeof(channels_[0].name), "#Public");
    memset(channels_[0].secret_hex, '0', 32);
    channels_[0].secret_hex[32] = '\0';
    channel_count_ = 1;
  }

  while (channel_count_ > 0 && channels_[channel_count_ - 1].name[0] == '\0') {
    --channel_count_;
  }

  if (!isChannelSlotUsable(active_channel_index_)) {
    active_channel_index_ = firstUsableChannelIndex();
  }
  if (active_target_is_channel_ && active_channel_index_ < channel_count_ && isChannelSlotUsable(active_channel_index_)) {
    copyText(destination_, sizeof(destination_), channels_[active_channel_index_].name);
  }
}

bool MeshService::isChannelSlotUsable(size_t index) const {
  return index < channel_count_ && channels_[index].name[0] != '\0';
}

bool MeshService::isSyntheticPublicChannel(size_t index) const {
  return index < kMaxChannels &&
         strcmp(channels_[index].name, "#Public") == 0 &&
         strcmp(channels_[index].secret_hex, "00000000000000000000000000000000") == 0;
}

size_t MeshService::firstUsableChannelIndex() const {
  for (size_t i = 0; i < channel_count_; ++i) {
    if (isChannelSlotUsable(i)) {
      return i;
    }
  }
  return 0;
}

void MeshService::upsertBlePeer(const char* name, const char* address, int16_t rssi, uint8_t address_type, bool connected) {
  if (address == nullptr || address[0] == '\0') {
    return;
  }

  for (size_t i = 0; i < ble_peer_count_; ++i) {
    if (strcmp(ble_peers_[i].address, address) == 0) {
      copyText(ble_peers_[i].name, sizeof(ble_peers_[i].name), name);
      ble_peers_[i].rssi = rssi;
      ble_peers_[i].address_type = address_type;
      ble_peers_[i].connected = connected;
      return;
    }
  }

  if (ble_peer_count_ >= kMaxBlePeers) {
    for (size_t i = 1; i < kMaxBlePeers; ++i) {
      ble_peers_[i - 1] = ble_peers_[i];
    }
    ble_peer_count_ = kMaxBlePeers - 1;
  }

  copyText(ble_peers_[ble_peer_count_].name, sizeof(ble_peers_[ble_peer_count_].name), name);
  copyText(ble_peers_[ble_peer_count_].address, sizeof(ble_peers_[ble_peer_count_].address), address);
  ble_peers_[ble_peer_count_].rssi = rssi;
  ble_peers_[ble_peer_count_].address_type = address_type;
  ble_peers_[ble_peer_count_].connected = connected;
  ++ble_peer_count_;
}

void MeshService::upsertContact(const MeshContact& contact) {
  for (size_t i = 0; i < contact_count_; ++i) {
    if (strcmp(contacts_[i].public_key_hex, contact.public_key_hex) == 0) {
      contacts_[i] = contact;
      stored_contact_frames_ = static_cast<uint32_t>(contact_count_);
      return;
    }
  }

  if (contact_count_ >= kMaxContacts) {
    for (size_t i = 1; i < kMaxContacts; ++i) {
      contacts_[i - 1] = contacts_[i];
    }
    contact_count_ = kMaxContacts - 1;
  }
  contacts_[contact_count_++] = contact;
  stored_contact_frames_ = static_cast<uint32_t>(contact_count_);
  if ((stored_contact_frames_ % 25) == 1) {
    Serial.printf("[WaveMesh] stored contact #%lu name=%s\n",
                  static_cast<unsigned long>(stored_contact_frames_),
                  contact.name);
  }
}

void MeshService::upsertNode(const char* name, const char* route, int16_t rssi, int8_t snr) {
  if (name == nullptr || name[0] == '\0') {
    return;
  }

  for (size_t i = 0; i < node_count_; ++i) {
    if (strcmp(nodes_[i].name, name) == 0) {
      copyText(nodes_[i].route, sizeof(nodes_[i].route), route);
      nodes_[i].rssi = rssi;
      nodes_[i].snr = snr;
      nodes_[i].last_seen = millis() / 1000;
      return;
    }
  }

  if (node_count_ >= kMaxNodes) {
    for (size_t i = 1; i < kMaxNodes; ++i) {
      nodes_[i - 1] = nodes_[i];
    }
    node_count_ = kMaxNodes - 1;
  }

  copyText(nodes_[node_count_].name, sizeof(nodes_[node_count_].name), name);
  copyText(nodes_[node_count_].route, sizeof(nodes_[node_count_].route), route);
  nodes_[node_count_].rssi = rssi;
  nodes_[node_count_].snr = snr;
  nodes_[node_count_].last_seen = millis() / 1000;
  ++node_count_;
}

const MeshContact* MeshService::findContactByPrefix(const uint8_t* prefix, size_t prefix_len) const {
  if (prefix == nullptr || prefix_len == 0 || prefix_len > 32) {
    return nullptr;
  }

  char prefix_hex[65] {};
  bytesToHex(prefix, prefix_len, prefix_hex, sizeof(prefix_hex));
  for (size_t i = 0; i < contact_count_; ++i) {
    if (strncmp(contacts_[i].public_key_hex, prefix_hex, prefix_len * 2) == 0) {
      return &contacts_[i];
    }
  }
  return nullptr;
}

int MeshService::nextFreeChannelIndex() const {
  for (size_t i = 1; i < kMaxChannels; ++i) {
    if (i >= channel_count_ || channels_[i].name[0] == '\0') {
      return static_cast<int>(i);
    }
  }
  return -1;
}

void MeshService::appendMessage(const char* from, const char* to, const char* body, bool outgoing, uint32_t stamp) {
  for (size_t i = 0; i < message_count_; ++i) {
    const MeshMessage& existing = messages_[i];
    if (existing.outgoing == outgoing &&
        existing.stamp == stamp &&
        strcmp(existing.from, from) == 0 &&
        strcmp(existing.to, to) == 0 &&
        strcmp(existing.body, body) == 0) {
      return;
    }
  }

  if (message_count_ >= kMaxMessages) {
    for (size_t i = 1; i < kMaxMessages; ++i) {
      messages_[i - 1] = messages_[i];
    }
    message_count_ = kMaxMessages - 1;
  }

  MeshMessage& message = messages_[message_count_++];
  copyText(message.from, sizeof(message.from), from);
  copyText(message.to, sizeof(message.to), to);
  copyText(message.body, sizeof(message.body), body);
  message.outgoing = outgoing;
  message.stamp = stamp;
  savePersistedMessages();
}

void MeshService::updateStatsSummary() {
  stats_.seen_nodes = node_count_;
  stats_.queued_messages = message_count_;
  if (radio_runtime_task_started_ && !radio_runtime_ready_ && !radio_runtime_failed_) {
    copyText(radio_stage_, sizeof(radio_stage_), radio_last_stage());
  }

  auto set_boot_mode = [this]() {
    switch (boot_phase_) {
      case BootPhase::kSendAppStart:
        copyText(stats_.mode, sizeof(stats_.mode), "BLE app");
        break;
      case BootPhase::kSendDeviceQuery:
        copyText(stats_.mode, sizeof(stats_.mode), "BLE query");
        break;
      case BootPhase::kSendDeviceTime:
        copyText(stats_.mode, sizeof(stats_.mode), "BLE time");
        break;
      case BootPhase::kSendContacts:
        copyText(stats_.mode, sizeof(stats_.mode), "BLE contacts");
        break;
      case BootPhase::kSendChannels:
        copyText(stats_.mode, sizeof(stats_.mode), "BLE chans");
        break;
      case BootPhase::kSendBattery:
        copyText(stats_.mode, sizeof(stats_.mode), "BLE batt");
        break;
      case BootPhase::kReady:
        copyText(stats_.mode, sizeof(stats_.mode), "BLE linked");
        break;
    }
  };

  if (radio_runtime_failed_) {
    copyText(stats_.mode, sizeof(stats_.mode), radio_stage_);
  } else if (!connected_) {
    copyText(stats_.mode, sizeof(stats_.mode), radio_stage_);
  } else if (!ble_auth_complete_) {
    copyText(stats_.mode, sizeof(stats_.mode), "BLE pairing");
  } else if (pending_.kind == PendingKind::kSetRadioParams) {
    copyText(stats_.mode, sizeof(stats_.mode), "Radio apply");
  } else if (queued_radio_preset_index_ >= 0) {
    copyText(stats_.mode, sizeof(stats_.mode), "Radio wait");
  } else if (boot_phase_ != BootPhase::kReady) {
    set_boot_mode();
  } else if (pending_.kind == PendingKind::kSyncMessage) {
    copyText(stats_.mode, sizeof(stats_.mode), "Pull msgs");
  } else if (stats_.lora_ready) {
    copyText(stats_.mode, sizeof(stats_.mode), "MeshCore linked");
  } else {
    copyText(stats_.mode, sizeof(stats_.mode), "BLE linked");
  }
}
