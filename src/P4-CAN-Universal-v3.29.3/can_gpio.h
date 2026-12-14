#pragma once
// CAN 引脚映射：纯逻辑 + NVS 持久化（移植自 v3.35.3 的 can_gpio_pure/runtime）
#include <nvs.h>
#include <string.h>
#include "p4_can.h"
#include "pin_config.h"

struct P4CanGpioMap {
  uint8_t tx[P4_CAN_COUNT];
  uint8_t rx[P4_CAN_COUNT];
};

static constexpr unsigned P4_CAN_GPIO_COUNT = 55;
// 实际会被别的外设占用的引脚（C5 / USB / CDC）
static constexpr uint8_t P4_CAN_GPIO_IN_USE[] = {
#if !HOSTED_SLAVE_IS_C5
  HOSTED_C6_BOOT,
#endif
  HOSTED_D0, HOSTED_D1, HOSTED_D2, HOSTED_D3,
  HOSTED_CLK, HOSTED_CMD, 24, 25, HOSTED_RESET
};
static constexpr size_t P4_CAN_GPIO_RECORD_SIZE = 16;

static bool p4CanGpioValid = false;
static const char *p4CanGpioLastError = "";
enum P4CanGpioSavedState : uint8_t { P4_GPIO_MISSING, P4_GPIO_VALID, P4_GPIO_CORRUPT, P4_GPIO_READ_ERROR };

static inline P4CanGpioMap p4CanGpioDefaultsPure() {
  return {{(uint8_t)CAN_BODY_TX, (uint8_t)CAN_CHASSIS_TX, (uint8_t)CAN_PARTY_TX},
          {(uint8_t)CAN_BODY_RX, (uint8_t)CAN_CHASSIS_RX, (uint8_t)CAN_PARTY_RX}};
}
static inline bool p4CanGpioPinAllowedPure(unsigned pin) {
  if (pin >= P4_CAN_GPIO_COUNT) return false;
  for (uint8_t inUse : P4_CAN_GPIO_IN_USE) if (pin == inUse) return false;
  return true;
}
static inline bool p4CanGpioMapsEqualPure(const P4CanGpioMap &a, const P4CanGpioMap &b) {
  for (unsigned bus = 0; bus < P4_CAN_COUNT; ++bus)
    if (a.tx[bus] != b.tx[bus] || a.rx[bus] != b.rx[bus]) return false;
  return true;
}
static inline bool p4CanGpioMapValidPure(const P4CanGpioMap &map) {
  uint8_t pins[6] = {map.tx[0], map.rx[0], map.tx[1], map.rx[1], map.tx[2], map.rx[2]};
  for (unsigned i = 0; i < 6; ++i) {
    if (!p4CanGpioPinAllowedPure(pins[i])) return false;
    for (unsigned j = 0; j < i; ++j) if (pins[i] == pins[j]) return false;
  }
  return true;
}
static inline bool p4CanGpioParsePinPure(const char *text, uint8_t &out) {
  if (!text || !*text) return false;
  unsigned value = 0;
  for (; *text; ++text) {
    if (*text < '0' || *text > '9') return false;
    const unsigned digit = static_cast<unsigned>(*text - '0');
    if (value > (255u - digit) / 10u) return false;
    value = value * 10u + digit;
  }
  out = static_cast<uint8_t>(value);
  return value < 255u;
}
static inline uint32_t p4CanGpioCrcPure(const uint8_t *bytes, size_t size) {
  uint32_t crc = 0xffffffffu;
  for (size_t i = 0; i < size; ++i) {
    crc ^= bytes[i];
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}
static inline bool p4CanGpioEncodePure(const P4CanGpioMap &map, uint8_t *out, size_t size) {
  if (!out || size != P4_CAN_GPIO_RECORD_SIZE || !p4CanGpioMapValidPure(map)) return false;
  out[0] = 'P'; out[1] = '4'; out[2] = 'G'; out[3] = 'P';
  out[4] = 1; out[5] = 0;
  for (unsigned bus = 0; bus < P4_CAN_COUNT; ++bus) {
    out[6 + bus * 2] = map.tx[bus]; out[7 + bus * 2] = map.rx[bus];
  }
  const uint32_t crc = p4CanGpioCrcPure(out, 12);
  for (unsigned i = 0; i < 4; ++i) out[12 + i] = static_cast<uint8_t>(crc >> (i * 8));
  return true;
}
static inline bool p4CanGpioDecodePure(const uint8_t *bytes, size_t size, P4CanGpioMap &out) {
  if (!bytes || size != P4_CAN_GPIO_RECORD_SIZE || bytes[0] != 'P' || bytes[1] != '4' ||
      bytes[2] != 'G' || bytes[3] != 'P' || bytes[4] != 1 || bytes[5] != 0) return false;
  uint32_t stored = 0;
  for (unsigned i = 0; i < 4; ++i) stored |= uint32_t(bytes[12 + i]) << (i * 8);
  if (stored != p4CanGpioCrcPure(bytes, 12)) return false;
  P4CanGpioMap candidate{};
  for (unsigned bus = 0; bus < P4_CAN_COUNT; ++bus) {
    candidate.tx[bus] = bytes[6 + bus * 2]; candidate.rx[bus] = bytes[7 + bus * 2];
  }
  if (!p4CanGpioMapValidPure(candidate)) return false;
  out = candidate;
  return true;
}

// ---------------- NVS ----------------
static constexpr const char *P4_CAN_GPIO_NAMESPACE = "p4gpio";
static constexpr const char *P4_CAN_GPIO_KEY = "map";

static bool p4CanGpioReadSaved(P4CanGpioMap &map) {
  nvs_handle_t handle;
  if (nvs_open(P4_CAN_GPIO_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
    map = p4CanGpioDefaultsPure();
    return true;  // 未保存过 → 用默认
  }
  uint8_t bytes[P4_CAN_GPIO_RECORD_SIZE] = {};
  size_t len = 0;
  esp_err_t sized = nvs_get_blob(handle, P4_CAN_GPIO_KEY, nullptr, &len);
  if (sized == ESP_ERR_NVS_NOT_FOUND) { nvs_close(handle); map = p4CanGpioDefaultsPure(); return true; }
  bool ok = false;
  if (sized == ESP_OK && len == P4_CAN_GPIO_RECORD_SIZE &&
      nvs_get_blob(handle, P4_CAN_GPIO_KEY, bytes, &len) == ESP_OK) {
    ok = p4CanGpioDecodePure(bytes, len, map);
  }
  nvs_close(handle);
  return ok;
}
static bool p4CanGpioWriteSaved(const P4CanGpioMap &map) {
  uint8_t bytes[P4_CAN_GPIO_RECORD_SIZE] = {};
  if (!p4CanGpioEncodePure(map, bytes, sizeof(bytes))) return false;
  nvs_handle_t handle;
  if (nvs_open(P4_CAN_GPIO_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return false;
  const bool ok = nvs_set_blob(handle, P4_CAN_GPIO_KEY, bytes, sizeof(bytes)) == ESP_OK &&
      nvs_commit(handle) == ESP_OK;
  nvs_close(handle);
  if (!ok) return false;
  P4CanGpioMap readback{};
  return p4CanGpioReadSaved(readback) && p4CanGpioMapsEqualPure(readback, map);
}
// 开机唯一写入生效引脚的位置：必须在任何 p4CanInstall 之前调用。
static bool p4CanGpioLoadAtBoot() {
  p4CanGpioValid = false;
  P4CanGpioMap map{};
  if (!p4CanGpioReadSaved(map)) {
    map = p4CanGpioDefaultsPure();
    p4CanGpioLastError = "已保存的引脚映射无效，本次使用出厂默认引脚";
  } else {
    p4CanGpioLastError = "";
  }
  for (unsigned bus = 0; bus < P4_CAN_COUNT; ++bus) {
    p4CanTxPins[bus] = map.tx[bus];
    p4CanRxPins[bus] = map.rx[bus];
  }
  p4CanGpioValid = true;
  return true;
}
static P4CanGpioMap p4CanGpioActiveMap() {
  P4CanGpioMap map{};
  for (unsigned bus = 0; bus < P4_CAN_COUNT; ++bus) {
    map.tx[bus] = (uint8_t)p4CanTxPins[bus];
    map.rx[bus] = (uint8_t)p4CanRxPins[bus];
  }
  return map;
}
static P4CanGpioSavedState p4CanGpioSavedStateNow(P4CanGpioMap &saved) {
  uint8_t bytes[P4_CAN_GPIO_RECORD_SIZE] = {};
  nvs_handle_t handle;
  if (nvs_open(P4_CAN_GPIO_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
    saved = p4CanGpioDefaultsPure();
    return P4_GPIO_MISSING;
  }
  size_t len = 0;
  esp_err_t sized = nvs_get_blob(handle, P4_CAN_GPIO_KEY, nullptr, &len);
  if (sized == ESP_ERR_NVS_NOT_FOUND) { nvs_close(handle); saved = p4CanGpioDefaultsPure(); return P4_GPIO_MISSING; }
  if (sized != ESP_OK) { nvs_close(handle); return P4_GPIO_READ_ERROR; }
  if (len != P4_CAN_GPIO_RECORD_SIZE ||
      nvs_get_blob(handle, P4_CAN_GPIO_KEY, bytes, &len) != ESP_OK) {
    nvs_close(handle);
    return P4_GPIO_CORRUPT;
  }
  nvs_close(handle);
  return p4CanGpioDecodePure(bytes, len, saved) ? P4_GPIO_VALID : P4_GPIO_CORRUPT;
}
