// ─────────────────────────────────────────────────────────────
// EAP 防重启（0x331 缓存补发）
//
// 背景：doInjectTlsscRestore() 只做「车发一帧 0x331 → 我们改一帧补发」的
// 被动旁路；而车机（MCU）只在自己启动时读一次 DAS 配置并锁存。若那一刻
// 总线上还没有被改过的 0x331，车机就锁存「封禁」，必须人工重启车机。
//
// 本模块：把上次成功打补丁的 0x331 载荷缓存到 NVS；只在 P 档（非 AP、非召唤）
// 且原车 0x331 断流超过 2 秒时，开一个 2 分钟窗口：前 5 帧 200 ms 快速种子，
// 之后 20 帧 2 秒保活（到约 41 秒），再 15 帧 5 秒兜底（到约 116 秒），最多 40 帧。
// 车自己开始发 0x331（2 秒内有新鲜帧）就立即让位、窗口暂停；离开 P 档或进入
// AP/召唤立即停止主动补发。
//
// 前提：封禁车辆 + 召唤泊车（TLSSC 恢复）都必须打开；只走 CAN B（chassis）；
// 与普通注入共用 TX 屏障 / 管理员暂停 / USB 被动 / epoch 闸门。
// 默认开启（首次升级落到 NVS，与页面“默认开启”一致），打开/关闭都会持久化，
// 由 setup() 调 eapNrLoad() 在 CAN 任务启动前恢复，重启后保持用户选择。
// ─────────────────────────────────────────────────────────────
#pragma once

#define EAP_NR_NS       "features"   // 与功能设置同一命名空间，重置功能设置会一并清掉
#define EAP_NR_KEY_ON   "eapNrOn"    // 开关本身（跨上电保持）
#define EAP_NR_KEY_HEX  "eapHex"     // 缓存的 0x331 载荷（按实际 DLC 存 hex 字符串）
#define EAP_NR_KEY_DLC  "eapDlc"     // 缓存的 0x331 帧长（实车 6 字节，不能一律按 8 存）
#define EAP_NR_KEY_DEF  "eapNrDefV1" // 「默认开启」一次性迁移标记，避免手动关闭后被默认值顶回

#define EAP_NR_WINDOW_MS      120000u // 每个 P 档会话的主动补发窗口（2 分钟）
#define EAP_NR_STOCK_FRESH_MS  2000u  // 车自己在发：2 秒内有帧就让位
// P 档（非 AP、非召唤）：只做启动种子 + 两段低频保活，不再 10 Hz 连续灌。
#define EAP_NR_PARK_FAST_FRAMES    5u     // 前 5 帧快速种子
#define EAP_NR_PARK_FAST_PERIOD_MS 200u   // 种子间隔 200 ms
#define EAP_NR_PARK_MID_FRAMES     25u    // 第 6–25 帧为中速段（含前 5 帧，共 25 帧）
#define EAP_NR_PARK_MID_PERIOD_MS  2000u  // 中速段 2 秒 1 帧，到约 41 秒
#define EAP_NR_PARK_LATE_PERIOD_MS 5000u  // 第 26–40 帧 5 秒 1 帧，到约 116 秒
#define EAP_NR_PARK_MAX_FRAMES     40u    // 每个 P 档会话最多 40 帧（2 分钟窗口）
#define EAP_NR_BOOT_FRAMES          10u    // 开机最优先补发帧数
#define EAP_NR_BOOT_GAP_MS          20u    // 开机补发帧间隔

static volatile bool eapNrEnabled = false;
static uint8_t eapNrFrame[8] = {};
static volatile uint8_t eapNrFrameLen = 0;
static volatile bool eapNrFrameValid = false;
static volatile bool eapNrPersisted = false;
static volatile uint32_t eapNrStockRx = 0;
static volatile uint32_t eapNrStockMs = 0;
static volatile uint32_t eapNrReplayOk = 0;
static volatile uint32_t eapNrReplayFail = 0;
static volatile uint32_t eapNrReplayBusy = 0;
static volatile uint32_t eapNrReplaySkip = 0;
static volatile uint32_t eapNrLastReplayMs = 0;
static volatile int16_t eapNrLastErr = 0;
static volatile uint32_t eapNrArmedMs = 0;
static volatile uint16_t eapNrBurst = 0;
static volatile uint32_t eapNrBootOk = 0;
static volatile uint32_t eapNrBootFail = 0;
static volatile bool eapNrBootPrimeDone = false;

// ── NVS ───────────────────────────────────────────────────────
static void eapNrLoad() {
  Preferences p;
  bool on = false;
  // 打不开就当“已标记”，避免每次上电反复尝试写 NVS。
  bool defaultMarked = true;
  uint8_t dlc = 8;
  String hex;
  if (p.begin(EAP_NR_NS, true)) {
    on = p.getBool(EAP_NR_KEY_ON, false);
    defaultMarked = p.getUChar(EAP_NR_KEY_DEF, 0u) != 0u;
    dlc = p.getUChar(EAP_NR_KEY_DLC, 8u);
    hex = p.getString(EAP_NR_KEY_HEX, "");
    p.end();
  }
  if (dlc < 1u || dlc > 8u) dlc = 8;
  // 实车 0x331 是 6 字节，长度必须跟着缓存走，否则补发会把 DLC 撑成 8。
  if (hex.length() == (int)(dlc * 2u)) {
    bool ok = true;
    for (uint8_t i = 0; i < dlc; i++) {
      char hi = hex[i * 2], lo = hex[i * 2 + 1];
      auto nib = [](char c) -> int8_t {
        if (c >= '0' && c <= '9') return (int8_t)(c - '0');
        if (c >= 'a' && c <= 'f') return (int8_t)(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return (int8_t)(c - 'A' + 10);
        return -1;
      };
      int8_t a = nib(hi), b = nib(lo);
      if (a < 0 || b < 0) { ok = false; break; }
      eapNrFrame[i] = (uint8_t)((a << 4) | b);
    }
    if (ok) { eapNrFrameLen = dlc; eapNrFrameValid = true; }
  }
  eapNrPersisted = eapNrFrameValid;
  // 默认开启：首次升级（无迁移标记）落到 NVS，之后以用户手动设置为准，
  // 否则用户手动关闭后重启会被默认值覆盖。
  if (!defaultMarked) {
    Preferences pw;
    if (pw.begin(EAP_NR_NS, false)) {
      const size_t w1 = pw.putBool(EAP_NR_KEY_ON, true);
      const size_t w2 = pw.putUChar(EAP_NR_KEY_DEF, 1u);
      pw.end();
      if (w1 > 0 && w2 > 0) on = true;
    }
  }
  eapNrEnabled = on;
}

// ── 开机最优先补发 ───────────────────────────────────────────
// 在 CAN 任务启动前调用：此时 CAN B 已上线，但还没有任何 RX 帧把发送
// 屏障标成 fresh，普通 canTxTwaiTransmit() 会被新鲜度闸门拒绝。这里用
// boot 专用发送路径补 10 帧，抢在车机 MCU 读取 DAS 配置之前把缓存的
// 0x331 放到总线上；之后由 eapNrTick() 接着走 40 帧 P 档窗口。
static void eapNrBootPrime() {
  if (eapNrBootPrimeDone) return;
  eapNrBootPrimeDone = true;
  if (!eapNrEnabled || !eapNrFrameValid) return;
  if (!bannedCar || !tlsscRestoreEnabled) return;
  if (!activeCanBIsChassis()) return;
  if (!twaiReady || canTxAdministrativeHold || canUsbPassive()) return;

  twai_message_t out = {};
  out.identifier = 0x331;
  out.extd = 0;
  out.rtr = 0;
  out.data_length_code = eapNrFrameLen;
  for (uint8_t i = 0; i < eapNrFrameLen; i++) out.data[i] = eapNrFrame[i];

  uint8_t sent = 0;
  for (uint8_t i = 0; i < EAP_NR_BOOT_FRAMES; i++) {
    const esp_err_t err = canTxTwaiBootTransmit(&out, canTxEpochSnapshot());
    eapNrLastErr = (int16_t)err;
    if (err == ESP_OK) {
      eapNrBootOk++;
      sent++;
    } else {
      eapNrBootFail++;
    }
    if ((uint8_t)(i + 1u) < EAP_NR_BOOT_FRAMES) delay(EAP_NR_BOOT_GAP_MS);
  }
  if (sent) {
    const uint32_t now = (uint32_t)millis();
    eapNrArmedMs = now ? now : 1u;
    eapNrBurst = sent;
    eapNrLastReplayMs = now ? now : 1u;
  }
}

// 每个上电周期最多写一次：0x331 计数器每帧都变，逐帧落盘会写废 flash。
static void eapNrPersistFrame() {
  if (eapNrPersisted || !eapNrFrameValid) return;
  const uint8_t n = (eapNrFrameLen >= 1u && eapNrFrameLen <= 8u) ? eapNrFrameLen : 8u;
  char hex[17];
  for (uint8_t i = 0; i < n; i++) snprintf(hex + i * 2, 3, "%02X", eapNrFrame[i]);
  hex[n * 2] = '\0';
  Preferences p;
  if (!p.begin(EAP_NR_NS, false)) return;
  const size_t a = p.putString(EAP_NR_KEY_HEX, hex);
  const size_t b = p.putUChar(EAP_NR_KEY_DLC, n);
  p.end();
  if (a > 0 && b > 0) eapNrPersisted = true;
}

// ── 开关写入：落 NVS，重启后仍是用户选的状态 ─────────────────
static bool eapNrSet(bool on, const char *&note) {
  note = "applied";
  Preferences p;
  if (!p.begin(EAP_NR_NS, false)) { note = "nvs-open-failed"; return false; }
  const size_t n = p.putBool(EAP_NR_KEY_ON, on);
  // 同时写迁移标记：用户手动关掉之后，重启不能再被“默认开启”顶回。
  p.putUChar(EAP_NR_KEY_DEF, 1u);
  p.end();
  if (n == 0) { note = "nvs-write-failed"; return false; }
  eapNrEnabled = on;
  // 打开时重新开窗：刚点开就立刻开始补发，而不是等下一轮上电。
  if (on && eapNrFrameValid && !eapNrPersisted) eapNrPersistFrame();
  eapNrArmedMs = 0;
  eapNrBurst = 0;
  eapNrStockMs = 0;
  return true;
}

// ── 车端 0x331 观察：记录「车确实在自己发」，并缓存补丁后的载荷 ──
// 开关关着也缓存（只写 RAM），否则用户第一次打开时会白等一轮上电。
static void eapNrObserve331(const twai_message_t &f) {
  if (f.extd || f.rtr || f.data_length_code < 1) return;
  eapNrStockRx++;
  eapNrStockMs = (uint32_t)millis();
  uint8_t patched[8] = {};
  const uint8_t n = f.data_length_code > 8 ? 8 : f.data_length_code;
  for (uint8_t i = 0; i < n; i++) patched[i] = f.data[i];
  patched[0] = (uint8_t)((patched[0] & 0xC0U) | 0x1BU);
  bool changed = (eapNrFrameLen != n) || !eapNrFrameValid;
  for (uint8_t i = 0; i < n && !changed; i++)
    if (eapNrFrame[i] != patched[i]) changed = true;
  if (changed) {
    for (uint8_t i = 0; i < n; i++) eapNrFrame[i] = patched[i];
    eapNrFrameLen = n;
    eapNrFrameValid = true;
    if (eapNrEnabled) eapNrPersistFrame();
  }
}

// ── 主动补发：只在 P 档、非 AP、非召唤时工作 ──────────────────
// 由 CAN 监督任务每 100ms 调用。进入 P 档才开窗；离开 P 档立即暂停。
static void eapNrTick() {
  if (!eapNrEnabled) return;
  if (!bannedCar || !tlsscRestoreEnabled) return;
  if (!activeCanBIsChassis()) return;
  if (!twaiReady || canTxAdministrativeHold || canUsbPassive()) return;

  const uint32_t now = (uint32_t)millis();
  const bool parkedIdle = tlsscParkedIdleNow();
  if (!parkedIdle) {
    // 非 P 档 / AP / 召唤：主动补发停止，窗口清零；下次 P 档重新开窗。
    eapNrArmedMs = 0;
    return;
  }
  // 原车 0x331 新鲜：被动读改重发已经在工作，主动补发让位，窗口暂停不计时。
  const bool stockFresh = eapNrStockMs &&
      (uint32_t)(now - eapNrStockMs) < EAP_NR_STOCK_FRESH_MS;
  if (stockFresh) {
    eapNrArmedMs = 0;
    eapNrBurst = 0;
    eapNrLastReplayMs = 0;
    return;
  }
  if (eapNrArmedMs == 0) {
    // 原车 0x331 断流超过 2 秒，才算进入“需要主动种子”的窗口。
    eapNrArmedMs = now ? now : 1u;
    eapNrBurst = 0;
    eapNrLastReplayMs = 0;
  }
  if ((uint32_t)(now - eapNrArmedMs) > EAP_NR_WINDOW_MS) return;
  if (eapNrBurst >= EAP_NR_PARK_MAX_FRAMES) return;
  if (!eapNrFrameValid) { eapNrReplaySkip++; return; }
  const uint32_t period = eapNrBurst < EAP_NR_PARK_FAST_FRAMES
      ? EAP_NR_PARK_FAST_PERIOD_MS
      : (eapNrBurst < EAP_NR_PARK_MID_FRAMES
          ? EAP_NR_PARK_MID_PERIOD_MS
          : EAP_NR_PARK_LATE_PERIOD_MS);
  if (eapNrLastReplayMs && (uint32_t)(now - eapNrLastReplayMs) < period) return;

  twai_message_t out = {};
  out.identifier = 0x331;
  out.extd = 0;
  out.rtr = 0;
  out.data_length_code = eapNrFrameLen;
  for (uint8_t i = 0; i < eapNrFrameLen; i++) out.data[i] = eapNrFrame[i];

  const uint32_t epoch = canTxEpochSnapshot();
  const esp_err_t err = canTxTwaiTransmit(&out, epoch);
  eapNrLastErr = (int16_t)err;
  if (err == ESP_ERR_TIMEOUT) {
    // 屏障被别的注入短暂占用：本周期让位，不推进节流、不计 burst。
    eapNrReplayBusy++;
    return;
  }
  eapNrLastReplayMs = now ? now : 1u;
  eapNrBurst++;
  if (err == ESP_OK) eapNrReplayOk++;
  else eapNrReplayFail++;
}

static const char *eapNrErrName() {
  switch ((uint16_t)eapNrLastErr) {
    case 0: return "OK";
    case 0x107: return "TX-busy";
    case 0x103: return "gate-closed";
    case 0x10B: return "send-failed";
    default: return "other";
  }
}

static String eapNrJson() {
  String j;
  j.reserve(460);
  const bool parkIdle = tlsscParkedIdleNow();
  const uint32_t now = (uint32_t)millis();
  const bool stockFresh = eapNrStockMs &&
      (uint32_t)(now - eapNrStockMs) < EAP_NR_STOCK_FRESH_MS;
  j += "{\"enabled\":";  j += eapNrEnabled ? "true" : "false";
  j += ",\"prereq\":";   j += (bannedCar && tlsscRestoreEnabled) ? "true" : "false";
  j += ",\"banned\":";   j += bannedCar ? "true" : "false";
  j += ",\"restore\":";  j += tlsscRestoreEnabled ? "true" : "false";
  j += ",\"parkIdle\":"; j += parkIdle ? "true" : "false";
  j += ",\"stockFresh\":"; j += stockFresh ? "true" : "false";
  j += ",\"frameLimit\":"; j += String((unsigned)(parkIdle ? EAP_NR_PARK_MAX_FRAMES : 0u));
  j += ",\"windowLimitMs\":"; j += String((unsigned long)EAP_NR_WINDOW_MS);
  j += ",\"cacheValid\":"; j += eapNrFrameValid ? "true" : "false";
  j += ",\"cacheHex\":\"";
  if (eapNrFrameValid) {
    for (uint8_t i = 0; i < eapNrFrameLen; i++) {
      char b[3]; snprintf(b, sizeof(b), "%02X", eapNrFrame[i]); j += b;
    }
  }
  j += "\",\"stockRx\":";    j += String((unsigned long)eapNrStockRx);
  j += ",\"bootOk\":";      j += String((unsigned long)eapNrBootOk);
  j += ",\"bootFail\":";    j += String((unsigned long)eapNrBootFail);
  j += ",\"bootPrimeDone\":"; j += eapNrBootPrimeDone ? "true" : "false";
  j += ",\"replayOk\":";     j += String((unsigned long)eapNrReplayOk);
  j += ",\"replayFail\":";   j += String((unsigned long)eapNrReplayFail);
  j += ",\"replayBusy\":";   j += String((unsigned long)eapNrReplayBusy);
  j += ",\"replaySkip\":";   j += String((unsigned long)eapNrReplaySkip);
  j += ",\"burst\":";        j += String((unsigned)eapNrBurst);
  j += ",\"lastErrName\":\""; j += eapNrErrName();
  j += "\",\"windowLeftMs\":";
  if (!parkIdle || stockFresh || eapNrArmedMs == 0) j += "0";
  else {
    const uint32_t used = now - eapNrArmedMs;
    j += String((unsigned long)(used > EAP_NR_WINDOW_MS ? 0 : (EAP_NR_WINDOW_MS - used)));
  }
  j += "}";
  return j;
}
