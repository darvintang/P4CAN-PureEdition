#pragma once
#include <stdint.h>
#include <string.h>

// ---------------------------------------------------------------------------
// "无限距离召唤" (Summon Range Unlock) — host-testable pure logic.
//
// 0x309 (777) UI_locationStatus      — 车自己的 GPS 坐标（来源：车机）
// 0x3DB (987) UI_phoneLocationStatus — 手机 App 上报的 GPS 坐标
// 0x3DC (988) UI_summonGoal          — 召唤目标点（用户点击的目的地）
//
// 坐标字段布局（小端 / LSB-first，有符号，×1e-6 度）：
//   纬度 bit 0..27（28 位），经度 bit 28..56（29 位），合计 57 位。
//
// 监听 0x309 缓存车坐标；收到 0x3DB 时把手机坐标字段替换成车坐标，
// 令车机算出的"手机到车距离"≈0，从而绕过召唤半径判定；0x3DC 目标点不动。
// ---------------------------------------------------------------------------

enum SummonRangeUnlockCoordField : uint8_t {
  SRU_COORD_LAT_BIT = 0,
  SRU_COORD_LAT_LEN = 28,
  SRU_COORD_LON_BIT = 28,
  SRU_COORD_LON_LEN = 29,
  SRU_COORD_TOTAL_BITS = 57
};

struct SummonRangeUnlockCarCoord {
  bool valid;
  uint8_t lat[4];
  uint8_t lon[4];
};

static inline void sruCoordExtract(const uint8_t *data8, SummonRangeUnlockCarCoord &out) {
  memset(&out, 0, sizeof(out));
  for (int i = 0; i < SRU_COORD_LAT_LEN; i++) {
    const int bit = SRU_COORD_LAT_BIT + i;
    if ((data8[bit >> 3] >> (bit & 7)) & 1u) out.lat[i >> 3] |= (uint8_t)(1u << (i & 7));
  }
  for (int i = 0; i < SRU_COORD_LON_LEN; i++) {
    const int bit = SRU_COORD_LON_BIT + i;
    if ((data8[bit >> 3] >> (bit & 7)) & 1u) out.lon[i >> 3] |= (uint8_t)(1u << (i & 7));
  }
  out.valid = true;
}

static inline void sruCoordApply(uint8_t *data8, const SummonRangeUnlockCarCoord &car) {
  if (!car.valid) return;
  for (int i = 0; i < SRU_COORD_LAT_LEN; i++) {
    const int bit = SRU_COORD_LAT_BIT + i;
    const bool set = (car.lat[i >> 3] >> (i & 7)) & 1u;
    if (set) data8[bit >> 3] |= (uint8_t)(1u << (bit & 7));
    else     data8[bit >> 3] &= (uint8_t)~(1u << (bit & 7));
  }
  for (int i = 0; i < SRU_COORD_LON_LEN; i++) {
    const int bit = SRU_COORD_LON_BIT + i;
    const bool set = (car.lon[i >> 3] >> (i & 7)) & 1u;
    if (set) data8[bit >> 3] |= (uint8_t)(1u << (bit & 7));
    else     data8[bit >> 3] &= (uint8_t)~(1u << (bit & 7));
  }
}

static inline bool sruCarCoordUsable(const SummonRangeUnlockCarCoord &car) {
  if (!car.valid) return false;
  for (int i = 0; i < 4; i++) if (car.lat[i] != 0) return true;
  for (int i = 0; i < 4; i++) if (car.lon[i] != 0) return true;
  return false;
}

// --- Ported from T2CAN v3.31 summon range unlock (heartbeat scheme) ---------
// The stock phone frame 0x3DB only refreshes every ~10 s, so a one-shot echo
// leaves the car reading the *original* (far away) phone coordinate in between.
// The heartbeat re-sends the last modified frame at 10 Hz while the stock
// summon session is live.
static constexpr uint32_t SRU_PHONE_FRESH_MS = 5000u;
static constexpr uint32_t SRU_COORD_FRESH_MS = 5000u;
static inline bool sruStampFresh(uint32_t now, uint32_t stampMs, uint32_t limitMs) {
  return stampMs != 0u && (uint32_t)(now - stampMs) <= limitMs;
}

// ===========================================================================
// 按参考固件 0x40010B04 补发循环 + 0x40001BD4 门槛逐条对齐：
//   车坐标新鲜度 3000ms（0xBB8，0x4ff4f850/854）
//   手机坐标新鲜度 5000ms（0x1388，0x4ff4f840）
//   补发节拍 > 99ms（diff >= 100）
//   原版没有"给原厂帧让路"的窗口，这里也不做相位避让
// ===========================================================================
static constexpr uint16_t SUMMON_RANGE_CAR_POS_ID   = 0x309u;
static constexpr uint16_t SUMMON_RANGE_PHONE_POS_ID = 0x3DBu;
static constexpr uint16_t SUMMON_RANGE_GOAL_POS_ID  = 0x3DCu;

static constexpr uint32_t SUMMON_RANGE_CAR_FRESH_MS = 3000u;   // 原版 0xBB8
static constexpr uint32_t SUMMON_RANGE_STALE_MS     = 5000u;   // 原版 0x1388（手机坐标）
static constexpr uint32_t SUMMON_RANGE_WAKE_CACHE_MS   = 30000u; // 唤醒后旧车坐标可顶用多久
static constexpr uint32_t SUMMON_RANGE_PERIOD_MS       = 100u;   // 原版 diff > 99
static constexpr uint32_t SUMMON_RANGE_ERROR_BACKOFF_MS = 250u;  // 发送失败退避
// 原厂 0x3DB 到达间隔的采样窗口（仅用于网页显示，不再参与发送相位）
static constexpr uint32_t SUMMON_RANGE_MIN_PERIOD_MS   = 200u;
static constexpr uint32_t SUMMON_RANGE_MAX_PERIOD_MS   = 15000u;

static inline bool summonRangePeriodicSafePure(uint32_t nowMs, uint32_t backoffUntilMs) {
  if (backoffUntilMs != 0u && (int32_t)(nowMs - backoffUntilMs) < 0) return false;
  return true;
}

// 全零坐标守卫：车机 GPS 未定位时 0x309 会发全零，直接拿来覆盖会把手机
// 坐标写成 (0,0)，车机以为人在几内亚湾。
static inline bool summonRangeCoordsNonZeroPure(const uint8_t data[8]) {
  if (!data) return false;
  for (uint8_t i = 0; i < 7u; ++i) {
    if (data[i] != 0u) return true;
  }
  return (data[7] & 0x01u) != 0u;
}

// 前 57 位（bit0..56）取自车坐标，bit57..63 保留手机原始帧。
static inline bool summonRangeApplyPure(const uint8_t carPos[8],
                                        const uint8_t stockPhone[8],
                                        uint8_t out[8]) {
  if (!carPos || !stockPhone || !out) return false;
  if (!summonRangeCoordsNonZeroPure(carPos)) return false;
  memcpy(out, carPos, 7u);
  out[7] = (uint8_t)((stockPhone[7] & 0xFEu) | (carPos[7] & 0x01u));
  return true;
}
