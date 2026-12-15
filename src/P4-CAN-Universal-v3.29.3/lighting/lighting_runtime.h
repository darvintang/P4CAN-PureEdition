#pragma once
#include "lighting_reference_pure.h"
#include "../auto_blinker_pure.h"
#include "../tesla_can_fields_pure.h"
#include "../vc_left_overlay.h"

// ─────────────────────────────────────────────────────────────
// 灯光功能：四项整页移植（参考 feifan_lighting.h / v3.35.6）
//   1) AP 强制远光    0x3E9 DAS 决策位，PUSH 上升沿切换
//   2) 脉冲前大灯     0x249 PULL 方波，70 ms；三连拉启动、再拉停止
//   3) 后雾灯爆闪     0x273 d2 bit7，20 次 ×100 ms；手势或页面触发
//   4) 脉冲刹车灯     0x145 / 0x39D -> 0x3E9 d2 bit6
// 所有发送共用 canTxBarrierMutex / epoch / 管理员挂起 / USB 被动闸门。
// NVS：features / lighting，bit0 AP、bit1..2 刹车档、bit7 脉冲开关。
// ─────────────────────────────────────────────────────────────

struct LightingTemplate {
  bool valid = false, sent = false;
  uint32_t ms = 0, sentMs = 0;
  uint8_t data[8] = {}, last[8] = {}, counter = 0;
};

struct LightingRuntime {
  uint32_t epoch = 0;
  LightingTemplate stalk, body, vehicle;
  LightingAp1RunPure run = {};
  LightingAp1PushPure train = {};
  LightingDynHighPure dynamic = {};
  LightingBrakeSignalPure brake[2] = {};
  bool brakeSeen[2] = {}; uint32_t brakeMs[2] = {};
  uint8_t prevPush = 0, prevStalkDir = 0, prevFogButton = 0;
  uint32_t carPushMs = 0, beam5Ms = 0, beam6Ms = 0;
  uint8_t beam5 = 0, beamD4 = 0, beam6 = 3;
  bool dynSent = false;
  uint32_t lastBodyAttempt = 0, lastStalkAttempt = 0;
  LightingHs2Pure hs2 = {};
  LightingHsTriplePullPure hsGesture = {};
  LightingHornFlashPure horn = {};   // 鸣笛爆闪：按喇叭联动远光
  uint32_t hs2LastTxMs = 0;
  // 脉冲远光手势：唯一输入是 BODY 0x249 的 PULL 上升沿（详见 observe 里的注释）。
  bool fogBurst = false;
  uint8_t fogEdge = 0;
  uint32_t fogNextMs = 0;
  // 0x3C2 MUX1 模板：后雾灯与远光合帧发送时以它为底，只叠加两个请求位。
  LightingTemplate vcLeft;
  // 本次爆闪由哪条通路触发：1 = 0x249 左拨杆，2 = 0x3C2 方向盘远光键。
  // 输出必须回到触发它的那条通路：无杆车只认 0x3C2，有杆车只认 0x249。
  uint8_t hsSrc = 0;      // 爆闪来源：1=0x249 拨杆，2=0x3C2 按钮
  uint8_t apHbSrc = 0;    // 强制远光来源：1=0x249 推拨杆，2=0x3C2 长按
  bool apHbWasBeam = false;  // 上一拍强制远光是否在请求，关的时候要补一帧清零
  // 前后同帧爆闪状态
  bool comboBurst = false;
  uint8_t comboMode = 0;        // LIGHTING_COMBO_MODE_*
  uint8_t comboEdges = 0;       // 剩余电平边沿
  bool comboLevel = false;      // 当前电平（true = 亮）
  uint32_t comboNextMs = 0;
  uint32_t comboLastMs = 0;
  uint8_t comboDoneCount = 0;   // 已完成次数，仅用于状态回报
  // 0x3E3 VCRIGHT_rearFogLightStatus feedback (BODY, RX only).
  // 无拨杆（焕新款）方向盘远光键：上一次电平、最后一次边沿、0x3E9 爆闪最后发送时刻
  bool prevHbBtn = false;
  uint32_t hbBtnMs = 0;
  // 长按判定：按住满 1.5 秒切一次强制远光；本次按住只切一次，松开复位。
  uint32_t hbDownMs = 0;
  bool hbLongFired = false;
  uint32_t hs3e9LastMs = 0;
  bool hs2WasRun = false;   // 上一拍是否在闪（用于抓「刚停」的那一刻）
  bool hs3e9Release = false; // 无拨杆停闪后补发一帧「灭」，避免停在亮的那半拍
  bool hs3e9Level = false;  // 上一次已经发出去的电平
  bool lastHornPullSent = false; // 上一次经 0x249 发出去的喇叭电平
  bool horn3e9Sent = false;      // 无拨杆款：上一次在 0x3E9 里写过喇叭电平
  // 无拨杆款 0x3E9 是否还在「请求远光」状态。停闪时要靠它补一帧关，
  // 否则 0x3E9 上最后写的那个「亮」会一直留着（参考固件 v3.35.3 的收尾方式）。
  bool hs3e9WasSent = false;
  uint8_t fogLamp = LIGHTING_3E3_SNA;
  uint32_t fogLampMs = 0;
};

static portMUX_TYPE lightingSettingsMux = portMUX_INITIALIZER_UNLOCKED;
static LightingRuntime lightingState;
static bool lightingPermission = false;   // apForcedHighBeam
static bool lightingStrobe = false;       // highBeamStrobe
static bool lightingHornFlash = false;    // hornFlash：鸣笛爆闪
// 近光跟随爆闪（照参考固件 v3.35.3）：闪远光时让近光一起亮灭，
// 落到 0x3E9 d0[1:0] 和 0x3C2 d6 bit4 两处。默认关，行为与旧固件一致。
static bool lightingLowBeamFollowStrobe = false;
static bool lightingRearFogStrobe = false; // 后雾灯手势爆闪：按住右滚轮 + 左滚轮下滚，闪 20 次
// 脉冲远光固定走 0x249 一条路：焕新款无拨杆的方向盘远光键在车端同样落成
// 0x249 的 PULL 帧，所以「有杆 / 无杆」不需要选、也不该分流。此变量只为
// 旧页面和旧 NVS 兼容保留，运行时恒为 1。
static uint8_t lightingHsSource = 1;
// 无拨杆车：方向盘远光键按住满这么久，切一次 AP 强制远光（再按住又会切回来）。
// 2026-12-15 按参考固件（v3.35.3）改成 1.5 秒：那边单次长按 1500 ms 就锁存，
// 2.5 秒在实车上要按太久，和「连按三下爆闪」放一起也容易分不清。
// 长按到达阈值后本次按住不再计入三连，所以两套手势不会互相误触发。
static constexpr uint32_t LIGHTING_AP_HB_LONGPRESS_MS = 1500u;
// 脉冲远光的半周期（ms）：50 / 70 可选，70 是原本的固定值。
// 2026-12-09 删除 100 ms 慢档：实车没反应。
static uint16_t lightingHsHalfMs = LIGHTING_HS2_HOLD_MS;
static uint8_t lightingBrakeMode = 0;
static uint32_t lightingTxOk = 0, lightingTxFail = 0, lightingTxSkip = 0;

static bool lightingApSnapshot(uint32_t now) {
  portENTER_CRITICAL(&stateMux);
  const bool ap = gateAPActive, valid = dasAutopilotStateValid;
  const uint8_t state = dasAutopilotState4;
  const uint32_t ms = lastDASStatusMillis;
  portEXIT_CRITICAL(&stateMux);
  return valid && ms != 0u && lightingApGateActivePure(ap, valid, state, ms, now);
}

static void lightingSettingsLoad() {
  Preferences p; uint32_t raw = 0; uint32_t raw2 = 0;
  if (p.begin("features", true)) {
    raw = p.getUInt("lighting", 0);
    // 第二个键专放脉冲远光的速度，老键的 bit 位已经用满（bit6 只剩一位）。
    raw2 = p.getUInt("lighting2", 0);
    p.end();
  }
  // 旧版 bit3 是已删除的「关闭自动雨刮」，读到就清掉，避免残留配置。
  if (raw & 0x08u) {
    Preferences pw;
    if (pw.begin("features", false)) {
      pw.putUInt("lighting", raw & ~0x08u);
      pw.end();
    }
    raw &= ~0x08u;
  }
  lightingPermission = (raw & 0x01u) != 0u;
  lightingBrakeMode = (uint8_t)((raw >> 1) & 0x03u);
  if (lightingBrakeMode > 2u) lightingBrakeMode = 0;
  lightingStrobe = (raw & 0x80u) != 0u;
  // bit6：鸣笛爆闪。旧固件这一位是 0，默认关，行为不变。
  lightingHornFlash = (raw & 0x40u) != 0u;
  // bit4..5 原先是「脉冲远光触发方式」，现已取消选择：爆闪固定走 0x249，
  // 这里不再回读，避免旧配置里存过的「无拨杆」把主通路关掉。
  // 后雾灯手势爆闪的总开关放在 lighting2 的 bit16（旧固件这里是 0；任何非 0 都当开）。
  lightingRearFogStrobe = ((raw2 >> 24) == 0xA5u) && (((raw2 >> 16) & 0x07u) != 0u);
  // bit20：近光跟随爆闪（参考固件 v3.35.3 的选项）。旧固件这里是 0，默认关。
  lightingLowBeamFollowStrobe = ((raw2 >> 24) == 0xA5u) && ((raw2 & 0x100000u) != 0u);
  // lighting2：高字节 0xA5 是格式标记，低 16 位才是半周期毫秒。
  // 旧写法把 0x100 标记塞在同一 16 位里，读侧会把 70 读成 326 再退回 70，
  // 结果任何速度都存不住；这里按新格式读，旧格式（无 0xA5）宽容当裸值。
  const uint32_t halfRaw = ((raw2 >> 24) == 0xA5u) ? (raw2 & 0xFFFFu) : raw2;
  const uint16_t half = (uint16_t)halfRaw;
  lightingHsHalfMs = (half >= LIGHTING_HS2_MIN_HALF_MS && half <= LIGHTING_HS2_MAX_HALF_MS)
      ? half : (uint16_t)LIGHTING_HS2_HOLD_MS;
}

static bool lightingSettingsSave(bool permission, uint8_t brakeMode, bool strobe,
                                 uint8_t hsSource, uint16_t hsHalfMs, bool hornFlash,
                                 bool rearFogStrobe, bool lowBeamFollow) {
  if (brakeMode > 2u || hsSource > 2u || !canTxBarrierMutex ||
      xSemaphoreTake(canTxBarrierMutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
  const uint32_t value = 0x100u | (permission ? 1u : 0u)
      | ((uint32_t)brakeMode << 1) | (strobe ? 0x80u : 0u)
      | ((uint32_t)hsSource << 4) | (hornFlash ? 0x40u : 0u);
  const uint32_t value2 = 0xA5000000u | (rearFogStrobe ? 0x10000u : 0u)
      | (lowBeamFollow ? 0x100000u : 0u) | (uint32_t)hsHalfMs;
  Preferences p; bool saved = false;
  if (p.begin("features", false)) {
    saved = p.putUInt("lighting", value) == sizeof(uint32_t)
        && p.getUInt("lighting", 0) == value
        && p.putUInt("lighting2", value2) == sizeof(uint32_t)
        && p.getUInt("lighting2", 0) == value2;
    p.end();
  }
  if (saved) {
    portENTER_CRITICAL(&lightingSettingsMux);
    if (!permission) { lightingState.run = {}; lightingState.train = {}; }
    if (!strobe) {
      lightingHs2ResetPure(lightingState.hs2);
      lightingHsTriplePullResetPure(lightingState.hsGesture);
      // 关开关时别把「还欠一帧关」的状态抹掉：0x3E9 那边靠 hs3e9WasSent 补关帧，
      // 0x3C2 这边靠 hs3e9Release 补灭帧。清了就等于把灯停在「亮」那拍。
      if (lightingState.hs3e9WasSent) lightingState.hs3e9Release = true;
    }
    if (!hornFlash) {
      lightingHornFlashResetPure(lightingState.horn);
      lightingState.lastHornPullSent = false;
      lightingState.horn3e9Sent = false;
    }
    if (brakeMode != lightingBrakeMode) lightingDynHighResetPure(lightingState.dynamic);
    if (!rearFogStrobe) {
      // 关掉就把还没闪完的那一段停掉
      lightingState.fogBurst = false; lightingState.fogEdge = 0;
    }
    if (hsSource != lightingHsSource) {
      lightingState.hs3e9Release = false;
      lightingState.hs2WasRun = false;
      lightingState.hs3e9Level = false;
      // 换触发方式就把手势和脉冲都归零，避免换路后残留常亮。
      // 停止后不再补发「灭」帧：参考实现整条爆闪只有亮的半周期，
      // 暗半周期本身就是把 PULL 位清零的同一帧，车端下一轮原生 0x249 会自己回位。
      lightingHs2ResetPure(lightingState.hs2);
      lightingHsTriplePullResetPure(lightingState.hsGesture);
    }
    // 新速度只在下一次点亮时生效：运行中改 halfMs 会撕当前相位
    // （新半周期比已过去的短就立刻翻相，比已过去的长就多停一拍）。
    lightingPermission = permission; lightingBrakeMode = brakeMode;
    // 触发方式已取消：hsSource 参数只为旧接口兼容，不再写回运行时。
    lightingStrobe = strobe; lightingHornFlash = hornFlash;
    lightingRearFogStrobe = rearFogStrobe;
    lightingLowBeamFollowStrobe = lowBeamFollow;
    lightingHsHalfMs = lightingHs2SanitizeHalfPure(hsHalfMs);
    portEXIT_CRITICAL(&lightingSettingsMux);
  }
  xSemaphoreGive(canTxBarrierMutex);
  return saved;
}

// （脉冲远光的走法判定已删除：整条爆闪只有 0x249 一路，见 observe 里的注释。）

// 这台车有没有左拨杆（0x249）。只看车型配置，不看总线上有没有收到 0x249：
// 无杆车（Juniper / Highland）如果被网关转发过一帧 0x249，用帧判断会把
// 它误认成有杆车，按键通路整段失效，这也是之前无杆款全哑的原因之一。
static inline bool lightingStalkCarNow() {
  return activeTurnSignalVariant == TURN_SIGNAL_STALK;
}

static void lightingObserve(uint8_t bus, uint32_t id, uint8_t dlc, const uint8_t *data,
                            uint32_t epoch, uint32_t ms) {
  if (!data || dlc > 8u || id > 0x7FFu || epoch == 0u) return;
  const bool ap = lightingApSnapshot(ms);
  portENTER_CRITICAL(&lightingSettingsMux);
  auto &s = lightingState;
  if (s.epoch != epoch) { s = LightingRuntime{}; s.epoch = epoch; }

  if (bus == P4_CHASSIS && ((id == LIGHTING_ID_ESP_STATUS && dlc == 8u) ||
                            (id == LIGHTING_ID_IBST_STATUS && dlc == 5u))) {
    const uint8_t i = (id == LIGHTING_ID_ESP_STATUS) ? 0u : 1u;
    s.brake[i] = (i == 0) ? lightingDecodeBrake145Pure(data, dlc)
                          : lightingDecodeBrake39DPure(data, dlc);
    s.brakeMs[i] = ms; s.brakeSeen[i] = true;
  }

  if (bus == P4_BODY) {
    if (id == 0x3F5u && dlc >= 5u) {
      s.beam5 = lightingHighBeamControlStatePure(data);
      s.beamD4 = data[4]; s.beam5Ms = ms;
    }
    if (id == 0x3F6u && dlc >= 1u) {
      s.beam6 = lightingHighBeamLeftStatusPure(data); s.beam6Ms = ms;
    }
    if (id == LIGHTING_ID_REAR_FOG_LAMP && dlc >= 2u) {
      s.fogLamp = lightingRearFogLampStatusPure(data, dlc);
      s.fogLampMs = ms;
    }

    if (id == LIGHTING_ID_LEFTSTALK && dlc == 4u) {
      auto &t = s.stalk;
      const bool echo = t.sent && (uint32_t)(ms - t.sentMs) < LIGHTING_249_SELF_ECHO_MS
          && ((data[1] & 0xF0u) == (t.last[1] & 0xF0u))
          && data[2] == t.last[2] && data[3] == t.last[3];
      const bool checksum = data[0] == leftStalkChecksumPure(data, data[1] & 15u);
      if (!echo && checksum) {
        t.valid = true; t.ms = ms; memcpy(t.data, data, dlc);
        if (s.train.left == 0u) t.counter = data[1] & 15u;

        const uint8_t dir = lightingStalkDirPure(data);
        const bool pullEdge = (dir == LIGHTING_249_HIGH_BEAM_PULL)
                           && (s.prevStalkDir != LIGHTING_249_HIGH_BEAM_PULL);
        s.prevStalkDir = dir;

        // 0x249 是脉冲远光的主通路：参考固件（v3.29.3-nr-wifi9-pollfix）只认这一路，
        // 焕新款的方向盘远光键在车端也会落成这条报文，所以这条永远不能被「车型判成
        // 无拨杆」关掉——关掉就等于整条通路死掉。
        // 唯一输入源：BODY 0x249 的 PULL 上升沿。按下即计，不要求先见过松开。
        // 参考实现（v3.29.3-nr）就是这么计边沿的；多一道「先松开」的门会把首次按键吞掉。
        if (lightingStrobe && pullEdge) {
          s.hsSrc = 1;
          const int8_t act = lightingHsGestureFeedPure(
              s.hsGesture, ms, true, lightingHs2RunningPure(s.hs2), s.hs2.armedAtMs);
          if (act == LIGHTING_HS_ACTION_ARM) lightingHs2ArmAtPure(s.hs2, ms, lightingHsHalfMs);
          else if (act == LIGHTING_HS_ACTION_DISARM) lightingHs2DisarmPure(s.hs2);
        }

        const bool pushEdge = (dir == LIGHTING_249_HIGH_BEAM_PUSH)
                           && (s.prevPush != LIGHTING_249_HIGH_BEAM_PUSH);
        const bool quiet = !t.sent || (uint32_t)(ms - t.sentMs) >= LIGHTING_AP1_TX_QUIET_MS;
        if (pushEdge) s.apHbSrc = 1;
        lightingAp1RunStepPure(s.run, lightingPermission && ap, pushEdge, quiet, ms);
        s.prevPush = dir;
        if (dir == LIGHTING_249_HIGH_BEAM_PUSH) s.carPushMs = ms;
      }
    }

    if (id == LIGHTING_ID_DAS_BODY && dlc == 8u) {
      auto &t = s.body;
      const bool echo = t.sent && (uint32_t)(ms - t.sentMs) < LIGHTING_3E9_SELF_ECHO_MS
          && memcmp(data, t.last, 6) == 0;
      if (!echo && data[7] == teslaAdditiveChecksumPure(LIGHTING_ID_DAS_BODY, data)) {
        t.valid = true; t.ms = ms; memcpy(t.data, data, 8);
        t.counter = data[6] >> 4;
      }
    }

    if (id == LIGHTING_ID_VCLEFT_SWITCH && dlc >= 3u) {
      // 后雾灯手势（只保留这一种）：按住右滚轮 + 左滚轮下滚 = 闪 20 次；上滚 = 立刻停。
      // 判的是瞬时电平，松手就没了；已经在闪就不再重置，否则每帧重启永远闪不动。
      if (lightingRearFogStrobe) {
        const bool fogGesture = lightingRearFogGesturePure(data, true);
        const bool fogCancel = lightingRearFogCancelGesturePure(data, true);
        if (fogGesture) {
          // 车还没发过 0x273 时用固定后备模板，别让功能静默失效。
          if (!s.vehicle.valid) {
            memcpy(s.vehicle.data, LIGHTING_273_FALLBACK,
                   sizeof(LIGHTING_273_FALLBACK));
            s.vehicle.valid = true;
            s.vehicle.ms = ms;
          }
          if (!s.fogBurst) { s.fogBurst = true; s.fogEdge = 0; s.fogNextMs = ms; }
        } else if (fogCancel && s.fogBurst) {
          s.fogBurst = false; s.fogEdge = 0;
        }
      }
      s.prevFogButton = (data[1] >> 4) & 0x03u;
      // 喇叭：0x3C2 MUX0 的 bit2 是 VCLEFT_hornSwitchPressed。
      // 我们发出去的帧都是 MUX1，不会命中这一段，所以不用过滤回显。
      if (dlc == 8u) {
        bool hornMux0 = false;
        const bool hornPressed = lightingVcleftHornPressedPure(data, dlc, hornMux0);
        if (hornMux0)
          lightingHornFlashObservePure(s.horn, lightingHornFlash, hornPressed, true, ms);
      }
      // 只保存 MUX1 槽的原车载荷作为合帧模板。发送时仅改 d0 的 mux 选择位与
      // 后雾灯请求位、d5 的远光请求位，其余字节（含不是校验的 d7）原样透传。
      if (dlc == 8u && (data[LIGHTING_3C2_D0] & 0x03u) == LIGHTING_3C2_MUX1_SLOT) {
        const bool echo = s.vcLeft.sent
            && (uint32_t)(ms - s.vcLeft.sentMs) < 250u
            && memcmp(data, s.vcLeft.last, 8) == 0;
        if (!echo) {
          memcpy(s.vcLeft.data, data, 8);
          s.vcLeft.valid = true;
          s.vcLeft.ms = ms;
        }
      }
      // 无拨杆车：方向盘远光键的状态在 0x3C2 MUX1 的 d5[7:6]，按下等于 0b10。
      // 我们主动请求远光时写的正是 d5 bit7，所以自己发出去的回显必须先剔掉，
      // 否则每一帧都会被当成一次按键，直接自激成常亮。
      // 只有从没见过 0x249 的车（无杆）才读这个按钮槽；有杆车一律不碰，
      // 保证有杆那套三连拉 / 推拨杆跟原来一模一样。
      // 读键和长按计时不受「远光爆闪」开关影响：强制远光单独开着也要能长按切换。
      if (dlc == 8u && !lightingStalkCarNow()
          && (data[LIGHTING_3C2_D0] & 0x03u) == LIGHTING_3C2_MUX1_SLOT) {
        const bool btnEcho = s.vcLeft.sent
            && (uint32_t)(ms - s.vcLeft.sentMs) < 250u
            && memcmp(data, s.vcLeft.last, 8) == 0;
        if (!btnEcho) {
          const bool btn =
              ((uint8_t)(data[LIGHTING_3C2_D5] >> LIGHTING_3C2_HIGH_BEAM_BTN_SHIFT) & 0x03u)
              == LIGHTING_3C2_HIGH_BEAM_BTN_ON;
          const bool edge = btn && !s.prevHbBtn;
          const bool released = !btn && s.prevHbBtn;
          s.prevHbBtn = btn;
          s.hbBtnMs = ms;
          if (edge) {
            s.hbDownMs = ms != 0u ? ms : 1u;
            s.hbLongFired = false;
            s.hsSrc = 2;
          }
          // 按住满 1.5 秒：切一次 AP 强制远光，本次按住不再重复。
          // 长按不计入三连计数，顺手把爆闪手势清零，避免「两短一长」凑成三连。
          if (btn && !s.hbLongFired && s.hbDownMs != 0u
              && (uint32_t)(ms - s.hbDownMs) >= LIGHTING_AP_HB_LONGPRESS_MS) {
            s.hbLongFired = true;
            lightingHsTriplePullResetPure(s.hsGesture);
            if (lightingPermission && ap) {
              lightingAp1RunStepPure(s.run, true, true, true, ms);
              s.apHbSrc = 2;
            }
          }
          // 短按松开才算一次三连计数。按下沿就计数的话，「两短一长」的第三下
          // 会先被当成第三击把爆闪点亮，再走长按开强制远光，两个功能同时开。
          if (released) {
            const uint32_t heldMs = s.hbDownMs != 0u ? (uint32_t)(ms - s.hbDownMs) : 0u;
            if (!s.hbLongFired && heldMs < LIGHTING_AP_HB_LONGPRESS_MS && lightingStrobe) {
              const int8_t act = lightingHsGestureFeedPure(
                  s.hsGesture, ms, true, lightingHs2RunningPure(s.hs2), s.hs2.armedAtMs,
                  LIGHTING_HS_STALKLESS_WINDOW_MS, LIGHTING_HS_STALKLESS_STEP_MS);
              if (act == LIGHTING_HS_ACTION_ARM) lightingHs2ArmAtPure(s.hs2, ms, lightingHsHalfMs);
              else if (act == LIGHTING_HS_ACTION_DISARM) lightingHs2DisarmPure(s.hs2);
            }
            s.hbDownMs = 0;
            s.hbLongFired = false;
          }
        }
      }
      // 0x3C2 MUX1 同时是后雾灯 / 远光合帧模板；按键手势从这个槽取，
      // 有杆车另有 0x249 的 PULL 位，两条互不干扰，谁触发就由谁回发。
    }

    if (id == LIGHTING_ID_VEHICLE_CONTROL && dlc >= 3u) {
      auto &t = s.vehicle;
      t.valid = true; t.ms = ms; memcpy(t.data, data, dlc);
    }
  }
  portEXIT_CRITICAL(&lightingSettingsMux);
}

// 页面「触发」按钮：立即开始一次 20 下后雾灯频闪。
static bool lightingTriggerRearFog() {
  bool ok = false;
  portENTER_CRITICAL(&lightingSettingsMux);
  // 有原车模板就用原车模板；没有则用固定安全模板直接触发，
  // 不再因为「未捕获 0x273」拒绝整个后雾灯频闪功能。
  if (!lightingState.vehicle.valid) {
    memcpy(lightingState.vehicle.data, LIGHTING_273_FALLBACK,
           sizeof(LIGHTING_273_FALLBACK));
    lightingState.vehicle.valid = true;
    lightingState.vehicle.ms = millis();
  }
  lightingState.fogBurst = true; lightingState.fogEdge = 0;
  lightingState.fogNextMs = millis(); ok = true;
  portEXIT_CRITICAL(&lightingSettingsMux);
  return ok;
}

// 前后同帧爆闪：一张 0x3C2 MUX1 帧同时带后雾灯按钮位与远光请求位，
// 两个灯天生同步，不存在两路节拍对不齐的问题。
// mode: LIGHTING_COMBO_MODE_ALL(前后) / _FRONT(仅远光) / _REAR(仅后雾灯)
static bool lightingTriggerCombo(uint8_t mode) {
  if (mode != LIGHTING_COMBO_MODE_ALL && mode != LIGHTING_COMBO_MODE_FRONT
      && mode != LIGHTING_COMBO_MODE_REAR) return false;
  portENTER_CRITICAL(&lightingSettingsMux);
  auto &s = lightingState;
  if (!s.vcLeft.valid) {
    memcpy(s.vcLeft.data, LIGHTING_3C2_MUX1_FALLBACK,
           sizeof(LIGHTING_3C2_MUX1_FALLBACK));
    s.vcLeft.valid = true;
    s.vcLeft.ms = millis();
  }
  s.comboBurst = true;
  s.comboMode = mode;
  s.comboEdges = (uint8_t)(LIGHTING_COMBO_FLASHES * 2u);
  // 起始电平置亮：第 1 个边沿立刻点亮，第 40 个边沿落回熄灭，
  // 结束时灯停在灭的状态，不会留下常亮。
  s.comboLevel = true;
  s.comboNextMs = millis();
  s.comboLastMs = 0u;
  s.comboDoneCount = 0u;
  portEXIT_CRITICAL(&lightingSettingsMux);
  return true;
}

static void lightingStopCombo() {
  portENTER_CRITICAL(&lightingSettingsMux);
  lightingState.comboBurst = false;
  lightingState.comboEdges = 0u;
  lightingState.comboLevel = false;
  portEXIT_CRITICAL(&lightingSettingsMux);
  // 爆闪停了就把「我方灯光位」撤掉，否则最后一档后雾灯/远光会粘在后续转向帧上
  vcLeftOverlaySetLight(false, false, false);
}

static bool lightingComboRunning() {
  portENTER_CRITICAL(&lightingSettingsMux);
  const bool run = lightingState.comboBurst;
  portEXIT_CRITICAL(&lightingSettingsMux);
  return run;
}

static inline uint8_t lighting249Owner(const LightingRuntime &s) {
  return lighting249OwnerPure(lightingHs2RunningPure(s.hs2) || s.horn.active, false, s.train.left != 0u);
}

static void lightingService() {
  const uint32_t now = millis();
  if (!canTxBarrierMutex || xSemaphoreTake(canTxBarrierMutex, 0) != pdTRUE) return;
  const uint32_t epoch = canTxBarrierState.epoch;
  const bool transport = !canTxAdministrativeHold && !canUsbPassive()
      && p4CanAllRunning() && epoch != 0u
      && (P4_BODY != p4CanBusB() || twaiNonSummonAdmissionOpen());
  const bool ap = lightingApSnapshot(now);

  portENTER_CRITICAL(&stateMux);
  const uint8_t gear = gear118Raw; const uint32_t gearMs = gear118Ms;
  portEXIT_CRITICAL(&stateMux);
  portENTER_CRITICAL(&nagCtxMux);
  const bool speedValid = nagCtx.vehicleSpeedValid
      && (uint32_t)(now - nagCtx.lastVehicleSpeedMs) <= 500u;
  const int32_t speed = nagPartySpeedKphX100Pure(nagCtx.vehicleSpeedRaw);
  portEXIT_CRITICAL(&nagCtxMux);
  portENTER_CRITICAL(&blinkAMux);
  const bool blinkerBusy = activeTurn != STALK_IDLE
      || blinkerTxRequestState.pendingDir != 0u;
  portEXIT_CRITICAL(&blinkAMux);

  CanFrame out = {}; out.bus = P4_BODY;
  bool send = false, stalkSend = false, fogSend = false, trainSend = false, vcSend = false;
  bool dynFrame = false;   // 本 tick 发出的帧是否真的带了动态刹车位
  uint8_t counter = 0;
  // 本 tick 是不是组合爆闪帧，以及这一拍的灯位意图；comboEnded 表示该把
  // 共享的「我方灯光位」撤掉了（爆闪跑完 / 被停 / 传输层断了）。
  bool comboFrame = false, comboEnded = false;
  bool comboRearNow = false, comboBeamNow = false;

  portENTER_CRITICAL(&lightingSettingsMux);
  auto &s = lightingState;
  if (s.epoch != epoch) { s = LightingRuntime{}; s.epoch = epoch; comboEnded = true; }
  if (!transport) {
    s.run = {}; s.train = {}; s.dynamic = {}; s.dynSent = false;
    s.hs2 = {}; s.fogBurst = false;
    s.comboBurst = false; s.comboEdges = 0u; s.comboLevel = false;
    comboEnded = true;
  } else {
    // 强制远光不再看车型配置：配置表把焕新款写死成「有杆」本来就是错的。
    // 触发只认两条路——有杆推拨杆（0x249 PULL）、无杆长按远光键（0x3C2），
    // 谁先来就用谁，配置选什么都不影响。
    const bool apHbEligible = lightingPermission && ap;
    lightingAp1RunStepPure(s.run, apHbEligible, false, true, now);
    const bool beam = apHbEligible && s.run.running;
    // 无杆车强制远光从「开」变「关」时（再长按一次、AP 断开、开关关掉），
    // 必须补一帧把 0x3C2 的远光请求位清掉。不清的话车端会一直以为方向盘
    // 远光键还按着，远光撤不掉。
    // 这里不再限定 apHbSrc==2：参考固件（v3.35.3）收尾只看「有没有在闪/在要远光」，
    // 来源是拨杆还是按键它不管；限定来源会让某些触发路径留下的位清不掉。
    if (s.apHbWasBeam && !beam && !lightingStalkCarNow())
      s.hs3e9Release = true;
    s.apHbWasBeam = beam;

    LightingBrakeSignalPure a = {}, b = {};
    if (s.brakeSeen[0] && (uint32_t)(now - s.brakeMs[0]) <= 300u) a = s.brake[0];
    if (s.brakeSeen[1] && (uint32_t)(now - s.brakeMs[1]) <= 300u) b = s.brake[1];
    const auto brake = lightingMergeBrakePure(a, b);
    const bool driveFresh = gearMs != 0u && (uint32_t)(now - gearMs) <= 500u && speedValid;
    const int8_t dynAction = lightingDynHighStepPure(s.dynamic,
        driveFresh ? lightingBrakeMode : 0u,
        brake.brake, brake.hard, gear, driveFresh ? speed : 0);
    const bool requested = s.dynamic.requested;
    const bool dynRelease = dynAction == LIGHTING_DYN_ACT_RELEASE;

    bool fresh = false, lit = false, cancel = false;
    lightingBeamReportPure(now, s.beam6Ms, s.beam6, s.beam5Ms, s.beam5,
        fresh, lit, cancel, s.beamD4, s.beam5Ms != 0u);

    LightingAp1TopupEventPure event = {};
    bool train = false;
    // 有没有拨杆按车型配置判断，不看总线上有没有 0x249：
    // 之前这里写死 true，导致 Juniper / Highland 这类无杆车型的
    // 0x3E9 决策位注入和 0x3C2 按键注入整段被跳过，功能全哑。
    // 定义提前到补推之前：补推也要按车型截断，不能等它算完才判。
    const bool isStalkCar = lightingStalkCarNow();
    // 补推（train）是给 0x249 拨杆通路用的：无杆车根本没有 0x249 模板，
    // 让它跑只会一直占着 249Owner=AP1 这个位置。参考固件（v3.35.3）在这里就按车型截断。
    if (!beam || !isStalkCar) lightingAp1PushResetPure(s.train);
    else if (fresh || s.train.left != 0u)
      train = lightingAp1TopupDuePure(s.train, beam, fresh, lit,
          s.carPushMs != 0u && (uint32_t)(now - s.carPushMs) < 120u,
          s.carPushMs, now, LIGHTING_TOPUP_PROFILE_RETRY, &event);

    // 脉冲远光的输出只有一路：BODY 0x249 左拨杆方波——和能给这版车点灯的
    // 实现完全同构（它的爆闪也只有这一条发送路径）。不写 0x3C2，不写 0x3E9，
    // 停止时也不补发「灭」帧：暗半周期已经是同一帧的 PULL 清零。
    // 开关被关掉就立刻停脉冲。
    if (!lightingStrobe && lightingHs2RunningPure(s.hs2)) lightingHs2DisarmPure(s.hs2);

    const bool hs2Run = lightingHs2RunningPure(s.hs2);
    const bool hs2Level = lightingHs2LevelPure(s.hs2, now);
    // 鸣笛爆闪：逻辑照 v3.35.3 参考实现（70ms 翻相、点一下至少两个来回、松手停）
    const bool hornLevel = lightingHornFlashStepPure(s.horn, lightingHornFlash, now);
    const bool hornActive = s.horn.active;
    // 仲裁顺序同参考实现：手动爆闪 > 鸣笛爆闪 > AP 远光补推
    // 没有 0x249 模板（无杆车）时，鸣笛爆闪改走 0x3C2，这里只管有杆那条。
    const bool hornOwns249 = isStalkCar && s.stalk.valid
        && (hornActive || s.horn.releaseNeeded);
    // 强制远光（无杆车长按开的那种）也要落到 0x3C2 的远光请求位上，
    // 所以没有爆闪 / 鸣笛在跑时，电平直接跟 beam 走。
    const bool flashLevel = hs2Run ? hs2Level : (hornActive ? hornLevel : beam);
    const bool flashActive = hs2Run || hornActive;
    // 无杆车（爆闪或鸣笛）：闪停下的那一拍主动补一帧「灭」，别停在亮的半拍上。
    // 强制远光还开着时不补灭，否则会把长按开出来的远光一起清掉。
    if (s.hs2WasRun && !flashActive && !beam && (s.hsSrc == 2u || !isStalkCar))
      s.hs3e9Release = true;
    s.hs2WasRun = flashActive;
    const bool fogDue = s.fogBurst && now >= s.fogNextMs;
    const bool comboDue = s.comboBurst && s.vcLeft.valid && now >= s.comboNextMs;

    if (comboDue) {
      // 前后同帧爆闪：一帧 0x3C2 MUX1 同时请求后雾灯与远光，两灯天然同步
      send = true;
      out.can_id = LIGHTING_ID_VCLEFT_SWITCH;
      out.can_dlc = 8;
      memcpy(out.data, s.vcLeft.data, 8);
      out.data[LIGHTING_3C2_D0] = (uint8_t)((out.data[LIGHTING_3C2_D0] & ~0x03u)
          | LIGHTING_3C2_MUX1_SLOT);
      const bool wantRear = (s.comboMode == LIGHTING_COMBO_MODE_ALL
          || s.comboMode == LIGHTING_COMBO_MODE_REAR);
      const bool wantFront = (s.comboMode == LIGHTING_COMBO_MODE_ALL
          || s.comboMode == LIGHTING_COMBO_MODE_FRONT);
      const bool level = s.comboLevel;
      const bool rearNow = wantRear && level;
      const bool beamNow = wantFront && level;
      if (rearNow)
        out.data[LIGHTING_3C2_D0] |= LIGHTING_3C2_MUX1_REAR_FOG_MASK;
      else
        out.data[LIGHTING_3C2_D0] &= (uint8_t)~LIGHTING_3C2_MUX1_REAR_FOG_MASK;
      if (beamNow)
        out.data[LIGHTING_3C2_D5] = (uint8_t)((out.data[LIGHTING_3C2_D5]
            & LIGHTING_3C2_HIGH_BEAM_CLEAR_MASK) | LIGHTING_3C2_HIGH_BEAM_SET);
      else
        out.data[LIGHTING_3C2_D5] &= LIGHTING_3C2_HIGH_BEAM_CLEAR_MASK;
      // 转向位不在这里写死：等临界区退出后从共享覆盖里合并，避免抹掉
      // 转向模块正在按住的那一侧
      comboFrame = true;
      comboRearNow = rearNow;
      comboBeamNow = beamNow;
      // d7 不是校验，模板里带什么就原样发什么
      s.comboLevel = !level;
      s.comboNextMs = now + LIGHTING_COMBO_HALF_MS;
      s.comboLastMs = now;
      if (s.comboEdges > 0u) {
        s.comboEdges--;
        if (s.comboEdges == 0u) {
          s.comboBurst = false;
          s.comboLevel = false;
          comboEnded = true;
        }
      }
    } else if (s.hs3e9Release && s.vcLeft.valid
        && (uint32_t)(now - s.vcLeft.ms) <= 1500u
        && (uint32_t)(now - s.lastBodyAttempt) >= 20u) {
      // 无拨杆：闪停后补一帧把 0x3C2 的远光请求位清零，别停在亮的那半拍。
      send = vcSend = true;
      out.can_id = LIGHTING_ID_VCLEFT_SWITCH; out.can_dlc = 8;
      memcpy(out.data, s.vcLeft.data, 8);
      out.data[LIGHTING_3C2_D0] =
          (uint8_t)((out.data[LIGHTING_3C2_D0] & (uint8_t)~0x03u) | LIGHTING_3C2_MUX1_SLOT);
      out.data[LIGHTING_3C2_D5] &= (uint8_t)~LIGHTING_3C2_HIGH_BEAM_SET;
      s.lastBodyAttempt = now;
      s.hs3e9Release = false;
      s.hs3e9Level = false;
      s.horn3e9Sent = false;
    } else if ((!isStalkCar || lightingLowBeamFollowStrobe) && s.body.valid
        && (uint32_t)(now - s.body.ms) <= 1500u
        && (flashActive ? (flashLevel != s.hs3e9Level) : (s.hs3e9WasSent && !beam))
        && (uint32_t)(now - s.hs3e9LastMs) >= 5u) {
      // 无拨杆款：方向盘没有拨杆可拉，0x249 那条路走不通，
      // 直接改 DAS 的 0x3E9 决策位：亮半周期写 d1[4:3]=2，灭半周期写 1，
      // 同时清 d3 的 ahlbOverride，避免自动远光把灯抢回去。
      // 有拨杆车只在「近光跟随」打开时进来（照参考固件 v3.35.3 的 else if 分支）：
      // 0x249 拨杆那条照样发，这里额外发一帧 0x3E9，靠 d0[1:0] 把近光带起来。
      // 停闪之后还要再补一帧「强制远光关」——参考固件（v3.35.3）就是这么收尾的。
      // 少了这一帧，0x3E9 会停在最后那个「亮」的决策上，车端可能一直以为要远光。
      send = true;
      out.can_id = LIGHTING_ID_DAS_BODY; out.can_dlc = 8;
      memcpy(out.data, s.body.data, 8);
      if (flashActive) lightingApplyStrobeDecision3E9Pure(out.data, flashLevel, lightingLowBeamFollowStrobe);
      else lightingApplyApForcedHighBeamPure(out.data, false, true);
      counter = (s.body.counter + 1u) & 15u;
      out.data[6] = (uint8_t)((out.data[6] & 0x0Fu) | (counter << 4));
      out.data[7] = teslaAdditiveChecksumPure(LIGHTING_ID_DAS_BODY, out.data);
      s.hs3e9LastMs = now;
      s.hs3e9Level = flashActive ? flashLevel : false;
      s.hs3e9WasSent = flashActive;
      if (hornActive) { s.horn3e9Sent = true; s.horn.releaseNeeded = false; }
    } else if (((hs2Run && s.hsSrc == 2u) || (hornActive && !isStalkCar)
        || (beam && !isStalkCar && !lit))
        && !blinkerBusy
        && s.vcLeft.valid
        && (uint32_t)(now - s.vcLeft.ms) <= 1500u
        && (uint32_t)(now - s.hs2LastTxMs)
            >= (hs2Run ? lightingHs2HalfPure(s.hs2) : (beam ? 50u : 20u))) {
      // 无拨杆：爆闪与鸣笛爆闪都写 0x3C2 MUX1 的 d5 bit7（远光请求位），
      // 其余字节照原车模板原样透传，d7 不是校验不能重算。
      send = vcSend = true;
      out.can_id = LIGHTING_ID_VCLEFT_SWITCH; out.can_dlc = 8;
      memcpy(out.data, s.vcLeft.data, 8);
      out.data[LIGHTING_3C2_D0] =
          (uint8_t)((out.data[LIGHTING_3C2_D0] & (uint8_t)~0x03u) | LIGHTING_3C2_MUX1_SLOT);
      if (flashLevel) out.data[LIGHTING_3C2_D5] |= LIGHTING_3C2_HIGH_BEAM_SET;
      else out.data[LIGHTING_3C2_D5] &= (uint8_t)~LIGHTING_3C2_HIGH_BEAM_SET;
      // 近光跟随（照参考固件 v3.35.3）：亮半拍把 d6 bit4 也置上，近光跟着闪。
      // 灭半拍不清这一位——模板取的是车端原生帧，本来就不带这个位。
      if (lightingLowBeamFollowStrobe && flashLevel)
        out.data[LIGHTING_3C2_D6] |= LIGHTING_3C2_BOTH_LAMPS_MASK;
      s.hs2LastTxMs = now;
    } else if (hs2Run && s.hsSrc != 2u && s.stalk.valid
        && (uint32_t)(now - s.stalk.ms) <= 300u
        && (uint32_t)(now - s.hs2LastTxMs) >= lightingHs2HalfPure(s.hs2)) {
      // 有拨杆：手动爆闪走 0x249 PULL 位
      send = stalkSend = true;
      out.can_id = LIGHTING_ID_LEFTSTALK; out.can_dlc = 4;
      memcpy(out.data, s.stalk.data, 4);
      counter = (s.stalk.counter + 1u) & 15u;
      out.data[1] = (uint8_t)((out.data[1] & 0xC0u)
          | (hs2Level ? LIGHTING_249_PULL_BIT : 0u) | counter);
      out.data[0] = leftStalkChecksumPure(out.data, counter);
      s.hs2LastTxMs = now;
    } else if (hornOwns249 && s.stalk.valid
        && (uint32_t)(now - s.stalk.ms) <= 800u
        && ((s.stalk.data[1] >> 4) & 3u) == 0u
        && (s.stalk.data[2] & 15u) == 0u) {
      if (!hornActive && s.horn.releaseNeeded) {
        // 松手：补一帧 PULL 清零，别让车端以为拨杆一直被拉着
        if ((uint32_t)(now - s.hs2LastTxMs) >= 10u) {
          send = stalkSend = true;
          out.can_id = LIGHTING_ID_LEFTSTALK; out.can_dlc = 4;
          memcpy(out.data, s.stalk.data, 4);
          counter = (s.stalk.counter + 1u) & 15u;
          out.data[1] = (uint8_t)((out.data[1] & 0xC0u) | counter);
          out.data[0] = leftStalkChecksumPure(out.data, counter);
          s.hs2LastTxMs = now;
          s.horn.releaseNeeded = false;
          s.lastHornPullSent = false;
        }
      } else if (hornActive && (uint32_t)(now - s.stalk.ms) <= 300u) {
        // 电平一变立刻发，没变就每 20ms 重发同一拍（照参考实现）
        const bool flipped = (hornLevel != s.lastHornPullSent);
        if (flipped || (uint32_t)(now - s.hs2LastTxMs) >= 20u) {
          send = stalkSend = true;
          out.can_id = LIGHTING_ID_LEFTSTALK; out.can_dlc = 4;
          memcpy(out.data, s.stalk.data, 4);
          counter = (s.stalk.counter + 1u) & 15u;
          out.data[1] = (uint8_t)((out.data[1] & 0xC0u)
              | (hornLevel ? LIGHTING_249_PULL_BIT : 0u) | counter);
          out.data[0] = leftStalkChecksumPure(out.data, counter);
          s.hs2LastTxMs = now;
          s.lastHornPullSent = hornLevel;
          s.horn.releaseNeeded = false;
        }
      }
    } else if (fogDue && s.vehicle.valid) {
      send = fogSend = true;
      out.can_id = LIGHTING_ID_VEHICLE_CONTROL; out.can_dlc = 8;
      memcpy(out.data, s.vehicle.data, 8);
      if ((s.fogEdge & 1u) == 0u)
        out.data[LIGHTING_273_D2] |= LIGHTING_273_REAR_FOG_MASK;
      else
        out.data[LIGHTING_273_D2] &= (uint8_t)~LIGHTING_273_REAR_FOG_MASK;
      out.data[LIGHTING_273_D0] = s.vehicle.data[LIGHTING_273_D0];
      s.fogEdge++;
      if (s.fogEdge >= LIGHTING_REAR_FOG_FLASHES * 2u) {
        s.fogBurst = false; s.fogEdge = 0;
      }
      s.fogNextMs = now + LIGHTING_REAR_FOG_HALF_PERIOD_MS;
    } else if (train && activeTurnSignalVariant == TURN_SIGNAL_STALK && !blinkerBusy
        && s.stalk.valid
        && (uint32_t)(now - s.stalk.ms) <= 200u
        && (uint32_t)(now - s.lastStalkAttempt) >= 10u
        && ((s.stalk.data[1] >> 4) & 3u) == 0u
        && (s.stalk.data[2] & 15u) == 0u) {
      send = stalkSend = trainSend = true;
      out.can_id = LIGHTING_ID_LEFTSTALK; out.can_dlc = 4;
      memcpy(out.data, s.stalk.data, 4);
      counter = (s.stalk.counter + 1u) & 15u;
      out.data[1] = (uint8_t)((out.data[1] & 0xC0u) | 0x20u | counter);
      out.data[0] = leftStalkChecksumPure(out.data, counter);
      s.lastStalkAttempt = now;
    } else if (s.body.valid && (uint32_t)(now - s.body.ms) <= 1500u
        && (uint32_t)(now - s.lastBodyAttempt) >= 20u
        && !(hs2Run && lightingHsSource == 2u)
        && (beam || requested || dynRelease || s.dynSent)) {
      send = true;
      out.can_id = LIGHTING_ID_DAS_BODY; out.can_dlc = 8;
      memcpy(out.data, s.body.data, 8);
      if (requested) { lightingApplyDynamicBrakePure(out.data, true); dynFrame = true; }
      else if (dynRelease || s.dynSent) {
        lightingApplyDynamicBrakePure(out.data, false);
        dynFrame = true;
      }
      if (beam) lightingApplyApForcedHighBeamPure(out.data, true, true);
      counter = (s.body.counter + 1u) & 15u;
      out.data[6] = (uint8_t)((out.data[6] & 0x0Fu) | (counter << 4));
      out.data[7] = teslaAdditiveChecksumPure(LIGHTING_ID_DAS_BODY, out.data);
      s.lastBodyAttempt = now;
    }
  }
  portEXIT_CRITICAL(&lightingSettingsMux);

  if (comboFrame) {
    // 先发布本拍灯光意图，再把转向模块当前按住/松开的按钮位并进来。
    // 两边都拿原车模板整帧发，不合并就会互相抹掉对方的位。
    vcLeftOverlaySetLight(true, comboRearNow, comboBeamNow);
    vcLeftOverlayApplyTurnButtons(out.data, vcLeftOverlaySnapshot());
  }

  if (send) {
    const esp_err_t result = p4CanSendFrame(&out);
    portENTER_CRITICAL(&lightingSettingsMux);
    if (result == ESP_OK) {
      lightingTxOk++;
      auto &t = fogSend ? lightingState.vehicle
          : (stalkSend ? lightingState.stalk
                       : (vcSend ? lightingState.vcLeft : lightingState.body));
      t.counter = counter; t.sent = true; t.sentMs = millis();
      memcpy(t.last, out.data, out.can_dlc);
      if (trainSend) lightingAp1PushSentPure(lightingState.train);
      // 只有真的把动态刹车位写进 0x3E9 发出去了，才认这帧是「已同步」。
      // 原来任何非雾灯帧成功都更新，爆闪 / 灯光帧会把释放意图吞掉，
      // 松刹车那一拍正好发别的帧，刹车灯就停止在亮着。
      if (dynFrame) lightingState.dynSent = lightingState.dynamic.requested;
    } else lightingTxFail++;
    portEXIT_CRITICAL(&lightingSettingsMux);
  } else lightingTxSkip++;
  // 最后一帧（灭）发出去之后再撤掉灯光位，别让灯停在亮档粘住
  if (comboEnded) vcLeftOverlaySetLight(false, false, false);
  xSemaphoreGive(canTxBarrierMutex);
}

static void lightingTask(void *) {
  for (;;) { lightingService(); vTaskDelay(pdMS_TO_TICKS(5)); }
}
