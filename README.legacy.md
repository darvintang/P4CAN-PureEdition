# P4-CAN 纯净版

[![Release](https://img.shields.io/github/v/release/ldchenzee/P4CAN-PureEdition?label=release&color=2f81f7)](https://github.com/ldchenzee/P4CAN-PureEdition/releases)
[![Stars](https://img.shields.io/github/stars/ldchenzee/P4CAN-PureEdition?color=e3b341)](https://github.com/ldchenzee/P4CAN-PureEdition/stargazers)
[![Last commit](https://img.shields.io/github/last-commit/ldchenzee/P4CAN-PureEdition)](https://github.com/ldchenzee/P4CAN-PureEdition/commits/main)
[![Board](https://img.shields.io/badge/ESP32--P4-32MB%20Flash-8957e5)](https://github.com/ldchenzee/P4CAN-PureEdition#readme)
[![Docs](https://img.shields.io/badge/docs-online-2ea44f)](https://ldchenzee.github.io/P4CAN-PureEdition/)

**一块插在车上、能上网也能自己刷的三路 CAN 板子。** 手机连板子热点就能看车况、控灯光、调辅助、刷固件，不用拆机、不用连线。

<a href="https://ldchenzee.github.io/P4CAN-PureEdition/"><img src="assets/social-preview.png" width="100%" alt="P4-CAN 纯净版 · ESP32-P4 三路 CAN 车载模块"></a>

**快速入口**：[在线文档](https://ldchenzee.github.io/P4CAN-PureEdition/) · [界面预览](#二界面预览) · [功能清单](#三功能概览) · [刷写说明](#四刷写说明) · [常见问题](#七常见问题faq) · [下载固件](https://github.com/ldchenzee/P4CAN-PureEdition/releases)

**版本 v3.29.3 · C6v3 / C5v3** · 板型 ESP32-P4（32 MB Flash）· 2026-12-20

一套车载 CAN 模块固件：读取车身三路 CAN，提供车况显示、灯光控制、换挡辅助、网络配置和 OTA 升级等功能。本仓库包含**完整源码**和**可刷写的固件包**。

**关键词**：ESP32-P4 · ESP32P4 · ESP32 · CAN 总线 · CAN bus · 三路 CAN · 500 kbit/s · 车载 CAN 模块 · Arduino · ESP-IDF · 网页配置页 · OTA 升级 · 固件编译 · 车身诊断 · 嵌入式

> 🌐 在线介绍页：[https://ldchenzee.github.io/P4CAN-PureEdition/](https://ldchenzee.github.io/P4CAN-PureEdition/)　|　📦 固件下载：[Releases](https://github.com/ldchenzee/P4CAN-PureEdition/releases)

**English**：Firmware for an ESP32-P4 based three-channel CAN bus module — built-in web UI, OTA firmware update, C6/C5 coprocessor variants. Full source and prebuilt images included. For personal study and research only; not affiliated with, endorsed by, or supported by any vehicle manufacturer.

> 图文版介绍（在线可直接看）：[https://ldchenzee.github.io/P4CAN-PureEdition/](https://ldchenzee.github.io/P4CAN-PureEdition/)；独立单页源文件在仓库根目录 `功能介绍.html`（浏览器打开即用）。

> **本项目与任何汽车制造商均无关联，未获其授权或认可。** 文中出现的车型与功能名称仅用于说明兼容范围，相关商标归各自权利人所有。

> **上游项目**：[`06066060606060/P4can-universal-unlock`](https://github.com/06066060606060/P4can-universal-unlock)。本仓库在其基础上整理、裁剪与重新编译，感谢原作者 XBmod（[@06066060606060](https://github.com/06066060606060)）。

---

## 一、仓库结构

| 目录 / 文件 | 内容 |
| --- | --- |
| `src/P4-CAN-Universal-v3.29.3/` | 完整主源码（Arduino 工程，C6 / C5 共用一套，编译时切参数） |
| `firmware/P4CAN-C6-OTA.bin` | C6 协处理器的 OTA 包，网页刷写用 |
| `firmware/P4CAN-C6-FULL.bin` | C6 全量包，线刷用 |
| `firmware/P4CAN-C5-OTA.bin` | C5 协处理器的 OTA 包，网页刷写用 |
| `firmware/P4CAN-C5-FULL.bin` | C5 全量包，线刷用 |
| `功能介绍.html` | 图文版功能介绍 |
| `assets/` | 手机端界面截图（README 预览用） |

**C6 和 C5 的包不能互换。** 刷错设备起不来，只能插 USB 救回来。

---

## 二、界面预览

手机连上板子的热点、打开配置页，看到的就是下面这些界面（版本 v3.29.3）。首次启动或重置配置后会先进入「选择车辆」页，选好车型、需要的话点一下「自动检测引脚」认出三路 TX/RX，保存即自动重启。

<table>
  <tr>
    <td align="center"><img src="assets/ui-setup.png" width="240"><br><sub>首次配置 · 选择车辆</sub></td>
    <td align="center"><img src="assets/ui-home.png" width="240"><br><sub>首页 · 车况 / 三路 CAN / 电池</sub></td>
    <td align="center"><img src="assets/ui-set-1.png" width="240"><br><sub>设置 · 外观 / 车型 / OTA</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/ui-set-2.png" width="240"><br><sub>设置 · 热点 / 中继</sub></td>
    <td align="center"><img src="assets/ui-set-3.png" width="240"><br><sub>设置 · 域名过滤 / 引脚编辑</sub></td>
    <td align="center"><img src="assets/ui-set-4.png" width="240"><br><sub>设置 · 蓝牙 / 弱供电 / 重启</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="assets/ui-more-1.png" width="240"><br><sub>更多功能 · 智驾核心</sub></td>
    <td align="center"><img src="assets/ui-more-2.png" width="240"><br><sub>更多功能 · 灯光 / 换挡 / 维修</sub></td>
    <td align="center"><img src="assets/ui-about.png" width="240"><br><sub>关于 · 版本与来源</sub></td>
  </tr>
</table>

---

## 三、功能概览

**7 个模块、35 个开关**：

| 模块 | 数量 | 概览 |
| --- | --- | --- |
| 智驾核心 | 17 | 变道辅助、召唤、提醒抑制、界面开关 |
| 灯光功能 | 6 | 强制远光、远光爆闪、近光爆闪、雾灯、鸣笛、刹车灯 |
| 自动换挡 | 8 | 方向换挡、滚轮换挡、障碍物换挡 |
| 优化重启 | — | 极限压缩上电 + 0x331 最早补发 + P 挡被动补发，专治上车重启和 P 挡频繁重启 |
| 车辆与数据 | — | 车况、电池健康、引脚编辑、抓包、TX 记录 |
| 网络 | — | 热点、Wi-Fi 中继、域名过滤 |
| 系统与维护 | — | OTA、维修模式、主题、蓝牙、弱供电、重置 |

### 1. 智驾核心（17 个开关）

| 功能 | 说明 |
| --- | --- |
| 辅助变道 | 辅助驾驶内打灯后自动完成变道 |
| 增强辅助 | 仅适用于被控车辆，开启时会自动带上优化重启 |
| 召唤解锁 | 放开智能召唤的距离限制。**需先开增强辅助，只在空旷场地试** |
| 红绿灯启停 | 停车线前停住等，绿灯再走；可设「只开辅助时管事」「高速禁用」 |
| 免确认变道 | 系统建议变道时直接执行，不再二次确认 |
| 取消变道提醒 | 按主驾驶门按键取消进行中的变道 |
| 提醒抑制 | 抑制方向盘握持提醒；方式可选 扭矩回显 / TSL9 / 扭矩+滚轮；可设停车时暂停、忽略辅助状态 |
| 限速提醒抑制 | 只在辅助驾驶激活时去掉超速提示音 |
| 关闭驾驶员监控 | 关闭舱内摄像头的人员检测 |
| 关闭视觉限速控制 | 不再按路牌自动降速 |
| 隐藏高阶辅助界面 | 只留基础辅助界面，**P 挡停稳才改** |
| 改写权益等级 | 界面直选 2 · 增强辅助 / 3 · 高阶辅助 |

### 2. 灯光功能（6 个）

| 功能 | 有拨杆车型 | 无拨杆车型 |
| --- | --- | --- |
| 强制远光 | 推一次远光开关 | 长按远光键 1.5 秒，再长按一次关 |
| 远光爆闪 | 1.5 秒内连拉三次远光键；再拉一次关 | 2 秒内连按三下；再按一下关 |
| 近光爆闪 | 远光爆闪时，近光也跟随爆闪 | 同左 |
| 鸣笛爆闪 | 点一下闪两下，按住一直闪 | 同左 |
| 后雾灯爆闪 | 长按右滚轮 + 左滚轮下滚，20 闪 | 同左 |
| 动态刹车灯 | D 挡 8 km/h 以上踩刹车闪；强度可选轻踩/深踩 | 同左 |

**几个细节**

- **节奏可调**：爆闪半周期 40–70 ms，数值越小闪得越快，有杆无杆都生效。
- **三连怎么算**：无拨杆车型只要在 2 秒内按满三下就算，中间隔多慢都行，不会清零重数。有拨杆车型是 1.5 秒内连拉三次，也不限制间隔。
- **防手抖**：刚开启爆闪的 600 毫秒内不响应关闭手势，避免刚开就被自己关掉。
- **转向灯优先**：爆闪过程中如果打了转向灯，不会用旧模板把转向灯状态写回去。
- **近光爆闪**：远光爆闪时，近光也跟随爆闪，远近光一起亮更显眼；不想用可以在灯光页单独关掉。

### 3. 自动换挡（8 个开关）

要求驾驶员系安全带（默认开）、允许不持续踩刹车换挡、踩刹车打方向换挡（默认开）、P 挡打方向换挡（默认开）、按障碍物信号换挡、换挡前检查方向盘方向（默认开）、启用滚轮换挡、低速踩刹车后可用滚轮换挡一次（默认开）。

> 条件够了才动作，任何时候都要留意仪表上的实际挡位。

### 4. 优化重启

插上模块后车机偶尔会自己重启，这一节就是专门治这个的，核心是**把模块上电开机压到最快，并且让 0x331 补发排在所有耗时动作之前**：

1. **极限压缩上电时间**：去掉开机阶段的 USB 串口枚举等待（约 300 ms）和固定空等（约 100 ms）；开机计数等写 Flash 的操作延后到对外服务就绪之后；Wi-Fi 初始化拆到独立后台任务，和后续配置加载并行，不再挡在开机主路径上。实测上电约 0.3 秒开始发帧，约 6 秒热点网页可连。
2. **开机顺序按「先补发、后干别的」排**：上电 → 初始化 NVS → 只加载 0x331 补发必需的配置（功能开关、召唤恢复缓存、引脚定义）→ **只先装 0x331 走的 CAN B** → 立刻补发 → 再装另外两路 CAN → 后台并行起 Wi-Fi → 加载其余功能配置 → 启动 CAN 接收 / 监控 / 灯光 / 换挡任务 → 打开配置网页。
3. **补发顺序优先到底**：CAN B 一上线就连续补发缓存里的 10 帧 0x331，不等 Wi-Fi，不等 CAN A / 转向 CAN，不等 CAN 接收任务；帧间也不再插 20 ms 延时，10 帧一次连续发完。车机 MCU 读取 DAS 配置之前，模块已经把 0x331 补到位。
4. **效果**：模块比车机先开机，车机起来时看到的是一条本来就在的总线，不会因为「模块掉线」再来一遍，上车这一步少一次重启。
5. **P 挡停车被动补发**：P 挡停着的时候跟着车机的节奏被动补帧（单次上限 40 帧），不用靠反复重启续命，P 挡频繁重启的问题也就压下去了。

默认开，断电也记得设置，前提是「增强辅助」已开启。

### 5. 车辆与数据

车况（车速/挡位/电量/续航/控制器温度/运行时长）、三路 CAN 状态、电池健康度、引脚自定义与自动检测、车型配置（首页自动显示当前车型与 CAN 路由）、三路抓包（环形缓冲 16384 帧，可导出 CSV）、报文发送记录（已发出 / 被拦下 / 只存配置）。

### 6. 网络

板子自开热点（默认 `192.168.4.1`，可一键切 `100.100.1.1`）、连接后自动打开配置页、联网检测、Wi-Fi 中继（热点与路由器同时在线）、中继域名黑白名单过滤。

### 7. 系统与维护

网页 OTA 刷写（只刷程序区）、维修模式、浅色/深色主题、外接按钮蓝牙通道、弱供电模式（Wi-Fi 19.5 dBm + 降频 400 MHz）、重启 / 恢复出厂。

---

## 四、刷写说明

**OTA（推荐）**

1. 手机连上板子的热点，打开配置页
2. 进「固件 · OTA 更新」，选 `P4CAN-C6-OTA.bin` 或 `P4CAN-C5-OTA.bin`
3. 上传并刷写，等 8–15 秒自动重启，配置都还在

**线刷**

用 esptool 把全量包写到 `0x0` 起址：

```bash
esptool.py --chip esp32p4 -p <串口> -b 460800 write_flash 0x0 P4CAN-C6-FULL.bin
```

---

## 五、编译

工程在 `src/P4-CAN-Universal-v3.29.3`，依赖 **ESP32 Arduino core 3.3.12**。

本地脚本（从仓库根目录执行，需 `python3`、`arduino-cli` 和 Arduino-ESP32 3.3.12）：

```bash
./bin/build.sh --check       # 检查 C6 SDK 和工具链
./bin/build.sh               # 编译 C6
./bin/build.sh --c5          # 编译 C5
./bin/update.sh --dry-run    # 检查最新 C6 OTA，不连接设备
./bin/update.sh              # USB 更新最新 C6 OTA，写入前确认
./bin/update.sh bin/product/<固件.bin>  # C5 或 FULL 必须显式指定
```

SDK 分别放在 `third_party/p4c6/postv3`、`third_party/p4c5/postv3`，也可用 `--sdk <目录>` 指定；SDK 不纳入 Git，克隆后需另行复制。脚本会核对 SDK 校验清单，不下载依赖。
`bin/build.sh` 同时注入 Hosted 配置的 linker wrap 参数：C5 保留 20 MHz SDIO，C6 保持 SDK 默认时钟；直接用 Arduino IDE 编译需另配 `-Wl,--wrap=esp_hosted_sdio_set_config` 链接参数。
编译在 `build_variants/work` 的隔离副本进行，原始源码不变；产物位于 `bin/product/Edition-P4C{5,6}-<时间>-REV3-32-{O,F}.bin`（O 为 OTA，F 为 FULL）。
更新支持 `--port <串口>`、`--baud <波特率>`、`--ota app0|app1`；默认读取设备当前启动槽后覆盖该槽，FULL 会覆盖分区表及配置数据。


- 目标芯片：`ESP32-P4 rev postv3`，`FlashSize=32M`，分区 `app5M_fat24M_32MB`
- C6 版：`HOSTED_SLAVE_IS_C5 0`，用原厂 `libespressif__esp_hosted.a`
- C5 版：`HOSTED_SLAVE_IS_C5 1`，原厂库 + C5 补丁对象重新链接
- 两份源码只差这个宏和版本串，其余完全一致

克隆后 Arduino 要求 sketch 目录名与 `.ino` 同名，`src/P4-CAN-Universal-v3.29.3` 已是正确命名，不用改。

---

## 六、注意事项

- **C6 / C5 固件包不可互换**
- 涉及车机界面的改动都要 **P 挡停稳**后生效
- 召唤解锁、自动换挡属于高风险功能，第一次用请空旷场地低速试
- 灯光类开关是向车身发指令，停车离车前记得关掉
- 大部分开关点一下只是保存设置，真正指令靠手势 / 辅助状态 / 车速触发，可看「报文发送」确认

---

## 七、常见问题（FAQ）

**Q：这块板子接哪几路 CAN？速率多少？**
A：三路，分别是车身 CAN、底盘 CAN、扩展 CAN，默认都是 500 kbit/s，引脚可在「设置 → 引脚编辑」里改。

**Q：刷固件要多久？配置会丢吗？**
A：网页 OTA 只刷程序区，8–15 秒自动重启，热点名、密码、开关状态都保留；全量线刷会连启动程序一起覆盖，配置需要重设。

**Q：C6 的包能刷到 C5 的板上吗？**
A：不能。两个包里的协处理器固件不同，刷错设备起不来，只能插 USB 重新线刷。

**Q：编译环境是什么？**
A：ESP32 Arduino core **3.3.12**，目标芯片 ESP32-P4，Flash 32 MB，分区 `app5M_fat24M_32MB`；工程目录名必须和 `.ino` 同名。

**Q：编译时提示找不到 sketch 目录？**
A：arduino-cli 需要在源码目录里执行，脚本里先 `cd` 到 `src/P4-CAN-Universal-v3.29.3` 再编译。

**Q：开机多久能用网页？**
A：实测从上电到热点可连、网页能打开约 6 秒；CAN 车控部分 0.3 秒左右就开始工作。

**Q：热点连上了但打不开页面？**
A：默认地址 `192.168.4.1`，如果改过就试 `100.100.1.1`；手机若提示「无网络」选「继续使用」即可。

**Q：能装在商用车辆或对外提供吗？**
A：不行。本项目仅供个人在自有车辆上学习研究，禁止商用与二次分发，详见下方免责声明。

---

## 八、觉得好用就留个脚印

- 右上角点个 **Star** ⭐ —— 这是这个项目被更多人看到最直接的办法
- 装了之后有问题、想加功能，去 [Discussions](https://github.com/ldchenzee/P4CAN-PureEdition/discussions) 说一声，比开 Issue 更随意
- 建议先在你自己的车型下试，把实测结果写进 Discussion，别人搜同款车就能直接看到

---

## 九、上游项目

| 项 | 内容 |
| --- | --- |
| 上游仓库 | [`06066060606060/P4can-universal-unlock`](https://github.com/06066060606060/P4can-universal-unlock)（默认分支 `main`） |
| 上游作者 | **XBmod** · [@06066060606060](https://github.com/06066060606060) —— 原始源码、驱动与绝大多数功能由他开发 |
| 关系 | 本仓库以上游为源码来源，做了中文文案整理、去品牌化改写、版本裁剪与双固件重新编译 |
| 许可证 | 上游**未声明开源许可证**，故本仓库同样不授予任何商业使用或再分发许可；需在别处使用请先取得上游作者授权 |
| 上游更新 | 合并上游改动请按文件比对方式处理，不要直接覆盖，避免冲掉本仓库的中文化与参数调整 |

---

## 十、免责声明

- **本项目与任何汽车制造商均无关联，未获得其授权、认可或支持。** 仓库中出现的车型、功能名称仅用于说明兼容范围，相关商标、服务标记归各自权利人所有。
- 本项目仅供**个人在自己拥有或合法使用的车辆上学习、研究**使用，**禁止用于商业销售、二次分发或任何违法用途**。
- 修改车辆电子系统的行为可能影响原厂质保、年检结果与道路安全。使用前请自行确认符合所在地法律法规，并自行承担由此产生的一切后果。
- 仓库内容按「现状」提供，不附带任何明示或暗示的担保；作者不对使用过程中造成的车辆损坏、数据丢失或其他损失承担责任。
- 如权利人认为本仓库内容侵犯其权益，请联系删除，我们会在核实后及时处理。