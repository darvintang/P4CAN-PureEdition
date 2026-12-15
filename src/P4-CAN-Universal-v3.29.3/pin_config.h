#pragma once
// P4 + ESP32 Wi-Fi 从机（板载走线取自可用的参考固件：CLK18/CMD19/D0 14/
// D1 15/D2 16/D3 17，复位 54，由 ESP-Hosted 库按主机时序驱动）。
// 注意：9/10/8/7/14/13 是 Wi-Fi 从机芯片侧的固定 SDIO 编号，不是 P4 侧的
// GPIO 编号；P4 这边必须照板子的实际走线来写。

// 机型开关：1 = C5（上游说明：C5 不接/不驱动 GPIO6）；0 = C6
#ifndef HOSTED_SLAVE_IS_C5
#define HOSTED_SLAVE_IS_C5 0
#endif

#if HOSTED_SLAVE_IS_C5
// C5 机型默认：4/5、2/3、26/27（按用户指定顺序）
#define CAN_BODY_TX 4
#define CAN_BODY_RX 5
#define CAN_CHASSIS_TX 2
#define CAN_CHASSIS_RX 3
#define CAN_PARTY_TX 26
#define CAN_PARTY_RX 27
// 板对板排针走线，SDIO 时钟从默认 40 MHz 降到 20 MHz 留时序余量
#define P4CAN_SDIO_CLK_KHZ 20000
#else
// C6 机型默认：20/21、22/23、26/27
#define CAN_BODY_TX 20
#define CAN_BODY_RX 21
#define CAN_CHASSIS_TX 22
#define CAN_CHASSIS_RX 23
#define CAN_PARTY_TX 26
#define CAN_PARTY_RX 27
// C6 不受影响：不设置该值，保持上游默认 SDIO 时钟
#define P4CAN_SDIO_CLK_KHZ 0
#endif

#define HOSTED_CLK 18
#define HOSTED_CMD 19
#define HOSTED_D0 14
#define HOSTED_D1 15
#define HOSTED_D2 16
#define HOSTED_D3 17
#define HOSTED_RESET 54

#if !HOSTED_SLAVE_IS_C5
#define HOSTED_C6_BOOT 6
// 实测：本板 GPIO6 不可被 P4 接管，接管后协处理器不再启动（无热点）。
// 置 0 表示完全不碰 GPIO6（与可用的 11-24 18:06 版行为一致）。
#ifndef HOSTED_C6_BOOT_PREP
#define HOSTED_C6_BOOT_PREP 0
#endif
#endif

#if HOSTED_SLAVE_IS_C5
#define HOSTED_SLAVE_NAME "C6"
#else
#define HOSTED_SLAVE_NAME "C6"
#endif
