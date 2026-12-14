#pragma once

#include <stdint.h>

static constexpr uint8_t R79_DMS_ENABLE_CABIN_CAMERA_BIT_PURE = 43u;

enum R79DmsStockDispositionPure : uint8_t {
  R79_DMS_STOCK_NONE_PURE = 0,
  R79_DMS_STOCK_R79_OWNED_PURE = 1,
  R79_DMS_STOCK_DMS_ONLY_PURE = 2,
};

static constexpr uint8_t DRIVER_MONITORING_DELAY_MAX_SEC_PURE = 30u;

static inline uint8_t driverMonitoringDelaySanitizePure(int32_t delaySec) {
  if (delaySec <= 0) return 0u;
  if (delaySec >= (int32_t)DRIVER_MONITORING_DELAY_MAX_SEC_PURE) {
    return DRIVER_MONITORING_DELAY_MAX_SEC_PURE;
  }
  return (uint8_t)delaySec;
}

// AP 激活后还要等多久才开始抑制；0 表示等够了，可以立刻抑制。
static inline uint32_t driverMonitoringDelayRemainingMsPure(
    uint8_t delaySec, bool apActive, uint32_t apEnteredMs, uint32_t nowMs) {
  if (delaySec == 0u || !apActive) return 0u;
  const uint8_t clamped = driverMonitoringDelaySanitizePure(delaySec);
  const uint32_t targetMs = (uint32_t)clamped * 1000u;
  if (apEnteredMs == 0u) return targetMs;
  const int32_t signedElapsed = (int32_t)(nowMs - apEnteredMs);
  const uint32_t elapsed = signedElapsed > 0 ? (uint32_t)signedElapsed : 0u;
  return (elapsed >= targetMs) ? 0u : (targetMs - elapsed);
}

static inline bool driverMonitoringDisablePolicyActivePure(
    bool dmsEnabled, bool profileSupported, bool apStateValid, bool apActive) {
  return dmsEnabled && profileSupported && apStateValid && apActive;
}

static inline bool r79DmsApplyFinalOverlayPure(uint8_t data[8], bool active) {
  if (!data || !active || (data[0] & 0x07u) != 1u) return false;
  const bool changed = (data[5] & 0x08u) != 0u;  // bit43
  data[5] &= (uint8_t)~0x08u;
  return changed;
}

static inline R79DmsStockDispositionPure r79DmsStockDispositionPure(
    bool mux1, bool dmsActive, bool r79Claimed, bool r79WorkPending) {
  if (!mux1) return R79_DMS_STOCK_NONE_PURE;
  if (r79Claimed) return R79_DMS_STOCK_R79_OWNED_PURE;
  if (dmsActive && !r79WorkPending) return R79_DMS_STOCK_DMS_ONLY_PURE;
  return R79_DMS_STOCK_NONE_PURE;
}
