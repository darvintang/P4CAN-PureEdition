# P4-CAN C6 固件源码 · V3.35.8

导出时间：2026-11-25
目标：ESP32-P4 + ESP32-C6（hosted，原厂库）
源码版本标识：`FW_VERSION "V3.35.8-zh"`

> 本次仅提升源码版本号，功能逻辑与 V3.35.3h 一致；本源码包不附带 BIN，构建命令见下。

## 包含内容

- 完整 Arduino sketch：`P4-CAN-Universal-v3.29.3`
- `dashboard_source.html` 与已烘焙的 `index_html.h`
- 灯光、测试与第三方目录
- 已排除 `build/` 构建产物、`*.bak*` 备份、`*.bin/elf/map` 中间文件

## V3.35.3h 以来的功能改动

| 文件 | 说明 |
|---|---|
| `feature_more.h` | 动力狂暴（0x334 byte0=FF）、越野/关闭 ESP（0x2B6，2 帧 ×3 轮），NVS `features/moreBoost|moreOffroad|moreEsp` |
| `feature_wheel_shift.h` | 0x3C2 滚轮手势、0x229 固定表覆写、≤8 km/h、400 ms 冷却、NVS `features/wheelShiftOn|wheelShiftMaxKph|wheelShiftCdMs` |
| `feature_wheel_shift_web.h` | `/api/wheelshift/stats|update` JSON 与参数校验 |
| `lighting/lighting_runtime.h` | AP 远光、0x249 脉冲前大灯、0x273 后雾灯 20 次爆闪、脉冲刹车；`features/lighting` bit0/bit1-2/bit7 |
| `lighting/lighting_web.h` | stats/update/trigger 处理，`httpLightingTrigger()` |
| `web_api.h` | 注册 `/api/more/*`、`/api/wheelshift/*`、`/api/lighting/trigger` 共 5 条路由 |
| `can_runtime.h` | BODY / CHASSIS / EXTRA 三处接收链挂 `moreObserve` 与 `wheelShiftObserve` |
| `P4-CAN-Universal-v3.29.3.ino` | 引入新模块，启动时调用 `moreSettingsLoad()`、`wheelShiftLoad()`；版本号改为 `V3.35.8-zh` |
| `dashboard_source.html` / `index_html.h` | 动力三件套与灯光文案为“保存 NVS、重启后保持” |

## 构建环境

- `arduino-cli` 1.6.0
- FQBN：
  `esp32:esp32:esp32p4:ChipVariant=postv3,FlashSize=32M,PartitionScheme=app5M_fat24M_32MB,PSRAM=enabled,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio`
- C6 hosted 库：原厂 `libespressif__esp_hosted.a`，SHA16 `7CF0E7DAE1181139`
- C5 必须换 pkt 库，不可与 C6 原厂库混用

## 构建命令示例

```powershell
& D:\p4build\tools\arduino-cli.exe --config-file D:\p4build\arduino-cli.yaml compile `
  --fqbn "esp32:esp32:esp32p4:ChipVariant=postv3,FlashSize=32M,PartitionScheme=app5M_fat24M_32MB,PSRAM=enabled,USBMode=hwcdc,CDCOnBoot=cdc,FlashMode=qio" `
  --build-path D:\p4build\build-c6-V3358 --jobs 12 --export-binaries `
  D:\p4build\src329\P4-CAN-Universal-v3.29.3
```

> 源码包不含 `arduino-data` 工具链和 `esp_hosted` 静态库；在另一台机器构建时需先准备 ESP32 Arduino Core 3.3.12 与对应库。

## 校验基线（V3.35.3h 功能代码）

- 编译 EXIT 0，Flash 1,489,512 B（31%），RAM 91,824 B（28%）
- 链路 23/23，换挡单元测试 PASS 65 / FAIL 0，页面 JS 16 块 / 0 错误
- C6 包仅使用原厂 hosted 库，未混用 pkt
