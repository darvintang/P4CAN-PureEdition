#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <esp32-hal-cpu.h>
#include "nvs_checked.h"

// 弱供电模式：只降低 Wi-Fi 最大发射功率（8.5 dBm，失败退 11 dBm），CPU 始终保持 400 MHz。
// 不再降 CPU 的原因：P4 的 CPLL 同时给 CPU、MSPI-Flash、MSPI-PSRAM 供时钟，降 CPU 会
// 连带改变 Flash/PSRAM 的 MSPI 时序；实测 200 MHz 下 P 档补发负载时整机重启更频繁。
// Wi-Fi PA 是 USB 5V 侧最主要的瞬时电流来源，只削 TX 功率即可压峰值，不动时钟树。
static constexpr uint32_t P4CAN_CPU_NORMAL_MHZ = 400;
static constexpr const char *P4CAN_POWER_NVS_NAMESPACE = "features";
static constexpr const char *P4CAN_POWER_NVS_KEY = "lowPower";

static bool lowPowerModeEnabled = false;
static uint32_t lowPowerAppliedCpuMhz = P4CAN_CPU_NORMAL_MHZ;
static const char *powerModeLastError = "";

static bool powerModeTryCpu(uint32_t mhz) {
  if (getCpuFrequencyMhz() == mhz) return true;
  if (!setCpuFrequencyMhz(mhz)) return false;
  return getCpuFrequencyMhz() == mhz;
}

static bool powerModeApplyCpu() {
  // 弱供电不再降频，只确保 CPU 回到 400 MHz（旧版本写过 160/200 的设备升级后也能复位）。
  if (powerModeTryCpu(P4CAN_CPU_NORMAL_MHZ)) {
    lowPowerAppliedCpuMhz = getCpuFrequencyMhz();
    powerModeLastError = "";
    return true;
  }
  powerModeLastError = "cpu";
  Serial.printf("[P4-CAN Power] CPU restore %lu MHz failed; supported=%s\n",
                (unsigned long)P4CAN_CPU_NORMAL_MHZ, getSupportedCpuFrequencyMhz());
  return false;
}

static bool powerModeApplyWifi() {
  // softAP() 之后才能设置；AP 尚未启动时返回 false，由调用方决定是否容忍。
  if (!WiFi.AP.started() && !WiFi.STA.started()) {
    powerModeLastError = "wifi_not_started";
    return false;
  }
  const wifi_power_t target = lowPowerModeEnabled ? WIFI_POWER_8_5dBm : WIFI_POWER_19_5dBm;
  if (WiFi.setTxPower(target)) return true;
  if (lowPowerModeEnabled && WiFi.setTxPower(WIFI_POWER_11dBm)) {
    powerModeLastError = "wifi_11";
    Serial.println("[P4-CAN Power] WiFi 8.5 dBm failed; fallback 11 dBm OK");
    return true;
  }
  powerModeLastError = "wifi";
  Serial.printf("[P4-CAN Power] WiFi TX %d -> FAILED\n", (int)target);
  return false;
}

static void powerModeLoad() {
  bool enabled = false;
  CheckedPreferences prefs;
  const bool opened = prefs.begin(P4CAN_POWER_NVS_NAMESPACE, true);
  if (opened && prefs.exists()) {
    enabled = prefs.getBool(P4CAN_POWER_NVS_KEY, false);
  }
  lowPowerModeEnabled = enabled;
  Serial.printf("[P4-CAN Power] loaded low=%u opened=%u err=%d\n",
                enabled ? 1u : 0u, opened ? 1u : 0u, (int)prefs.error());
}

static bool powerModePersist(bool enabled) {
  if (!nvsCheckedWriteU8(P4CAN_POWER_NVS_NAMESPACE, P4CAN_POWER_NVS_KEY, enabled ? 1u : 0u)) {
    powerModeLastError = "nvs_write";
    return false;
  }
  CheckedPreferences prefs;
  const bool opened = prefs.begin(P4CAN_POWER_NVS_NAMESPACE, true);
  const bool readback = opened && prefs.exists() &&
                        prefs.getBool(P4CAN_POWER_NVS_KEY, !enabled) == enabled &&
                        prefs.ok();
  if (!readback) {
    powerModeLastError = "nvs_readback";
    return false;
  }
  lowPowerModeEnabled = enabled;
  return true;
}

static bool powerModeSet(bool enabled) {
  powerModeLastError = "";
  const bool previous = lowPowerModeEnabled;
  lowPowerModeEnabled = enabled;
  // 弱供电只作用于 Wi-Fi；CPU 保持 400，失败不阻断开关。
  powerModeApplyCpu();
  const bool wifiOk = powerModeApplyWifi();
  if (!powerModePersist(enabled)) {
    lowPowerModeEnabled = previous;
    powerModeApplyWifi();
    return false;
  }
  if (!wifiOk) {
    Serial.println("[P4-CAN Power] WiFi TX power not applied");
  }
  return true;
}
