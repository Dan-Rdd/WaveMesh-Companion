#pragma once

namespace board_config {

constexpr int kTouchResetExio = 1;
constexpr int kBacklightExio = 2;
constexpr int kLcdResetExio = 3;
constexpr int kSdCsExio = 4;
constexpr int kUsbSelectExio = 5;

constexpr int kI2cPort = 0;
constexpr int kI2cSda = 8;
constexpr int kI2cScl = 9;

constexpr float kLoraFrequencyMhz = 915.0f;
constexpr float kLoraBandwidthKhz = 250.0f;
constexpr int kLoraSpreadingFactor = 10;
constexpr int kLoraCodingRate = 5;
constexpr int kLoraSyncWord = 0x12;
constexpr int kLoraTxPowerDbm = 20;
constexpr int kLoraPreambleLength = 8;

// Default RFM95W wiring assumptions.
// These are intentionally centralized because users often re-route CS/RST/DIO0
// to whatever free header pins are easiest on this board.
constexpr int kLoraSck = 12;
constexpr int kLoraMiso = 13;
constexpr int kLoraMosi = 11;
constexpr int kLoraCs = 15;
constexpr int kLoraReset = 16;
constexpr int kLoraDio0 = 6;

constexpr char kDefaultNodeName[] = "WaveMesh";
constexpr char kDefaultDestination[] = "broadcast";
constexpr char kDefaultBlePin[] = "123456";

}  // namespace board_config
