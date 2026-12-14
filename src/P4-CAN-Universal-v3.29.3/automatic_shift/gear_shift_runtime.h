#pragma once

#include <stdint.h>
#include <string.h>

#include "gear_shift_pure.h"

#ifndef P4_GEAR_SHIFT_HOST_TEST
#include <Arduino.h>
#include <Preferences.h>
#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "../can_error_diag_macros.h"
#include "../nvs_checked.h"
#include "../p4_can.h"
#include "../vehicle_profile.h"
#endif

#ifdef P4_GEAR_SHIFT_HOST_TEST
extern SemaphoreHandle_t canTxBarrierMutex;
extern volatile bool canSubsystemBusy;
extern volatile bool canTxAdministrativeHold;
extern bool canUsbPassive();
extern bool canUsbTxHeld();
extern bool activeProfileIsYl();
extern bool activeCanAIsBody();
extern bool activeCanBIsChassis();
extern volatile bool vehicleProfileSetupMode;
extern volatile bool vehicleProfileNvsError;
extern volatile bool p4CanOnline[P4_CAN_COUNT];
extern bool p4CanAllRunning();
extern esp_err_t p4CanSendFrame(const CanFrame* in);
extern void restartP4CanSafely();
#endif

namespace albert_gear_rt {

static portMUX_TYPE gGearMux = portMUX_INITIALIZER_UNLOCKED;
static albert_gear::AlbertGearController gController;
static volatile bool gNvsError = false;
// RX frames that have been fetched from the driver but have not yet published
// their state. Incremented before taking gGearMux so the TX path can see an RX
// that is already waiting on the lock and abort the commit.
static volatile uint32_t gGearRxPending = 0;
// Frames already fetched from the driver but not yet handed to
// gearShiftObserveRaw(). This closes the gap where a frame was read before the
// TX snapshot but its USB/BMS consumer had not reached the observer yet.
static volatile uint32_t gGearRxReadPending = 0;
// Ordered input sequence. Bumped at the driver-read point, before USB/BMS or
// any other decoder can delay a gear-relevant frame. The TX path samples this
// before tick() and rejects the commit if any gear input was read while the
// decision was being made. 0x331 is deliberately not in this set: EAP restore
// keeps its existing priority and is never paused by gear shift.
static volatile uint32_t gGearRxSeq = 0;
static volatile uint32_t gGearCommitSeqAbort = 0;
static volatile uint32_t gGearCommitSent = 0;

// Physical port that supplied the last VALID gear template. Standard topology
// maps VEH to P4_BODY, but legacy platforms carry the stalk frame on the
// chassis port; the replay must go back to the same port it was learned on.
// 0xFF = not learned yet, fall back to P4_BODY.
static volatile uint8_t gTpl678PhysBus = 0xFF;
static volatile uint8_t gTpl229PhysBus = 0xFF;

static inline bool gearNvsErrorLoad() {
  return __atomic_load_n(&gNvsError, __ATOMIC_ACQUIRE);
}

static inline void gearNvsErrorStore(bool value) {
  __atomic_store_n(&gNvsError, value, __ATOMIC_RELEASE);
}
static uint32_t gConfigRevision = 1;
static albert_gear::Config gPendingConfig;
static bool gPendingConfigValid = false;

// RX that arrives while the state machine is building/submitting a frame is
// queued, not dropped. The receive epoch rejects frames fetched before an
// invalidate/resume boundary.
static volatile uint32_t gGearRxEpoch = 0;
struct GearRxItem {
  uint8_t bus;
  uint32_t id;
  uint8_t dlc;
  bool ext;
  bool rtr;
  uint8_t data[8];
  uint32_t ms;
  uint32_t epoch;
};
static constexpr uint8_t kGearRxQueueSize = 32;
static GearRxItem gGearRxQueue[kGearRxQueueSize];
static uint8_t gGearRxHead = 0;
static uint8_t gGearRxTail = 0;
static uint8_t gGearRxCount = 0;
static bool gGearRxOverflow = false;

static inline uint32_t gearShiftRxEpochSnapshot() {
  return __atomic_load_n(&gGearRxEpoch, __ATOMIC_RELAXED);
}

static inline uint32_t gearShiftRxSeqSnapshot() {
  return __atomic_load_n(&gGearRxSeq, __ATOMIC_ACQUIRE);
}

// Only these frames can change the gear controller's gating state. The list
// is intentionally explicit: 0x331 (EAP restore) and other unrelated traffic
// must not perturb the gear commit sequence.
static inline bool gearShiftIdAffectsState(uint32_t canId) {
  switch (canId) {
    case 0x118:  // DI_systemStatus gear
    case 0x145:  // brake
    case 0x257:  // speed
    case 0x399:  // AP state
    case 0x129:  // steering
    case 0x20E:  // V12 front range
    case 0x22E:  // V12 rear range
    case 0x32E:  // V12 front fault
    case 0x33E:  // V12 rear fault
    case 0x3C2:  // scroll
    case 0x2BA:  // V12 radar
    case 0x3A1:  // seatbelt fallback
    case 0x30A:  // seatbelt
    case 0x255:  // V13 obstacle suggestion
    case 0x12B:  // V13 obstacle direction
    case 0x678:  // gear TX template
    case 0x229:  // gear TX template
      return true;
    default:
      return false;
  }
}

// Call immediately after the driver returns a frame, before USB/BMS/capture
// work. This is the ordered input point used by the commit seqlock.
static inline bool gearShiftShouldObserve(uint32_t canId, bool ext, bool rtr) {
  return !ext && !rtr && gearShiftIdAffectsState(canId);
}

static inline void gearShiftMarkRawRead(uint32_t canId, bool ext, bool rtr) {
  if (!gearShiftShouldObserve(canId, ext, rtr)) return;
  __atomic_add_fetch(&gGearRxReadPending, 1, __ATOMIC_ACQ_REL);
  __atomic_add_fetch(&gGearRxSeq, 1, __ATOMIC_ACQ_REL);
}

static inline uint32_t gearShiftRxPendingSnapshot() {
  return __atomic_load_n(&gGearRxPending, __ATOMIC_ACQUIRE);
}

static inline uint32_t gearShiftRxReadPendingSnapshot() {
  return __atomic_load_n(&gGearRxReadPending, __ATOMIC_ACQUIRE);
}

// Saturating decrement: a direct observer call that was not preceded by
// gearShiftMarkRawRead() must not wrap the read-pending counter.
static inline void gearShiftDropReadPending() {
  uint32_t cur = __atomic_load_n(&gGearRxReadPending, __ATOMIC_ACQUIRE);
  while (cur > 0) {
    if (__atomic_compare_exchange_n(&gGearRxReadPending, &cur, cur - 1, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      return;
    }
  }
}

static inline uint32_t gearShiftCommitSeqAbortCount() {
  return __atomic_load_n(&gGearCommitSeqAbort, __ATOMIC_RELAXED);
}

static inline uint32_t gearShiftCommitSentCount() {
  return __atomic_load_n(&gGearCommitSent, __ATOMIC_RELAXED);
}

static inline void gearRxQueueClearLocked() {
  gGearRxHead = 0;
  gGearRxTail = 0;
  gGearRxCount = 0;
  gGearRxOverflow = false;
}

static inline bool gearTopologySupported() {
  return (activeCanAIsBody() && activeCanBIsChassis()) || activeProfileIsYl();
}

static inline void gearRxDispatchLocked(const GearRxItem& item) {
  if (item.epoch != gearShiftRxEpochSnapshot()) return;
  if (item.bus == 3) {
    albert_gear_rt::gController.onFallbackBrakeFrame(item.data, item.dlc, item.ms);
  } else {
    albert_gear_rt::gController.onCanFrame(static_cast<albert_gear::LogicalBus>(item.bus), item.id,
                                          item.dlc, item.data, item.ms);
  }
}

static inline void gearRxDrainLocked() {
  while (gGearRxCount > 0) {
    GearRxItem item = gGearRxQueue[gGearRxHead];
    gGearRxHead = static_cast<uint8_t>((gGearRxHead + 1) % kGearRxQueueSize);
    --gGearRxCount;
    gearRxDispatchLocked(item);
  }
  if (gGearRxOverflow) {
    // The queue dropped frames; do not trust the partial RX stream. Advance
    // the receive epoch, discard queued items and force a full re-learn.
    __atomic_add_fetch(&gGearRxEpoch, 1, __ATOMIC_RELAXED);
    gearRxQueueClearLocked();
    albert_gear_rt::gController.invalidateInputs(static_cast<uint32_t>(millis()), true);
  }
}

static inline void gearRxEnqueueLocked(uint8_t logicalBus, uint32_t canId, uint8_t dlc,
                                       const uint8_t* data, uint32_t nowMs, uint32_t rxEpoch) {
  if (gGearRxCount >= kGearRxQueueSize) {
    gGearRxOverflow = true;
    return;
  }
  GearRxItem& item = gGearRxQueue[gGearRxTail];
  item.bus = logicalBus;
  item.id = canId;
  item.dlc = dlc;
  item.ext = false;
  item.rtr = false;
  item.ms = nowMs;
  item.epoch = rxEpoch;
  memcpy(item.data, data, dlc);
  gGearRxTail = static_cast<uint8_t>((gGearRxTail + 1) % kGearRxQueueSize);
  ++gGearRxCount;
}

static inline bool gearCanSuspendedLocked() {
  return canSubsystemBusy || canTxAdministrativeHold || canUsbPassive() || canUsbTxHeld() ||
         !p4CanAllRunning() || vehicleProfileSetupMode || vehicleProfileNvsError ||
         gearNvsErrorLoad();
}

static inline bool persistConfigToNvs(const albert_gear::Config& cfg) {
  uint8_t blob[sizeof(albert_gear::ConfigBlobV3)]{};
  const size_t len = albert_gear::encodeConfigBlob(cfg, blob, sizeof(blob));
  if (len == 0) return false;

  Preferences prefs;
  if (!prefs.begin("features", false)) {
    gearNvsErrorStore(true);
    return false;
  }
  const size_t written = prefs.putBytes("autoShiftCfg", blob, len);
  prefs.end();
  if (written != len) {
    gearNvsErrorStore(true);
    return false;
  }

  // Always verify the read-back. A successful putBytes() alone is not proof
  // that the value survives a power cycle.
  CheckedPreferences verify;
  if (!verify.begin("features", true)) {
    gearNvsErrorStore(true);
    return false;
  }
  uint8_t checkBuf[sizeof(albert_gear::ConfigBlobV3)]{};
  const size_t gotLen = verify.getBytes("autoShiftCfg", checkBuf, sizeof(checkBuf));
  const bool verifyOk = verify.ok() && gotLen == len && memcmp(checkBuf, blob, len) == 0;
  verify.end();
  if (!verifyOk) {
    // The write may already be committed, but a failed read-back is not a
    // confirmed persistence result. Return false so the caller can fail closed.
    gearNvsErrorStore(true);
    return false;
  }
  gearNvsErrorStore(false);
  return true;
}

}  // namespace albert_gear_rt

static inline void gearShiftConfigLoad() {
  albert_gear::Config loaded{};
  bool haveStored = false;
  bool storedCorrupt = false;

  CheckedPreferences prefs;
  if (prefs.begin("features", true)) {
    const size_t blobLen = prefs.getBytesLength("autoShiftCfg");
    if (blobLen == sizeof(albert_gear::ConfigBlobV3)) {
      uint8_t buf[sizeof(albert_gear::ConfigBlobV3)]{};
      if (prefs.getBytes("autoShiftCfg", buf, sizeof(buf)) == sizeof(buf) &&
          albert_gear::decodeConfigBlob(buf, sizeof(buf), loaded)) {
        haveStored = true;
      } else {
        storedCorrupt = true;
      }
    } else if (blobLen > 0) {
      // A present but wrong-sized blob is corruption, not a first boot.
      storedCorrupt = true;
    }
    albert_gear_rt::gearNvsErrorStore(!prefs.ok() || storedCorrupt);
    prefs.end();
  } else {
    albert_gear_rt::gearNvsErrorStore(true);
  }

  if (!haveStored) {
    loaded = albert_gear::Config{};
    albert_gear::sanitizeConfig(loaded);
  }

  // Restore the total switch across reboots. The stored blob is only trusted
  // when it was read back intact (magic + checksum + prefs.ok()); a corrupt or
  // unreadable blob still falls back to disarmed, and a failed enable write is
  // removed by gearShiftRemoveStoredConfigBestEffort(). All runtime gates
  // (fresh gear/brake/belt/AP, speed gate, steering gesture) still have to be
  // satisfied before any frame can be transmitted, so a restored ON state
  // cannot shift the car on its own.
  if (albert_gear_rt::gearNvsErrorLoad()) {
    loaded.enabled = false;
  }

  portENTER_CRITICAL(&albert_gear_rt::gGearMux);
  albert_gear_rt::gPendingConfigValid = false;
  albert_gear_rt::gearRxQueueClearLocked();
  albert_gear_rt::gController.setConfig(loaded);
  albert_gear_rt::gController.setEnvironment(albert_gear_rt::gearTopologySupported(), false);
  portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
}

static inline void gearShiftDisableRuntimeNow() {
  portENTER_CRITICAL(&albert_gear_rt::gGearMux);
  albert_gear::Config safe = albert_gear_rt::gController.config();
  safe.enabled = false;
  albert_gear_rt::gController.setConfig(safe);
  albert_gear_rt::gPendingConfigValid = false;
  ++albert_gear_rt::gConfigRevision;
  portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
}

static inline void gearShiftRemoveStoredConfigBestEffort() {
  // If an enable write cannot be verified, remove the blob so a reboot falls
  // back to Config{} (enabled=false) instead of resurrecting a maybe-enabled
  // value that this boot refused to run.
  Preferences prefs;
  if (prefs.begin("features", false)) {
    prefs.remove("autoShiftCfg");
    prefs.end();
  }
}

// Note: can_runtime.h calls gearShiftInvalidateInputs() while ALREADY holding canTxBarrierMutex.
// Never acquire canTxBarrierMutex here; use gGearMux only.
static inline void gearShiftInvalidateInputs() {
  const uint32_t nowMs = static_cast<uint32_t>(millis());
  portENTER_CRITICAL(&albert_gear_rt::gGearMux);
  // Advance the epoch, clear queued frames and invalidate the controller in
  // one serialized boundary so an RX cannot obtain a new token mid-transition.
  __atomic_add_fetch(&albert_gear_rt::gGearRxEpoch, 1, __ATOMIC_RELAXED);
  albert_gear_rt::gearRxQueueClearLocked();
  albert_gear_rt::gController.invalidateInputs(nowMs, true);
  portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
}

static inline void gearShiftObserveRaw(uint8_t physicalBus, uint32_t canId, uint8_t dlc, bool ext,
                                       bool rtr, const uint8_t* data, uint32_t rxEpoch) {
  // Register before any validation/mapping work so a TX holding gGearMux sees
  // that an RX was already fetched and is about to publish its state. Keep the
  // read-pending -> publish-pending handoff monotonic: increment publish first,
  // then drop the read marker.
  __atomic_add_fetch(&albert_gear_rt::gGearRxPending, 1, __ATOMIC_ACQ_REL);
  if (albert_gear_rt::gearShiftShouldObserve(canId, ext, rtr)) {
    albert_gear_rt::gearShiftDropReadPending();
  }
  if (ext || rtr || !data || dlc > 8) {
    __atomic_sub_fetch(&albert_gear_rt::gGearRxPending, 1, __ATOMIC_ACQ_REL);
    return;
  }

  const uint32_t nowMs = static_cast<uint32_t>(millis());
  const bool isYl = activeProfileIsYl();
  uint8_t logicalBus = 0xFF;
  bool fallbackBrake = false;

  // Remember where a checksum-valid stalk template actually lives, so TX can
  // be aimed back at the port the car itself transmits it on.
  if (canId == 0x678 && albert_gear::isValid0x678Template(dlc, data)) {
    albert_gear_rt::gTpl678PhysBus = physicalBus;
  } else if (canId == 0x229 && albert_gear::isValid0x229Template(dlc, data)) {
    albert_gear_rt::gTpl229PhysBus = physicalBus;
  }

  if (!isYl) {
    // Standard triple topology. Routing is by CAN ID, not by physical port:
    // the harness/vehicle combinations in the field do not agree on which port
    // carries the stalk request (0x229 has been observed on the EXTRA port),
    // and a port-based table silently drops those frames. Every accepted frame
    // still has to pass its own decoder/checksum gate, so accepting an ID on
    // any port cannot inject a foreign signal into the state machine.
    if (canId == 0x678 || canId == 0x229 || canId == 0x3C2 || canId == 0x2BA || canId == 0x3A1) {
      logicalBus = 0;  // Veh
    } else if (canId == 0x129) {
      // Two decoders exist: BODY keeps the VEH copy, any other port feeds Ch.
      logicalBus = (physicalBus == P4_BODY) ? 0 : 1;
    } else if (canId == 0x30A || canId == 0x255 || canId == 0x12B) {
      logicalBus = 2;  // Party
    } else if (canId == 0x118 || canId == 0x145 || canId == 0x257 || canId == 0x399 ||
               canId == 0x20E || canId == 0x22E || canId == 0x32E || canId == 0x33E ||
               canId == 0x389) {
      logicalBus = 1;  // Ch
    }
  } else {
    // Model Y L triple topology. Same ID-based rule, with the YL-specific
    // BODY 0x145 fallback-brake path kept intact.
    //   Veh:    0x678/0x229/0x129/0x3C2/0x2BA/0x3A1
    //   Ch:     0x118/0x145/0x257/0x129/0x399/0x20E/0x22E/0x32E/0x33E/0x389
    //   Party:  0x30A/0x255/0x12B
    if (canId == 0x678 || canId == 0x229 || canId == 0x3C2 || canId == 0x2BA || canId == 0x3A1) {
      logicalBus = 0;
    } else if (canId == 0x129) {
      logicalBus = (physicalBus == P4_BODY) ? 0 : 1;
    } else if (canId == 0x30A || canId == 0x255 || canId == 0x12B) {
      logicalBus = 2;
    } else if (canId == 0x145 && physicalBus == P4_BODY) {
      logicalBus = 3;
      fallbackBrake = true;
    } else if (canId == 0x118 || canId == 0x145 || canId == 0x257 || canId == 0x399 ||
               canId == 0x20E || canId == 0x22E || canId == 0x32E || canId == 0x33E ||
               canId == 0x389) {
      logicalBus = 1;
    }
  }
  if (logicalBus == 0xFF) {
    __atomic_sub_fetch(&albert_gear_rt::gGearRxPending, 1, __ATOMIC_ACQ_REL);
    return;
  }

  portENTER_CRITICAL(&albert_gear_rt::gGearMux);
  if (rxEpoch != albert_gear_rt::gearShiftRxEpochSnapshot()) {
    // Frame was fetched before an invalidate/resume boundary. Drop it instead
    // of letting it re-arm stale inputs after the pause.
    __atomic_sub_fetch(&albert_gear_rt::gGearRxPending, 1, __ATOMIC_ACQ_REL);
    portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
    return;
  }
  if (albert_gear_rt::gController.txInFlight()) {
    albert_gear_rt::gearRxEnqueueLocked(logicalBus, canId, dlc, data, nowMs, rxEpoch);
  } else if (fallbackBrake) {
    albert_gear_rt::gController.onFallbackBrakeFrame(data, dlc, nowMs);
  } else {
    albert_gear_rt::gController.onCanFrame(
        static_cast<albert_gear::LogicalBus>(logicalBus), canId, dlc, data, nowMs);
  }
  __atomic_sub_fetch(&albert_gear_rt::gGearRxPending, 1, __ATOMIC_ACQ_REL);
  portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
}

static inline void gearHintDisplayObserveRaw(uint8_t bus, uint32_t canId, uint8_t dlc, bool ext,
                                             bool rtr, const uint8_t* data, uint32_t rxEpoch) {
  gearShiftObserveRaw(bus, canId, dlc, ext, rtr, data, rxEpoch);
}

static inline void gearShiftServiceTick() {
  if (!canTxBarrierMutex) return;
  if (xSemaphoreTake(canTxBarrierMutex, pdMS_TO_TICKS(10)) != pdTRUE) return;

  albert_gear::TxFrameRequest txReq{};
  CanFrame frame{};
  bool sendNow = false;

  portENTER_CRITICAL(&albert_gear_rt::gGearMux);
  // Ordered-input snapshot: any gear-relevant frame read after this point
  // invalidates the decision below, even if its USB/BMS consumer is still
  // holding it. 0x331 is not counted and is not paused.
  const uint32_t rxSeqAtStart = albert_gear_rt::gearShiftRxSeqSnapshot();
  // Sample time and run the state machine under the same lock used by the RX
  // path. RX arriving during this window is queued, not dropped.
  const uint32_t nowMs = static_cast<uint32_t>(millis());
  if (albert_gear_rt::gPendingConfigValid) {
    albert_gear_rt::gController.setConfig(albert_gear_rt::gPendingConfig);
    albert_gear_rt::gPendingConfigValid = false;
    ++albert_gear_rt::gConfigRevision;
  }
  const bool topoSupported = albert_gear_rt::gearTopologySupported();
  const bool busSuspended = albert_gear_rt::gearCanSuspendedLocked();
  // Boot guard: a restored ON switch may only start transmitting after the
  // first 10 s of this boot. This keeps a persisted authorization from acting
  // during power-up while the bus is still settling.
  static uint32_t sGearBootAtMs = 0;
  if (sGearBootAtMs == 0) sGearBootAtMs = nowMs | 1UL;
  const bool bootGuard = static_cast<uint32_t>(nowMs - sGearBootAtMs) < 10000UL &&
                         static_cast<uint32_t>(nowMs) >= sGearBootAtMs;
  const bool suspended = busSuspended || bootGuard;
  static bool sGearWasSuspended = false;
  static uint8_t sGearTopologyToken = 0;
  static bool sGearBoundarySeeded = false;
  const uint8_t topologyToken = activeProfileIsYl() ? 2 : 1;
  albert_gear_rt::gController.setTxInFlight(true);
  albert_gear_rt::gController.setEnvironment(topoSupported, suspended, nowMs);
  const bool boundaryChanged =
      sGearBoundarySeeded &&
      (suspended != sGearWasSuspended || topologyToken != sGearTopologyToken);
  if (suspended || boundaryChanged) {
    // Drop queued frames and advance the epoch on pause, resume and actual
    // STANDARD/YL mapping changes. A pre-boundary frame must never look fresh.
    __atomic_add_fetch(&albert_gear_rt::gGearRxEpoch, 1, __ATOMIC_RELAXED);
    albert_gear_rt::gearRxQueueClearLocked();
    if (boundaryChanged) {
      // setEnvironment() only sees a bool topology flag. A STANDARD<->YL move
      // can keep supported=true on both sides, so explicitly invalidate all
      // controller-carried samples, templates and pending requests here too.
      albert_gear_rt::gController.invalidateInputs(nowMs, suspended);
      // A STANDARD<->YL move changes which physical port carries the template.
      albert_gear_rt::gTpl678PhysBus = 0xFF;
      albert_gear_rt::gTpl229PhysBus = 0xFF;
    }
  }
  sGearWasSuspended = suspended;
  sGearTopologyToken = topologyToken;
  sGearBoundarySeeded = true;
  const bool shouldTx = albert_gear_rt::gController.tick(nowMs, txReq);
  if (shouldTx && !suspended && topoSupported && txReq.dlc > 0 && txReq.dlc <= 8) {
    frame.bus = (txReq.id == 0x229)
        ? (albert_gear_rt::gTpl229PhysBus == 0xFF ? (uint8_t)P4_BODY : albert_gear_rt::gTpl229PhysBus)
        : (albert_gear_rt::gTpl678PhysBus == 0xFF ? (uint8_t)P4_BODY : albert_gear_rt::gTpl678PhysBus);
    frame.can_id = txReq.id;
    frame.can_dlc = txReq.dlc;
    memcpy(frame.data, txReq.data, txReq.dlc);
    sendNow = true;
  }
  // Consume every frame that arrived while tick() was deciding, then re-check
  // the request against that newer state before submitting it.
  albert_gear_rt::gearRxDrainLocked();
  const uint32_t checkMs = static_cast<uint32_t>(millis());
  const uint32_t rxSeqNow = albert_gear_rt::gearShiftRxSeqSnapshot();
  const bool rxHandoffQuiet = albert_gear_rt::gearShiftRxPendingSnapshot() == 0;
  const bool rxReadQuiet = albert_gear_rt::gearShiftRxReadPendingSnapshot() == 0;
  const bool rxOrderQuiet = rxSeqNow == rxSeqAtStart;
  if (sendNow && (!rxHandoffQuiet || !rxReadQuiet || !rxOrderQuiet ||
                  !albert_gear_rt::gController.pendingTxStillSafe(checkMs))) {
    // Any veto path must terminate the pending request, not just suppress this
    // one transmit; otherwise tick() can still retry or later record an ack.
    if (!rxOrderQuiet) {
      __atomic_add_fetch(&albert_gear_rt::gGearCommitSeqAbort, 1, __ATOMIC_RELAXED);
    }
    albert_gear_rt::gController.abortPending(albert_gear::BlockReason::Suspended);
    sendNow = false;
  }

  // Keep gGearMux held across p4CanSendFrame(). The TWAI call is non-blocking
  // (wait=0). The sequence re-check below catches a gear-relevant frame read
  // after the first check. The remaining window is only a frame that is still
  // in the driver queue at this exact instant; no other task is paused, so
  // 0x331/EAP restore timing is untouched.
  esp_err_t txResult = ESP_OK;
  if (sendNow &&
      albert_gear_rt::gearShiftRxPendingSnapshot() == 0 &&
      albert_gear_rt::gearShiftRxReadPendingSnapshot() == 0 &&
      albert_gear_rt::gearShiftRxSeqSnapshot() == rxSeqAtStart) {
    txResult = p4CanSendFrame(&frame);
    if (txResult == ESP_OK) {
      __atomic_add_fetch(&albert_gear_rt::gGearCommitSent, 1, __ATOMIC_RELAXED);
    }
  } else if (sendNow) {
    __atomic_add_fetch(&albert_gear_rt::gGearCommitSeqAbort, 1, __ATOMIC_RELAXED);
    albert_gear_rt::gController.abortPending(albert_gear::BlockReason::Suspended);
    sendNow = false;
  }
  albert_gear_rt::gController.setTxInFlight(false);
  if (sendNow && txResult != ESP_OK) {
    albert_gear_rt::gController.notifyTxSendFailed(nowMs);
  }
  albert_gear_rt::gearRxDrainLocked();
  portEXIT_CRITICAL(&albert_gear_rt::gGearMux);

  xSemaphoreGive(canTxBarrierMutex);
}

static inline void gearShiftTask(void* param) {
  (void)param;
  TickType_t lastWake = xTaskGetTickCount();
  for (;;) {
    gearShiftServiceTick();
    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(10));
  }
}

static inline void gearShiftSnapshot(albert_gear::Config& outCfg,
                                     albert_gear::StatusSnapshot& outStats,
                                     bool& outNvsError,
                                     uint32_t& outRev) {
  const uint32_t nowMs = static_cast<uint32_t>(millis());
  portENTER_CRITICAL(&albert_gear_rt::gGearMux);
  // Local Web edits merge against the latest accepted config, including a
  // config that is persisted but still waiting for the next service tick.
  outCfg = albert_gear_rt::gPendingConfigValid ? albert_gear_rt::gPendingConfig
                                               : albert_gear_rt::gController.config();
  outStats = albert_gear_rt::gController.snapshot(nowMs);
  outNvsError = albert_gear_rt::gearNvsErrorLoad();
  outRev = albert_gear_rt::gConfigRevision;
  portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
}

static inline bool gearShiftApplyAndSaveConfig(const albert_gear::Config& candidate) {
  albert_gear::Config normalized = candidate;
  albert_gear::sanitizeConfig(normalized);
  const bool disabling = !normalized.enabled;
  if (disabling) {
    // A disable request must stop the controller even if NVS is unavailable.
    gearShiftDisableRuntimeNow();
  }
  if (!albert_gear_rt::persistConfigToNvs(normalized)) {
    if (!disabling) {
      // Fail closed: never leave an old enabled runtime running after a failed
      // persistence request.
      gearShiftDisableRuntimeNow();
    }
    // Remove the blob for both enable and disable failures. Otherwise an old
    // enabled value can be read back after a reboot even though this boot
    // returned HTTP 500 and stopped the runtime.
    gearShiftRemoveStoredConfigBestEffort();
    return false;
  }
  // Serialize the publication with the TX service so a Web disable cannot
  // change the config in the middle of tick()/p4CanSendFrame().
  if (!canTxBarrierMutex) {
    portENTER_CRITICAL(&albert_gear_rt::gGearMux);
    albert_gear_rt::gController.setConfig(normalized);
    albert_gear_rt::gPendingConfigValid = false;
    ++albert_gear_rt::gConfigRevision;
    portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
    return true;
  }
  if (xSemaphoreTake(canTxBarrierMutex, pdMS_TO_TICKS(50)) != pdTRUE) {
    // NVS already holds the new value. Publish it on the next service tick
    // instead of returning a failure that would leave NVS and RAM split.
    portENTER_CRITICAL(&albert_gear_rt::gGearMux);
    albert_gear_rt::gPendingConfig = normalized;
    albert_gear_rt::gPendingConfigValid = true;
    portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
    return true;
  }
  portENTER_CRITICAL(&albert_gear_rt::gGearMux);
  albert_gear_rt::gController.setConfig(normalized);
  albert_gear_rt::gPendingConfigValid = false;
  ++albert_gear_rt::gConfigRevision;
  portEXIT_CRITICAL(&albert_gear_rt::gGearMux);
  xSemaphoreGive(canTxBarrierMutex);
  return true;
}
