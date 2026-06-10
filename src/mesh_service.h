#pragma once

#include <Arduino.h>
#include <Preferences.h>

class BLEClient;
class BLEAdvertisedDevice;
class BLERemoteCharacteristic;

struct MeshMessage {
  char from[32];
  char to[32];
  char body[161];
  bool outgoing;
  uint32_t stamp;
};

struct MeshNode {
  char name[32];
  char route[32];
  int16_t rssi;
  int8_t snr;
  uint32_t last_seen;
};

struct MeshChannel {
  char name[32];
  char secret_hex[33];
};

struct MeshContact {
  char name[32];
  char public_key_hex[65];
  uint8_t type;
  char channel_tag[32];
};

struct MeshStats {
  bool panel_ready;
  bool lora_ready;
  bool upstream_meshcore_present;
  float frequency_mhz;
  float bandwidth_khz;
  int spreading_factor;
  int coding_rate;
  int tx_power_dbm;
  uint32_t sent_packets;
  uint32_t seen_nodes;
  uint32_t queued_messages;
  int16_t last_rssi;
  int8_t last_snr;
  char mode[24];
};

struct MeshRadioPreset {
  char tag[20];
  char title[40];
  char description[80];
  float frequency_mhz;
  float bandwidth_khz;
  uint8_t spreading_factor;
  uint8_t coding_rate;
};

struct MeshBlePeer {
  char name[32];
  char address[24];
  int16_t rssi;
  uint8_t address_type;
  bool connected;
};

class MeshService {
 public:
  MeshService();

  void begin(bool demo_mode = false);
  void loop();

  void setPanelReady(bool ready);
  void setNodeName(const char* value);
  void setDestination(const char* value);
  bool setActiveChannel(size_t index);
  bool createChannel(const char* name, const char* psk_base64);
  bool deleteChannel(size_t index);
  bool canDeleteChannel(size_t index) const;
  bool setActiveContact(size_t index);
  bool createContact(const char* name, const char* public_key_hex, uint8_t type, const char* channel_tag = nullptr);

  const char* nodeName();
  const char* destination();
  const char* activeChannelName() const;
  size_t activeChannelIndex() const;
  const char* activeContactName() const;
  size_t activeContactIndex() const;
  bool activeTargetIsChannel() const;
  const char* activeTargetName() const;
  const char* blePin() const;
  uint32_t blePinValue() const;

  bool sendMessage(const char* body);
  bool exportChannelPayload(size_t index, char* out, size_t out_size) const;
  bool exportContactPayload(size_t index, char* out, size_t out_size) const;
  bool applyRadioPreset(size_t index);
  bool sendSelfAdvert(bool flood);
  bool setBlePin(const char* value);
  bool clearActiveConversationHistory();

  const MeshStats& stats() const;
  size_t messageCount() const;
  size_t nodeCount() const;
  size_t channelCount() const;
  size_t contactCount() const;
  uint32_t reportedContactCount() const;
  uint32_t receivedContactFrameCount() const;
  uint32_t storedContactFrameCount() const;
  uint32_t droppedBleFrameCount() const;
  uint32_t contactEndCount() const;
  uint32_t timeoutCount() const;
  uint8_t lastResponseCode() const;
  uint8_t lastErrorCode() const;
  uint32_t lastContactLastmod() const;
  uint32_t lastContactFrameLen() const;
  const char* lastContactPreview() const;
  size_t radioPresetCount() const;
  const MeshRadioPreset& radioPresetAt(size_t index) const;
  int activeRadioPresetIndex() const;
  const MeshMessage& messageAt(size_t index) const;
  const MeshNode& nodeAt(size_t index) const;
  const MeshChannel& channelAt(size_t index) const;
  const MeshContact& contactAt(size_t index) const;
  size_t blePeerCount() const;
  const MeshBlePeer& blePeerAt(size_t index) const;
  bool connectBlePeer(size_t index);
  void markRadioRuntimeFailed();
  void markRadioRuntimeReady();
  void setRadioStage(const char* value);
  void handleScanComplete();

  // BLE callback entry points used by the local client transport.
  void handleBleDisconnect();
  void onBleNotification(const uint8_t* data, size_t len);
  void upsertBlePeer(const char* name, const char* address, int16_t rssi, uint8_t address_type, bool connected);
  void handleBlePasskeyRequest();
  void handleBlePasskeyNotify(uint32_t pass_key);
  bool handleBleConfirmPin(uint32_t pass_key);
  bool handleBleSecurityRequest();
  void handleBleAuthenticationComplete(bool success);

 private:
  static constexpr size_t kMaxMessages = 32;
  static constexpr size_t kMaxNodes = 256;
  static constexpr size_t kMaxChannels = 8;
  static constexpr size_t kMaxContacts = 256;
  static constexpr size_t kMaxBlePeers = 12;
  static constexpr size_t kFrameMax = 172;
  static constexpr size_t kRxQueueDepth = 32;
  static constexpr uint8_t kPubKeySize = 32;
  static constexpr uint8_t kOutPathUnknown = 0xFF;
  static constexpr int kCustomPresetIndex = -1;

  enum class BootPhase : uint8_t {
    kSendAppStart,
    kSendDeviceQuery,
    kSendDeviceTime,
    kSendContacts,
    kSendChannels,
    kSendBattery,
    kReady,
  };

    enum class PendingKind : uint8_t {
      kNone,
      kAppStart,
      kDeviceQuery,
      kSetTime,
      kGetContacts,
      kGetChannel,
      kGetBattery,
      kSyncMessage,
    kSendContactMessage,
    kSendChannelMessage,
    kSetName,
      kSetChannel,
      kAddContact,
      kSetRadioParams,
      kSendSelfAdvert,
    };

  struct PendingCommand {
    PendingKind kind = PendingKind::kNone;
    uint8_t buffer[kFrameMax] {};
    size_t len = 0;
    uint32_t started_ms = 0;
    uint32_t timeout_ms = 0;
    int aux_index = -1;
  };

  struct QueuedFrame {
    uint8_t data[kFrameMax] {};
    size_t len = 0;
  };

  void copyText(char* dest, size_t dest_size, const char* src);
  bool normalizeSecret(const char* input, char* out_hex, size_t out_size) const;
  bool generateRandomSecret(char* out_hex, size_t out_size) const;
  bool decodeBase6416(const char* input, uint8_t* out, size_t out_len) const;
  bool decodeHex16(const char* input, uint8_t* out, size_t out_len) const;
  bool isHexString(const char* input, size_t exact_len) const;
  bool urlEncode(const char* input, char* out, size_t out_size) const;
  bool hexToBytes(const char* input, uint8_t* out, size_t out_len) const;
  void bytesToHex(const uint8_t* input, size_t len, char* out, size_t out_size) const;
  uint32_t packFrequencyKhz1000(float mhz) const;
  void loadPersistedNodeName();
  void savePersistedNodeName();
  void loadPersistedRadioSettings();
  void savePersistedRadioSettings();
  void loadPersistedBlePin();
  void savePersistedBlePin();
  void loadPersistedBlePeer();
  void savePersistedBlePeer();
  bool ensureMessageStorageReady();
  void loadPersistedMessages();
  void savePersistedMessages();
  void clearPersistedMessages();
  bool isValidBlePin(const char* value) const;
  void configureBleSecurity();

  void beginBle();
  void driveBleConnection();
  void resetBleSession();
  bool popIncomingFrame(uint8_t* out, size_t* out_len);
  void driveBootstrap();
  bool beginCommand(PendingKind kind, const uint8_t* frame, size_t len, uint32_t timeout_ms, int aux_index = -1);
  void clearPendingCommand();
  void handleTimeout();
  void sendFrameRaw(const uint8_t* payload, size_t len);
  void handleIncomingFrame(const uint8_t* frame, size_t len);

  void parseSelfInfo(const uint8_t* frame, size_t len);
  void parseDeviceInfo(const uint8_t* frame, size_t len);
  void parseBatteryInfo(const uint8_t* frame, size_t len);
    void parseContactFrame(const uint8_t* frame, size_t len);
    void parseChannelInfo(const uint8_t* frame, size_t len);
    void parseContactMessage(const uint8_t* frame, size_t len, bool has_snr);
    void parseChannelMessage(const uint8_t* frame, size_t len, bool has_snr);
    void parseAdvertFrame(const uint8_t* frame, size_t len);

    void ensurePublicChannel();
  bool isChannelSlotUsable(size_t index) const;
  bool isSyntheticPublicChannel(size_t index) const;
  size_t firstUsableChannelIndex() const;
  void upsertContact(const MeshContact& contact);
  void upsertNode(const char* name, const char* route, int16_t rssi, int8_t snr);
  const MeshContact* findContactByPrefix(const uint8_t* prefix, size_t prefix_len) const;
  int nextFreeChannelIndex() const;
  void appendMessage(const char* from, const char* to, const char* body, bool outgoing, uint32_t stamp);
  void updateStatsSummary();

  bool demo_mode_ = false;
  bool started_ = false;
  bool ble_initialized_ = false;
  bool connected_ = false;
  bool scan_active_ = false;
  bool drain_messages_ = false;
  char node_name_[32] {};
  char destination_[32] {};
  char ble_pin_[7] {};
  char self_public_key_hex_[65] {};
  MeshStats stats_ {};
  MeshMessage messages_[kMaxMessages] {};
  MeshNode nodes_[kMaxNodes] {};
  MeshChannel channels_[kMaxChannels] {};
  MeshContact contacts_[kMaxContacts] {};
  MeshBlePeer ble_peers_[kMaxBlePeers] {};
  size_t message_count_ = 0;
  size_t node_count_ = 0;
  size_t channel_count_ = 0;
    size_t contact_count_ = 0;
    uint32_t reported_contact_count_ = 0;
  uint32_t received_contact_frames_ = 0;
  uint32_t stored_contact_frames_ = 0;
  uint32_t dropped_ble_frames_ = 0;
  uint32_t contact_end_count_ = 0;
  uint32_t timeout_count_ = 0;
  uint8_t last_response_code_ = 0;
  uint8_t last_error_code_ = 0;
  uint32_t last_contact_lastmod_ = 0;
  uint32_t contact_sync_since_ = 0;
  bool contact_sync_resuming_ = false;
  uint32_t last_contact_frame_len_ = 0;
  char last_contact_preview_[40] {};
  size_t ble_peer_count_ = 0;
  size_t active_channel_index_ = 0;
  size_t active_contact_index_ = 0;
  bool active_target_is_channel_ = true;
  bool radio_runtime_task_started_ = false;
  bool radio_runtime_ready_ = false;
  bool radio_runtime_failed_ = false;
  bool ble_auth_complete_ = false;
  bool ble_auth_success_ = false;
  bool auto_connect_armed_ = false;
  char radio_stage_[24] = "Radio idle";
  char remembered_ble_address_[24] {};
  Preferences prefs_ {};
  bool message_storage_ready_ = false;
  BLEClient* ble_client_ = nullptr;
  BLEAdvertisedDevice* pending_device_ = nullptr;
  BLERemoteCharacteristic* ble_rx_char_ = nullptr;
  BLERemoteCharacteristic* ble_tx_char_ = nullptr;
  PendingCommand pending_ {};
  BootPhase boot_phase_ = BootPhase::kSendAppStart;
  QueuedFrame rx_queue_[kRxQueueDepth] {};
  volatile uint8_t rx_queue_head_ = 0;
  volatile uint8_t rx_queue_tail_ = 0;
  uint32_t last_rx_ms_ = 0;
  uint32_t last_boot_kick_ms_ = 0;
  uint32_t last_scan_start_ms_ = 0;
  uint32_t last_message_poll_ms_ = 0;
  uint8_t max_channels_supported_ = kMaxChannels;
  uint8_t next_channel_query_index_ = 0;
  int queued_radio_preset_index_ = kCustomPresetIndex;
};
