#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <nvs.h>

// Read-only Tesla Model 3/Y BMS decoder.
//
// Frames are observed on all three physical TWAI controllers. On a Model 3/Y
// the BMS frames are present on Vehicle CAN and are also forwarded by the
// gateway to the diagnostic/Party bus; Chassis CAN must not be used as the
// primary source. Keeping the decoder on all three routes means the UI can
// report which connector actually carries the frames instead of forcing the
// user to guess before wiring.
//
// Sources (community DBC, verified against joshwardell/model3dbc):
//   0x132 BMS_hvBusStatus   pack voltage / current / time-to-full
//   0x292 BMS_socStatus     min / UI / max / average SOC
//   0x332 BMS_bmbMinMax     mux0 thermistor temps, mux1 cell min/max
//   0x33A UI_rangeSOC       range, rated consumption, actual/usable SOC
//   0x312 BMS_thermalStatus pack min/max temperature
//   0x212 BMS_status        quick minimum pack temperature
//   0x352 BMS_energyStatus  full/remaining energy (mux0)
//
// All values are little-endian, standard 11-bit data frames. No TX is
// performed here.

struct BmsValueState {
  bool seen;
  uint32_t lastMs;
  uint32_t frames;
  uint8_t busMask;
  uint8_t lastBus;
  uint32_t busFrames[3];

  uint32_t last132Ms;
  uint32_t last292Ms;
  uint32_t last332Ms;
  uint32_t last33AMs;
  uint32_t last312Ms;
  uint32_t last212Ms;
  uint32_t last352Ms;

  float packV;
  float packA;
  float powerKw;
  float timeToFullH;

  float socUI;
  float socMin;
  float socMax;
  float socAvg;

  float rangeKm;
  float idealRangeKm;
  float whKm;
  uint8_t actualSoc;
  uint8_t usableSoc;

  float cellVMax;
  float cellVMin;
  uint8_t cellMaxIdx;
  uint8_t cellMinIdx;

  float packTMax;
  float packTMin;
  float thermistorTMax;
  float thermistorTMin;
  float minPackT;

  float fullPackKwh;
  float remainingKwh;
  float initialFullPackKwh;

  bool fullPackValid;
  bool initialFullPackValid;

  bool has132;
  bool has292;
  bool has332;
  bool has33A;
  bool has312;
  bool has212;
  bool has352;
};

static BmsValueState bmsValueState = {};
static portMUX_TYPE bmsValueMux = portMUX_INITIALIZER_UNLOCKED;

// Manual initial full-pack capacity. The 0x292 initial-capacity field can be
// unusable on some packs, so the UI can persist a user-entered value and the
// SOH calculation uses it instead of the raw BMS value.
static volatile float bmsInitialCapacityManualKwh = 0.0f;

static inline bool bmsInitialCapacityValueValid(float kwh) {
  return kwh == kwh && kwh >= 1.0f && kwh <= 200.0f;
}

static float bmsInitialCapacityManualSnapshot() {
  portENTER_CRITICAL(&bmsValueMux);
  const float kwh = bmsInitialCapacityManualKwh;
  portEXIT_CRITICAL(&bmsValueMux);
  return kwh;
}

static void bmsInitialCapacitySetManual(float kwh) {
  portENTER_CRITICAL(&bmsValueMux);
  bmsInitialCapacityManualKwh = bmsInitialCapacityValueValid(kwh) ? kwh : 0.0f;
  portEXIT_CRITICAL(&bmsValueMux);
}

static bool bmsInitialCapacityLoad() {
  Preferences prefs;
  if (!prefs.begin("bms", true)) return false;
  const float kwh = prefs.getFloat("initKwh", 0.0f);
  prefs.end();
  bmsInitialCapacitySetManual(kwh);
  return true;
}

// kwh == 0 clears the override. Returns false if NVS did not commit.
static bool bmsInitialCapacitySave(float kwh) {
  if (kwh != 0.0f && !bmsInitialCapacityValueValid(kwh)) return false;
  bool ok;
  if (kwh == 0.0f) {
    nvs_handle_t handle;
    if (nvs_open("bms", NVS_READWRITE, &handle) != ESP_OK) return false;
    const esp_err_t result = nvs_erase_key(handle, "initKwh");
    ok = (result == ESP_OK || result == ESP_ERR_NVS_NOT_FOUND) &&
         nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
  } else {
    Preferences prefs;
    if (!prefs.begin("bms", false)) return false;
    ok = prefs.putFloat("initKwh", kwh) == sizeof(float);
  }
  if (ok) bmsInitialCapacitySetManual(kwh);
  return ok;
}

static inline uint32_t bmsReadBitsLE(const uint8_t *data, int startBit, int len) {
  uint32_t value = 0;
  for (int i = 0; i < len; ++i) {
    const int bit = startBit + i;
    const int byteIndex = bit >> 3;
    if (byteIndex >= 8) break;
    if ((data[byteIndex] >> (bit & 7)) & 1U) value |= (1UL << i);
  }
  return value;
}

static inline bool bmsIdSupported(uint16_t id) {
  return id == 0x132 || id == 0x292 || id == 0x332 || id == 0x33A ||
         id == 0x312 || id == 0x212 || id == 0x352;
}

static void bmsResetValues() {
  portENTER_CRITICAL(&bmsValueMux);
  bmsValueState = {};
  portEXIT_CRITICAL(&bmsValueMux);
}

// Called from the three CAN receive tasks with an untrusted standard frame.
// The frame is decoded only when its DLC is sufficient. The critical section is
// short (a few dozen scalar writes) and is shared with the HTTP snapshot.
static void bmsObserveFrame(uint8_t bus, uint16_t id, const uint8_t *data, uint8_t dlc) {
  if (!data || bus >= 3 || !bmsIdSupported(id)) return;
  const uint32_t now = millis();
  portENTER_CRITICAL(&bmsValueMux);
  bool decoded = false;

  switch (id) {
    case 0x132: {
      if (dlc < 8) break;
      const float packV = (float)bmsReadBitsLE(data, 0, 16) * 0.01f;
      uint32_t rawCurrent = bmsReadBitsLE(data, 16, 15);
      int32_t signedCurrent = (int32_t)rawCurrent;
      if (signedCurrent & 0x4000) signedCurrent -= 0x8000;
      const float packA = (float)signedCurrent * -0.1f;
      bmsValueState.packV = packV;
      bmsValueState.packA = packA;
      bmsValueState.powerKw = packV * packA / 1000.0f;
      bmsValueState.timeToFullH = (float)bmsReadBitsLE(data, 48, 12) * 0.0166667f;
      bmsValueState.has132 = true;
      bmsValueState.last132Ms = now;
      decoded = true;
      break;
    }
    case 0x292: {
      if (dlc < 6) break;
      bmsValueState.socMin = (float)bmsReadBitsLE(data, 0, 10) * 0.1f;
      bmsValueState.socUI = (float)bmsReadBitsLE(data, 10, 10) * 0.1f;
      bmsValueState.socMax = (float)bmsReadBitsLE(data, 20, 10) * 0.1f;
      bmsValueState.socAvg = (float)bmsReadBitsLE(data, 30, 10) * 0.1f;
      if (dlc >= 7) {
        const uint32_t rawInitial = bmsReadBitsLE(data, 40, 10);
        if (rawInitial > 0) {
          bmsValueState.initialFullPackKwh = (float)rawInitial * 0.1f;
          bmsValueState.initialFullPackValid = true;
        }
      }
      bmsValueState.has292 = true;
      bmsValueState.last292Ms = now;
      decoded = true;
      break;
    }
    case 0x332: {
      if (dlc < 6) break;
      const uint8_t mux = (uint8_t)bmsReadBitsLE(data, 0, 2);
      if (mux == 0) {
        bmsValueState.thermistorTMax = (float)data[2] * 0.5f - 40.0f;
        bmsValueState.thermistorTMin = (float)data[3] * 0.5f - 40.0f;
      } else if (mux == 1) {
        bmsValueState.cellVMax = (float)bmsReadBitsLE(data, 2, 12) * 0.002f;
        bmsValueState.cellVMin = (float)bmsReadBitsLE(data, 16, 12) * 0.002f;
        bmsValueState.cellMaxIdx = (uint8_t)(bmsReadBitsLE(data, 32, 7) + 1U);
        bmsValueState.cellMinIdx = (uint8_t)(bmsReadBitsLE(data, 40, 7) + 1U);
      }
      bmsValueState.has332 = true;
      bmsValueState.last332Ms = now;
      decoded = true;
      break;
    }
    case 0x33A: {
      if (dlc < 8) break;
      bmsValueState.rangeKm = (float)bmsReadBitsLE(data, 0, 10) * 1.6f;
      bmsValueState.idealRangeKm = (float)bmsReadBitsLE(data, 16, 10) * 1.6f;
      bmsValueState.whKm = (float)bmsReadBitsLE(data, 32, 10) * 0.625f;
      bmsValueState.actualSoc = (uint8_t)bmsReadBitsLE(data, 48, 7);
      bmsValueState.usableSoc = (uint8_t)bmsReadBitsLE(data, 56, 7);
      bmsValueState.has33A = true;
      bmsValueState.last33AMs = now;
      decoded = true;
      break;
    }
    case 0x312: {
      if (dlc < 8) break;
      bmsValueState.packTMin = (float)bmsReadBitsLE(data, 44, 9) * 0.25f - 25.0f;
      bmsValueState.packTMax = (float)bmsReadBitsLE(data, 53, 9) * 0.25f - 25.0f;
      bmsValueState.has312 = true;
      bmsValueState.last312Ms = now;
      decoded = true;
      break;
    }
    case 0x212: {
      if (dlc < 8) break;
      bmsValueState.minPackT = (float)data[7] * 0.5f - 40.0f;
      bmsValueState.has212 = true;
      bmsValueState.last212Ms = now;
      decoded = true;
      break;
    }
    case 0x352: {
      if (dlc < 8) break;
      const uint8_t mux = (uint8_t)bmsReadBitsLE(data, 0, 2);
      if (mux == 0) {
        const uint32_t rawFull = bmsReadBitsLE(data, 16, 16);
        const uint32_t rawRemaining = bmsReadBitsLE(data, 32, 16);
        if (rawFull != 2047) {
          bmsValueState.fullPackKwh = (float)rawFull * 0.02f;
          bmsValueState.fullPackValid = true;
        }
        if (rawRemaining != 2047) {
          bmsValueState.remainingKwh = (float)rawRemaining * 0.02f;
        }
      }
      bmsValueState.has352 = true;
      bmsValueState.last352Ms = now;
      decoded = true;
      break;
    }
    default:
      break;
  }

  if (decoded) {
    bmsValueState.seen = true;
    bmsValueState.lastMs = now;
    bmsValueState.frames++;
    bmsValueState.lastBus = bus;
    bmsValueState.busMask |= (uint8_t)(1U << bus);
    bmsValueState.busFrames[bus]++;
  }
  portEXIT_CRITICAL(&bmsValueMux);
}

static void bmsSnapshot(BmsValueState *out) {
  if (!out) return;
  portENTER_CRITICAL(&bmsValueMux);
  *out = bmsValueState;
  portEXIT_CRITICAL(&bmsValueMux);
}
