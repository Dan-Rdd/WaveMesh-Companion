#include <Arduino.h>
#include <SPI.h>
#include <cstdio>

#include "target.h"

Waveshare43Board board;

static SPIClass spi;
RADIO_CLASS radio = new Module(P_LORA_NSS, P_LORA_DIO_0, P_LORA_RESET, P_LORA_DIO_1, spi);
WRAPPER_CLASS radio_driver(radio, board);

namespace {

char g_radio_stage[24] = "Radio idle";

void setRadioStage(const char* value) {
  snprintf(g_radio_stage, sizeof(g_radio_stage), "%s", value ? value : "Radio");
}

uint8_t readRegister(uint8_t reg) {
  digitalWrite(P_LORA_NSS, HIGH);
  delayMicroseconds(5);
  digitalWrite(P_LORA_NSS, LOW);
  spi.transfer(reg & 0x7F);
  uint8_t value = spi.transfer(0x00);
  digitalWrite(P_LORA_NSS, HIGH);
  delayMicroseconds(5);
  return value;
}

bool probeVersion(uint8_t* out_version) {
  uint8_t version = 0x00;
  for (int attempt = 0; attempt < 5; ++attempt) {
    version = readRegister(0x42);
    Serial.printf("[WaveMesh] radio probe: version attempt %d -> 0x%02X\n", attempt + 1, version);
    if (version == 0x12 || version == 0x11) {
      if (out_version != nullptr) {
        *out_version = version;
      }
      return true;
    }
    delay(10);
  }
  if (out_version != nullptr) {
    *out_version = version;
  }
  return false;
}

int sampleMiso() {
  pinMode(P_LORA_MISO, INPUT);
  return digitalRead(P_LORA_MISO) == HIGH ? 1 : 0;
}

}  // namespace

ESP32RTCClock fallback_clock;
AutoDiscoverRTCClock rtc_clock(fallback_clock);
SensorManager sensors;

bool radio_init() {
  setRadioStage("Board begin");
  board.begin();
  setRadioStage("RTC begin");
  fallback_clock.begin();
  setRadioStage("RTC skip");
  setRadioStage("SPI begin");
  spi.begin(P_LORA_SCLK, P_LORA_MISO, P_LORA_MOSI);
  pinMode(P_LORA_NSS, OUTPUT);
  digitalWrite(P_LORA_NSS, HIGH);

  int miso_idle = sampleMiso();
  int miso_reset_low = miso_idle;
  int miso_reset_high = miso_idle;
  int miso_cs_low = miso_idle;

#if P_LORA_RESET >= 0
  setRadioStage("Reset pulse");
  pinMode(P_LORA_RESET, OUTPUT);
  digitalWrite(P_LORA_RESET, LOW);
  delay(2);
  miso_reset_low = sampleMiso();
  digitalWrite(P_LORA_RESET, HIGH);
  delay(2);
  miso_reset_high = sampleMiso();
  delay(10);
#endif

  digitalWrite(P_LORA_NSS, LOW);
  delayMicroseconds(10);
  miso_cs_low = sampleMiso();
  digitalWrite(P_LORA_NSS, HIGH);

  setRadioStage("Probe reg");
  uint8_t version = 0x00;
  if (!probeVersion(&version)) {
    snprintf(g_radio_stage, sizeof(g_radio_stage), "V%02X I%dL%dH%dC%d", version, miso_idle, miso_reset_low,
             miso_reset_high, miso_cs_low);
    return false;
  }

  snprintf(g_radio_stage, sizeof(g_radio_stage), "V%02X I%dL%dH%dC%d", version, miso_idle, miso_reset_low,
           miso_reset_high, miso_cs_low);
  delay(50);
  setRadioStage("Radio begin");
  bool ok = radio.std_init(&spi);
  if (!ok) {
    setRadioStage("Begin fail");
    return false;
  }
  setRadioStage("Radio ready");
  return true;
}

uint32_t radio_get_rng_seed() {
  return radio.random(0x7FFFFFFF);
}

void radio_set_params(float freq, float bw, uint8_t sf, uint8_t cr) {
  radio.setFrequency(freq);
  radio.setSpreadingFactor(sf);
  radio.setBandwidth(bw);
  radio.setCodingRate(cr);
}

void radio_set_tx_power(int8_t dbm) {
  radio.setOutputPower(dbm);
}

mesh::LocalIdentity radio_new_identity() {
  RadioNoiseListener rng(radio);
  return mesh::LocalIdentity(&rng);
}

const char* radio_last_stage() {
  return g_radio_stage;
}
