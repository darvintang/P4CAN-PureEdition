#pragma once

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp32-hal-periman.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdio.h>

#include "can_gpio.h"

// 只由手动 POST 启动。检测不接管 GPIO、不更改输入使能、不操作 TWAI。
static constexpr unsigned P4_PIN_SCAN_MAX_HITS = 8;

enum class P4CanPinScanState : uint8_t { Idle, Running, Done };
enum class P4CanPinScanStartResult : uint8_t { Accepted, Busy, Failed };

struct P4CanPinScanHit {
  uint8_t pin;
  uint32_t edges;
};

struct P4CanPinScanSnapshot {
  P4CanPinScanState state;
  uint8_t progress;
  char step[80];
  uint8_t hitCount;
  P4CanPinScanHit hits[P4_PIN_SCAN_MAX_HITS];
  bool hasSuggestion;
  P4CanGpioMap suggested;
  uint32_t finishedAtMs;
};

// 锁内只读状态或复制快照；采样、格式化和创建任务都在锁外。
static portMUX_TYPE p4PinScanMux = portMUX_INITIALIZER_UNLOCKED;
static P4CanPinScanSnapshot p4PinScanShared{};

static inline P4CanPinScanSnapshot p4PinScanGetSnapshot() {
  portENTER_CRITICAL(&p4PinScanMux);
  const P4CanPinScanSnapshot s = p4PinScanShared;
  portEXIT_CRITICAL(&p4PinScanMux);
  return s;
}

static inline void p4PinScanPublish(const P4CanPinScanSnapshot &s) {
  portENTER_CRITICAL(&p4PinScanMux);
  p4PinScanShared = s;
  portEXIT_CRITICAL(&p4PinScanMux);
}

static inline bool p4PinScanIsRunning() {
  portENTER_CRITICAL(&p4PinScanMux);
  const bool running = p4PinScanShared.state == P4CanPinScanState::Running;
  portEXIT_CRITICAL(&p4PinScanMux);
  return running;
}

static inline bool p4PinScanIsBusTx(unsigned pin) {
  for (unsigned bus = 0; bus < P4_CAN_COUNT; ++bus) {
    if (p4CanTxPins[bus] == static_cast<int>(pin)) return true;
  }
  return false;
}

static inline int p4PinScanReadLevel(uint8_t pin) {
  // Arduino-ESP32 3.x 的 digitalRead 要求 PeriMan 将该脚登记为 GPIO。
  // TWAI RX 或未登记的候选脚走 IDF 的只读电平接口，不调用 pinMode。
  if (perimanGetPinBus(pin, ESP32_BUS_TYPE_GPIO) != nullptr) {
    return digitalRead(pin);
  }
  return gpio_get_level(static_cast<gpio_num_t>(pin));
}

// 空闲脚（从未挂到任何外设）默认不一定开了输入缓冲：那样读回来恒为 0，
// 永远扫不到流量；而悬空脚又容易被噪声翻出假跳变。这里只对这类空闲白名单脚
// 打开输入 + 弱上拉（约 45k），不改复用功能、不驱动输出；采样完立刻撤掉上拉。
// 已挂到 TWAI/UART 等外设的脚一律不碰，只做只读电平。
static inline bool p4PinScanPrepare(uint8_t pin) {
  const peripheral_bus_type_t type = perimanGetPinBusType(pin);
  if (type == ESP32_BUS_TYPE_GPIO) return false;
  if (type != ESP32_BUS_TYPE_INIT) return false;
  const gpio_num_t g = static_cast<gpio_num_t>(pin);
  gpio_input_enable(g);
  gpio_pullup_en(g);
  return true;
}

static inline void p4PinScanRelease(uint8_t pin, bool prepared) {
  if (!prepared) return;
  gpio_pullup_dis(static_cast<gpio_num_t>(pin));
}

static inline uint32_t p4PinScanCountEdges(uint8_t pin) {
  const int64_t endUs = esp_timer_get_time() + 60000;
  int last = p4PinScanReadLevel(pin);
  uint32_t edges = 0;
  for (;;) {
    const int level = p4PinScanReadLevel(pin);
    if (esp_timer_get_time() >= endUs) break;
    if (level != last) {
      ++edges;
      last = level;
    }
  }
  return edges;
}

static inline bool p4PinScanMatchesRxSet(const P4CanPinScanSnapshot &s,
                                        const P4CanGpioMap &map) {
  if (s.hitCount != P4_CAN_COUNT || !p4CanGpioMapValidPure(map)) return false;
  for (unsigned bus = 0; bus < P4_CAN_COUNT; ++bus) {
    bool found = false;
    for (unsigned i = 0; i < s.hitCount; ++i) {
      if (map.rx[bus] == s.hits[i].pin) {
        found = true;
        break;
      }
    }
    if (!found) return false;
  }
  return true;
}

static inline bool p4PinScanBuildSuggestion(const P4CanPinScanSnapshot &s,
                                           const P4CanGpioMap &active,
                                           P4CanGpioMap &out) {
  // 多于三条命中时不把最低编号的三脚当成完整 RX 集合。
  if (s.hitCount != P4_CAN_COUNT) return false;

  const P4CanGpioMap defaults = p4CanGpioDefaultsPure();
  if (p4PinScanMatchesRxSet(s, defaults)) {
    out = defaults;
    return true;
  }
  if (p4PinScanMatchesRxSet(s, active)) {
    out = active;
    return true;
  }

  P4CanGpioMap map{};
  // 候选脚按 GPIO 号遍历，因此 hits 已按升序排列。
  for (unsigned i = 0; i < P4_CAN_COUNT; ++i) map.rx[i] = s.hits[i].pin;

  // 最多试 2^3 种组合。优先 RX-1；整图冲突时再尝试 RX+1，
  // 包括 TX 撞其他路 RX、两路尝试同一 TX 的情况。
  for (unsigned mask = 0; mask < (1u << P4_CAN_COUNT); ++mask) {
    bool neighborsAllowed = true;
    for (unsigned i = 0; i < P4_CAN_COUNT; ++i) {
      const unsigned bit = 1u << (P4_CAN_COUNT - 1u - i);
      const int tx = static_cast<int>(map.rx[i]) + ((mask & bit) ? 1 : -1);
      if (tx < 0 || tx >= static_cast<int>(P4_CAN_GPIO_COUNT) ||
          !p4CanGpioPinAllowedPure(static_cast<unsigned>(tx))) {
        neighborsAllowed = false;
        break;
      }
      map.tx[i] = static_cast<uint8_t>(tx);
    }
    if (neighborsAllowed && p4CanGpioMapValidPure(map)) {
      out = map;
      return true;
    }
  }
  return false;
}

static void p4PinScanTask(void *) {
  P4CanPinScanSnapshot s{};
  s.state = P4CanPinScanState::Running;
  const P4CanGpioMap active = p4CanGpioActiveMap();

  uint8_t candidates[P4_CAN_GPIO_COUNT];
  unsigned count = 0;
  for (unsigned pin = 0; pin < P4_CAN_GPIO_COUNT; ++pin) {
    if (!p4CanGpioPinAllowedPure(pin) || p4PinScanIsBusTx(pin)) continue;
    candidates[count++] = static_cast<uint8_t>(pin);
  }

  for (unsigned i = 0; i < count; ++i) {
    const uint8_t pin = candidates[i];
    s.progress = static_cast<uint8_t>((i * 100u) / count);
    snprintf(s.step, sizeof(s.step), "正在检测 GPIO %u · %u/%u",
             static_cast<unsigned>(pin), i + 1u, count);
    p4PinScanPublish(s);

    const bool prepared = p4PinScanPrepare(pin);
    const uint32_t edges = p4PinScanCountEdges(pin);
    p4PinScanRelease(pin, prepared);
    if (edges >= 12u && s.hitCount < P4_PIN_SCAN_MAX_HITS) {
      s.hits[s.hitCount++] = P4CanPinScanHit{pin, edges};
    }
    // 阻塞一个 RTOS tick，而不是把 1 ms 换算到可能为 0 的 tick 数。
    if (i + 1u < count) vTaskDelay(1);
  }

  s.hasSuggestion = p4PinScanBuildSuggestion(s, active, s.suggested);
  if (s.hitCount > P4_CAN_COUNT) {
    snprintf(s.step, sizeof(s.step), "检测完成 · 命中超过 3 个 GPIO，无法确定三路");
  } else if (s.hitCount == 0) {
    snprintf(s.step, sizeof(s.step), "检测完成 · 未发现达到阈值的跳变");
  } else {
    snprintf(s.step, sizeof(s.step), "检测完成 · 命中 %u 个候选引脚",
             static_cast<unsigned>(s.hitCount));
  }
  s.progress = 100;
  s.finishedAtMs = static_cast<uint32_t>(millis());
  s.state = P4CanPinScanState::Done;
  p4PinScanPublish(s);
  vTaskDelete(nullptr);
}

static inline P4CanPinScanStartResult p4PinScanStart() {
  P4CanPinScanSnapshot previous{};
  P4CanPinScanSnapshot initial{};
  initial.state = P4CanPinScanState::Running;
  snprintf(initial.step, sizeof(initial.step), "正在启动检测");

  portENTER_CRITICAL(&p4PinScanMux);
  if (p4PinScanShared.state == P4CanPinScanState::Running) {
    portEXIT_CRITICAL(&p4PinScanMux);
    return P4CanPinScanStartResult::Busy;
  }
  previous = p4PinScanShared;
  p4PinScanShared = initial;
  portEXIT_CRITICAL(&p4PinScanMux);

  // ESP-IDF 的 xTaskCreatePinnedToCore 栈大小单位是字节。
  if (xTaskCreatePinnedToCore(p4PinScanTask, "pinscan", 4096, nullptr, 1,
                              nullptr, 0) != pdPASS) {
    p4PinScanPublish(previous);
    return P4CanPinScanStartResult::Failed;
  }
  return P4CanPinScanStartResult::Accepted;
}
