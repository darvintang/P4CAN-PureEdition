#pragma once
// ---------------------------------------------------------------------------
// 0x3C2 (VCLEFT_SWITCH) 多写者位覆盖缓存
// ---------------------------------------------------------------------------
// 同一张 0x3C2 MUX1 帧上现在有两个模块各写自己那几位，而且都是
// 「缓存原车最新帧 -> 改自己那几位 -> 整帧发出」：
//
//   转向注入   vehicle_logic.h : d3 bit7..6 左按钮, d5 bit5..4 右按钮
//   灯光组合爆闪 lighting_runtime.h : d0 bit0..1 mux, d0 bit3 后雾灯,
//                                     d5 bit7..6 远光请求
//
// 谁后发，谁的模板里对方的位就是原车旧值（=0），等于把对方刚置的位清回 0。
// 典型现象：打转向灯的三秒里开前后同帧爆闪，转向被灯光帧抹掉；
// 或爆闪两秒里打转向，远光请求被转向帧抹掉。
//
// 这里只做一件事：记住「我方已经写进 0x3C2 的位」，两边发帧前互相合并。
//
// 约定：
//   * 临界区只做几字段赋值/整结构复制，绝不持锁做 CAN 发送。
//   * 左右转向各自独立有效标记：一侧没在动作时不要碰它的位，模板原样透传。
//   * 动作结束后必须清有效标记，否则最后一档状态会粘在后续帧上。

#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

struct VcLeftSwitchOverlay {
    bool leftActive;      // d3 bit7..6 目前是我方写的
    uint8_t leftButton;   // 0..3, VCLEFT_SWITCH_SNA/OFF/ON
    bool rightActive;     // d5 bit5..4 目前是我方写的
    uint8_t rightButton;  // 0..3
    bool lightActive;     // d0 bit3 / d5 bit7..6 目前是我方写的
    bool rearFogOn;       // d0 bit3 = 1
    bool highBeamOn;      // d5[7:6] = 0b10
};

static portMUX_TYPE vcLeftOverlayMux = portMUX_INITIALIZER_UNLOCKED;
static VcLeftSwitchOverlay vcLeftOverlayState = {};

static inline void vcLeftOverlaySetLeft(bool active, uint8_t state) {
    portENTER_CRITICAL(&vcLeftOverlayMux);
    vcLeftOverlayState.leftActive = active;
    vcLeftOverlayState.leftButton = (uint8_t)(state & 0x03u);
    portEXIT_CRITICAL(&vcLeftOverlayMux);
}

static inline void vcLeftOverlaySetRight(bool active, uint8_t state) {
    portENTER_CRITICAL(&vcLeftOverlayMux);
    vcLeftOverlayState.rightActive = active;
    vcLeftOverlayState.rightButton = (uint8_t)(state & 0x03u);
    portEXIT_CRITICAL(&vcLeftOverlayMux);
}

static inline void vcLeftOverlaySetLight(bool active, bool rearOn, bool highBeamOn) {
    portENTER_CRITICAL(&vcLeftOverlayMux);
    vcLeftOverlayState.lightActive = active;
    vcLeftOverlayState.rearFogOn = rearOn;
    vcLeftOverlayState.highBeamOn = highBeamOn;
    portEXIT_CRITICAL(&vcLeftOverlayMux);
}

static inline VcLeftSwitchOverlay vcLeftOverlaySnapshot() {
    VcLeftSwitchOverlay copy;
    portENTER_CRITICAL(&vcLeftOverlayMux);
    copy = vcLeftOverlayState;
    portEXIT_CRITICAL(&vcLeftOverlayMux);
    return copy;
}

// 组合爆闪帧用：把转向模块当前按住/松开的按钮位并进来。
// 位掩码与 auto_blinker_pure.h 一致：
//   d3 bit7..6 左按钮 (& 0x3F)
//   d5 bit5..4 右按钮 (& 0xCF)
// 只碰这两位，d0 的 mux / 后雾灯由爆闪帧自己组帧写，d5 的远光位也不在这里动。
static inline void vcLeftOverlayApplyTurnButtons(uint8_t data[8],
                                                 const VcLeftSwitchOverlay &o) {
    if (!data) return;
    if (o.leftActive)
        data[3] = (uint8_t)((data[3] & 0x3Fu) | ((o.leftButton & 0x03u) << 6));
    if (o.rightActive)
        data[5] = (uint8_t)((data[5] & 0xCFu) | ((o.rightButton & 0x03u) << 4));
}

// 转向注入帧用：只把远光请求位并进来（d5 bit7..6, 0b10 = 亮）。
// 故意不合并 d0 bit3 后雾灯：那一位是「按钮按一下」语义，转向帧顺手带上
// 会被车端当成一次额外按键，可能把后雾灯误开或误关。远光是「按住才请求」
// 的字段，合进来只影响灯亮不亮，不改变任何开关状态。
static inline void vcLeftOverlayApplyHighBeam(uint8_t data[8],
                                              const VcLeftSwitchOverlay &o) {
    if (!data) return;
    if (o.lightActive)
        data[5] = (uint8_t)((data[5] & 0x3Fu) | (o.highBeamOn ? 0x80u : 0u));
}
