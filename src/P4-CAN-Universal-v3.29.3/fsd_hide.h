// ─────────────────────────────────────────────────────────────
// 隐藏 FSD 界面 / 权益等级
//
// 实现依据（2026-12-13）：对 P4can-No-Reboot-v3.29.3-crumb3-rev3-32m-ota.bin
// 做 RISC-V 反汇编还原（IROM 基址 0x40000020），逐条核对如下：
//
//   0x7FF 接收入口 0x4004a524：
//     enabled == 0                        → 返回
//     id >= 0x40000 或 dlc != 8           → 返回
//     rxA++ 后做 250ms 节流 (差值 <= 249)  → skipThrottle++
//     召唤状态 2/3                        → cooldownUntil = now + 30000、skipSummon++
//     冷却未过期 (int32)(now-cd) < 0       → skipSummon++
//     非 P 挡 / 车速无效 / 超 2000ms 未更新 / raw 不在 500..508 → skipContext++
//     TX 队列门禁拒绝                      → skipQueue++
//     data[0] != 2                         → 返回（精确等于 2，不做位掩码）
//     data[5] = (data[5] & 0xE3) | (tier << 2)
//     tier = (grade == 3) ? 3 : 2
//     发送失败 → txFail++；成功 → txA++、lastTier 重新读 grade 后记录
//
//   门禁C 额外条件（0x40010410）：base[46] 有效标志 + (now - base[48]) < 2000ms
//   配置写入 0x4002f2a0：一次 3 字节 blob，命名空间 "fsdhide"、键 "cfg_v1"
//     putBytes 返回长度必须 == 3，成功后才改内存中的三个字节
//   更新接口成功后回整份 stats JSON（200），错误码一律 400
//   错误码：bad-enabled / bad-rewriteGrade / bad-grade / save-failed
//
// 车速换算：raw * 8 - 4000 = 0.01 km/h
//   raw 500 → 0.00 km/h，raw 508 → 0.64 km/h，即"静止"
// ─────────────────────────────────────────────────────────────
#pragma once

#define FSD_HIDE_NS             "fsdhide"
#define FSD_HIDE_KEY_CFG        "cfg_v1"

#define FSD_HIDE_TIER_FSD       3u
#define FSD_HIDE_TIER_EAP       2u
#define FSD_HIDE_THROTTLE_MS    250u
#define FSD_HIDE_COOLDOWN_MS    30000u
#define FSD_HIDE_SPEED_RAW_MIN  500u
#define FSD_HIDE_SPEED_RAW_MAX  508u
#define FSD_HIDE_SPEED_FRESH_MS 2000u

// 配置快照（对应参考固件 cfg_v1 的 3 个字节）
static volatile bool    fsdHideEnabled = false;
static volatile bool    fsdHideRewrite = false;
static volatile uint8_t fsdHideGrade   = FSD_HIDE_TIER_EAP;

// 运行状态（对应参考固件 0x4FF3DB94 结构体）
static volatile uint32_t fsdHideRxA = 0;
static volatile uint32_t fsdHideRxB = 0;
static volatile uint32_t fsdHideTxA = 0;
static volatile uint32_t fsdHideTxB = 0;
static volatile uint32_t fsdHideTxFail = 0;
static volatile uint32_t fsdHideSkipSummon = 0;
static volatile uint32_t fsdHideSkipContext = 0;
static volatile uint32_t fsdHideSkipQueue = 0;
static volatile uint32_t fsdHideSkipThrottle = 0;
static volatile uint32_t fsdHideLastOkMs = 0;
static volatile uint32_t fsdHideCooldownUntil = 0;
static volatile uint32_t fsdHideLastRewriteA = 0;   // 原版 +44：A 总线节流基准
static volatile uint32_t fsdHideLastRewriteB = 0;   // 原版 +48：B 总线节流基准
static volatile uint8_t  fsdHideLastTier = 0;
static volatile uint8_t  fsdHideRaw5 = 0;

// tier 归一：参考固件只认 3 和 2
static inline uint8_t fsdHideTierOf(uint8_t grade) {
  return grade == FSD_HIDE_TIER_FSD ? 3u : 2u;
}

// tier → 0x331 权益码（byte0 低 6 位）
static inline uint8_t fsdHideGradeTo331(uint8_t tier) {
  return tier == FSD_HIDE_TIER_FSD ? 0x1Bu : 0x12u;
}

// ── NVS：一次 3 字节快照 ──────────────────────────────────────
static void fsdHideLoad() {
  uint8_t buf[3] = { 0u, 0u, FSD_HIDE_TIER_EAP };
  bool got = false;
  Preferences p;
  if (p.begin(FSD_HIDE_NS, true)) {
    if (p.getBytesLength(FSD_HIDE_KEY_CFG) == 3u) {
      p.getBytes(FSD_HIDE_KEY_CFG, buf, 3u);
      got = true;
    }
    p.end();
  }
  if (!got) {
    // 老版本三个独立键做一次迁移（旧键存在则沿用）
    Preferences q;
    if (q.begin("features", true)) {
      buf[0] = q.getBool("fsdHideOn", false) ? 1u : 0u;
      buf[1] = q.getBool("fsdHideRw", false) ? 1u : 0u;
      const uint8_t old = q.getUChar("fsdHideGr", FSD_HIDE_TIER_EAP);
      buf[2] = (old == 0x1Bu || old == FSD_HIDE_TIER_FSD) ? FSD_HIDE_TIER_FSD : FSD_HIDE_TIER_EAP;
      q.end();
    }
  }
  if (buf[2] != FSD_HIDE_TIER_FSD && buf[2] != FSD_HIDE_TIER_EAP) buf[2] = FSD_HIDE_TIER_EAP;
  fsdHideEnabled = buf[0] != 0u;
  fsdHideRewrite = buf[1] != 0u;
  fsdHideGrade   = buf[2];
}

static bool fsdHideSave() {
  const uint8_t buf[3] = {
    (uint8_t)(fsdHideEnabled ? 1u : 0u),
    (uint8_t)(fsdHideRewrite ? 1u : 0u),
    fsdHideGrade
  };
  Preferences p;
  if (!p.begin(FSD_HIDE_NS, false)) return false;
  const bool ok = (p.putBytes(FSD_HIDE_KEY_CFG, buf, 3u) == 3u);
  p.end();
  return ok;
}

// 三项一次提交：先写 NVS，成功才改内存（写失败不回滚、不留半新半旧）
static bool fsdHideCommit(bool en, bool rw, uint8_t gr) {
  if (gr != FSD_HIDE_TIER_FSD && gr != FSD_HIDE_TIER_EAP) return false;
  const uint8_t buf[3] = {
    (uint8_t)(en ? 1u : 0u),
    (uint8_t)(rw ? 1u : 0u),
    gr
  };
  Preferences p;
  if (!p.begin(FSD_HIDE_NS, false)) return false;
  const bool ok = (p.putBytes(FSD_HIDE_KEY_CFG, buf, 3u) == 3u);
  p.end();
  if (!ok) return false;          // 落盘失败，运行态保持旧值
  fsdHideEnabled = en;
  fsdHideRewrite = rw;
  fsdHideGrade   = gr;
  return true;
}

// ── 运行时：0x7FF mux2 改写（A/B 双总线）─────────────────────
// 参考固件有两条独立路径：
//   A: 0x4004a524 → rxA(+0)、节流基准 +44、txA(+8)、发送助手 0x4001b052
//   B: 0x40050b88 → rxB(+4)、节流基准 +48、txB(+12)、发送助手 0x4000d8ba
// 两条各自节流、各自计数，只共用 skipThrottle(+28) 与 lastOkMs(+36)。
// bus: 0 = CAN A，1 = CAN B
static void fsdHideObserve7ffRaw(bool extd, bool rtr, uint8_t dlc,
                                 const uint8_t *data, uint8_t bus) {
  if (extd || rtr || dlc != 8u) return;
  if (!fsdHideEnabled) return;

  const uint32_t now = (uint32_t)millis();
  const bool onA = (bus == 0u);

  // 250 ms 节流：每条总线各用各的基准，首帧基准为 0 时也照常参与
  portENTER_CRITICAL(&stateMux);
  if (onA) fsdHideRxA++; else fsdHideRxB++;
  fsdHideRaw5 = data[5];
  const uint32_t lastRw = onA ? fsdHideLastRewriteA : fsdHideLastRewriteB;
  if ((uint32_t)(now - lastRw) < FSD_HIDE_THROTTLE_MS) {
    fsdHideSkipThrottle++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }
  portEXIT_CRITICAL(&stateMux);

  // 召唤 READY/ACTIVE：硬停发并挂 30 秒冷却
  const bool summonActive = gateSummoning || gateAPActive;
  if (summonActive) {
    portENTER_CRITICAL(&stateMux);
    fsdHideCooldownUntil = now + FSD_HIDE_COOLDOWN_MS;
    fsdHideSkipSummon++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }
  // 冷却判断按原版有符号语义：bgez (now - cooldownUntil) 即已到期就放行
  if (fsdHideCooldownUntil != 0u && (int32_t)(now - fsdHideCooldownUntil) < 0) {
    portENTER_CRITICAL(&stateMux);
    fsdHideSkipSummon++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }

  // 工况：P 挡 + 车速有效且新鲜（<2000ms）+ 车速为 0（raw 500..508 → 0.00~0.64 km/h）
  // 原版 base[46] 有效标志、base[48] 时间戳、base[44] 原始值三件套缺一不可
  const bool parked = gateParked;
  const uint16_t raw = nagCtx.vehicleSpeedRaw;
  const unsigned long spdMs = nagCtx.lastVehicleSpeedMs;
  const bool speedFresh = nagCtx.vehicleSpeedValid && spdMs != 0u &&
                          (uint32_t)(now - (uint32_t)spdMs) < FSD_HIDE_SPEED_FRESH_MS;
  const bool speedZero = speedFresh &&
                         raw >= FSD_HIDE_SPEED_RAW_MIN && raw <= FSD_HIDE_SPEED_RAW_MAX;
  if (!parked || !speedZero) {
    portENTER_CRITICAL(&stateMux);
    fsdHideSkipContext++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }

  if (!twaiNonSummonAdmissionOpen()) {
    portENTER_CRITICAL(&stateMux);
    fsdHideSkipQueue++;
    portEXIT_CRITICAL(&stateMux);
    return;
  }

  // 一致快照：一次取值，后面不再读全局
  const uint8_t tier = fsdHideTierOf(fsdHideGrade);

  // mux2 精确判定（参考固件 bne s10,2）
  if (data[0] != 0x02u) return;

  // 改写内容：data[5] 的 bit3..2 换成权益等级，其余位原样保留
  uint8_t d[8];
  memcpy(d, data, 8u);
  d[5] = (uint8_t)((d[5] & 0xE3u) | (uint8_t)((tier & 0x07u) << 2));

  const uint32_t txEpoch = canTxEpochSnapshot();
  bool ok = false;
  if (onA) {
    // A 总线：原生 CAN 发送（原版 0x4001b052，成功判定 = 允许发送 且 返回 0）
    CanFrame cf = {};
    cf.can_id = 0x7FFu;
    cf.can_dlc = 8u;
    memcpy(cf.data, d, 8u);
    cf.bus = p4CanBusA();
    esp_err_t errOut = ESP_FAIL;
    NativeATxResultReason reason = NATIVE_A_TX_EPOCH_MISMATCH;
    const bool admitted = canTxNativeASend(&cf, txEpoch, errOut, &reason);
    ok = admitted && errOut == ESP_OK;
  } else {
    // B 总线：TWAI 发送（原版 0x4000d8ba，成功判定 = 返回 0）
    twai_message_t out = {};
    out.identifier = 0x7FFu;
    out.extd = 0;
    out.rtr = 0;
    out.data_length_code = 8u;
    memcpy(out.data, d, 8u);
    ok = canTxTwaiTransmit(&out, txEpoch) == ESP_OK;
  }

  portENTER_CRITICAL(&stateMux);
  if (ok) {
    if (onA) { fsdHideTxA++; fsdHideLastRewriteA = now; }
    else     { fsdHideTxB++; fsdHideLastRewriteB = now; }
    // 原版成功后重新读一次 grade 再记 lastTier，不沿用门禁前算好的 tier
    fsdHideLastTier = fsdHideTierOf(fsdHideGrade);
    fsdHideLastOkMs = now;
  } else {
    // 原版只有"发出去"和"没发出去"两种，没有超时让位这个分类
    fsdHideTxFail++;
  }
  portEXIT_CRITICAL(&stateMux);
}

// twai 报文入口（CAN B 走这里）
static void fsdHideObserve7ff(const twai_message_t &src, uint8_t bus) {
  fsdHideObserve7ffRaw(src.extd != 0, src.rtr != 0, src.data_length_code, src.data, bus);
}

// 「改写权益等级」关着时保持原来的 0x1B 行为。
static inline uint8_t fsdHideGradeFor331() {
  return fsdHideRewrite ? fsdHideGradeTo331(fsdHideGrade) : 0x1Bu;
}

// ── JSON 状态 ─────────────────────────────────────────────────
static String fsdHideJson() {
  portENTER_CRITICAL(&stateMux);
  const bool en = fsdHideEnabled, rw = fsdHideRewrite;
  const uint8_t gr = fsdHideGrade;
  const uint32_t rxA = fsdHideRxA, rxB = fsdHideRxB;
  const uint32_t txA = fsdHideTxA, txB = fsdHideTxB;
  const uint32_t txFail = fsdHideTxFail;
  const uint32_t skSummon = fsdHideSkipSummon, skCtx = fsdHideSkipContext;
  const uint32_t skQueue = fsdHideSkipQueue, skThrottle = fsdHideSkipThrottle;
  const uint32_t lastOk = fsdHideLastOkMs, cd = fsdHideCooldownUntil;
  const uint8_t lastTier = fsdHideLastTier;
  portEXIT_CRITICAL(&stateMux);

  const uint32_t now = (uint32_t)millis();
  // 原版 0x4002f032：cooldownUntil 非 0 时不算剩余量，直接给 0
  // （0x4002f02e 只判非零，0x4002f034 固定 li a2,0），这里照抄
  (void)cd;

  String j = "{";
  j += "\"enabled\":";        j += en ? "true" : "false";
  j += ",\"rewriteGrade\":";  j += rw ? "true" : "false";
  j += ",\"grade\":";         j += String((int)gr);
  j += ",\"gradeRaw\":";      j += String((int)fsdHideGradeTo331(gr));
  j += ",\"targetTier\":";    j += String((int)fsdHideTierOf(gr));
  j += ",\"rxA\":";           j += String(rxA);
  j += ",\"rxB\":";           j += String(rxB);
  j += ",\"txA\":";           j += String(txA);
  j += ",\"txB\":";           j += String(txB);
  j += ",\"skipSummon\":";    j += String(skSummon);
  j += ",\"skipContext\":";   j += String(skCtx);
  j += ",\"skipQueue\":";     j += String(skQueue);
  j += ",\"skipThrottle\":";  j += String(skThrottle);
  j += ",\"txFail\":";        j += String(txFail);
  j += ",\"lastTier\":";      j += String((int)lastTier);
  j += ",\"lastAgeMs\":";     j += String(lastOk ? (uint32_t)(now - lastOk) : 999999u);
  j += ",\"cooldownRemainingMs\":"; j += "0";
  j += "}";
  return j;
}
