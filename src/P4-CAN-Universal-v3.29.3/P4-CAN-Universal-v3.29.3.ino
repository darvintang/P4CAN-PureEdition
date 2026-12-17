// P4-CAN Universal v3.29.3 - Model 3/Y / Model YL firmware

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <nvs_flash.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>
#include <Update.h>
#include <SHA1Builder.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <BLEClient.h>
#include <BLESecurity.h>
#if defined(CONFIG_BLUEDROID_ENABLED)
#include <esp_gap_ble_api.h>
#elif defined(CONFIG_NIMBLE_ENABLED)
#include <host/ble_gap.h>
#include <host/ble_store.h>
#include <nimble/nimble_port.h>
#endif
#include "driver/twai.h"
#include "pin_config.h"

#ifndef P4CAN_SERIAL_DIAGNOSTICS
#define P4CAN_SERIAL_DIAGNOSTICS 0
#endif
#include "serial_diag.h"
#if P4CAN_SERIAL_DIAGNOSTICS
#error "USB CAN logger requires diagnostics disabled to preserve protocol framing"
#endif
#if !ARDUINO_USB_MODE || !ARDUINO_USB_CDC_ON_BOOT
#error "USB CAN logger requires Hardware CDC and JTAG with CDC on boot"
#endif
#include "index_html.h"
#include "lab_fonts.h"
#include "dashboard_icon.h"
#include "vehicle_profile.h"
#include "p4_can.h"
#include "esp32-hal-hosted.h"
#include "p4_network.h"
#include "p4_uplink.h"
#include "p4_dns_filter.h"
#include "summon_state_pure.h"
#include "auto_blinker_pure.h"
#include "runtime_gate_pure.h"
#include "can_task_diagnostics_pure.h"
#include "can_research_capture_pure.h"
#include "das_status_pure.h"
#include "ap_display_hold_pure.h"
#include "mode_h_pure.h"
#include "pedal_map_session_pure.h"
#include "ulc_compositor_pure.h"
#include "feature_config_migration_pure.h"
#include "can_busoff_persistence_pure.h"
#include "auto_lane_change_enable_pure.h"
#include "country_override_pure.h"
#include "nvs_keep_ble_reset_pure.h"
#include "tsl9_input_scheduler_pure.h"
#include "driver_window_lab_pure.h"
#include "driver_monitor_capture_pure.h"
#include "r79_fixed_policy_pure.h"
#include "r79_dms_composition_pure.h"
#include "tsl9_hands_on_0x399_pure.h"
#include "fixed_point_pure.h"
#include "text_format_arduino.h"
#include "json_writer_arduino.h"

#define FW_VERSION "V3.29.3-C6v3"

#include "continuous_ap_fsm_pure.h"
#include "p4can_core_state.h"
#include "power_mode.h"
#include "p4can_forward.h"
#include "can_usb_logger.h"
#include "can_research_capture.h"
#include "driver_monitor_capture.h"
#include "s3xy_ble.h"
#include "can_core.h"
#include "can_busoff_persistence.h"
#include "vehicle_logic.h"
#include "eap_norestart.h"
#include "fsd_hide.h"
#include "continuous_ap_runtime.h"
#include "lighting/lighting_runtime.h"
// 自动换挡（Albert P2.3.0 SmartShift）：必须在 can_runtime.h 之前引入，
// 因为 can_runtime 的接收路径与恢复路径要调用它的观测/失效钩子。
#include "automatic_shift/gear_shift_runtime.h"
#include "bms_decode.h"
#include "bms_web.h"
#include "service_settings.h"
#include "can_gpio.h"
#include "web_api.h"
#include "can_runtime.h"
#include "can_usb_logger_task.h"

// ==== 开机提速：NVS 写延后 + WiFi 并行拉起 ====
static bool nvsDeferredBootCounterPending = false;
static bool nvsDeferredBrownoutPending = false;

// 启动关键路径之外的 NVS 写/擦操作，统一挪到 BOOT OK 之后执行。
static void nvsDeferredBootWrites() {
  if (nvsDeferredBootCounterPending) {
    nvsCheckedWriteU32("features", "bootCnt", nvsBootCount);
    if (nvsDeferredBrownoutPending)
      nvsCheckedWriteU32("features", "brownoutCnt", nvsBrownoutCount);
    nvsDeferredBootCounterPending = false;
  }
  // 动力狂暴 / 漂移模式已删除，清掉旧 NVS 键（键不存在时 remove 不产生写）
  {
    Preferences p;
    if (p.begin("features", false)) {
      p.remove("moreBoost");
      p.remove("moreEsp");
      p.remove("moreOffroad");
      p.end();
    }
  }
}

static void nvsDeferredBootTask(void *) {
  nvsDeferredBootWrites();
  vTaskDelete(nullptr);
}

// WiFi/ESP-Hosted 初始化最慢（SDIO 握手 + C6 启动，通常 0.4~1.2 秒）。
// 放到独立任务里跟 CAN/NVS 初始化并行跑，把这整段从开机关键路径上摘掉。
static void p4BootNetTask(void *) {
  // 中继意图要在 WiFi 模式选择（AP / AP+STA）之前恢复。原来是 setup 主路径开头读，
  // 现在挪到后台任务里，开机补发 0x331 的关键路径上少一次 NVS 读。
  p4UpLoad();
  // 与 CAN 初始化并行的后台活：DNS 过滤配置读取（一次 NVS 打开 + 两条名单字符串，
  // 首次升级还可能写一次默认值）和过滤任务启动。热点没起来之前它本来不干活。
  p4FltLoad();
  if (!p4FltStartTask())
    P4CAN_SERIAL_PRINTLN("[P4-CAN WiFi] DNS filter task creation failed");
  wifiApBootStart();
  vTaskDelete(nullptr);
}

void setup() {
  bootTime = millis();
  Serial.begin(115200);
  // 开机提速：原来 300ms 的 USB-CDC 枚举等待已取消。代价是最开头几行串口日志
  // 可能抓不到；完整时间线仍可从 /api/system/boot-capture.csv 取。
  if (!p4NetworkPrepare())
    Serial.println("[P4-CAN WiFi] HOSTED_PINS_FAILED: WiFi/BLE initialization blocked");
  canUsbLoadMode();
  setCanTxAdministrativeHold(false);
  // 开机提速：原 100ms boot settle 已删除（CAN 启动本来就不依赖它）。

  rtcBootCount++;
  bootResetReason = esp_reset_reason();
#if P4CAN_SERIAL_DIAGNOSTICS
  Serial.printf("\n=== P4-CAN Unified BOOT ===\n");
  Serial.printf("Reset reason: %d (%s)\n", (int)bootResetReason, resetReasonName(bootResetReason));
  Serial.printf("RTC boot count: %lu\n", (unsigned long)rtcBootCount);
  if (bootResetReason == ESP_RST_BROWNOUT) {
    Serial.println("WARNING: Brownout detected!");
  }
  Serial.printf("IDF version: %s\n", esp_get_idf_version());
#endif

  // NVS init. Universal v3.x never auto-erases a configured profile because of an
  // initialization error. An explicit first-Universal migration or Factory
  // Reset is the only path that erases the full NVS partition.
  esp_err_t err = nvs_flash_init();
  if (err != ESP_OK) {
    vehicleProfileNvsError = true;
    vehicleProfileSetupMode = true;
    P4CAN_SERIAL_PRINTF("NVS: Init failed %d (%s) -> SAFE SETUP MODE, no CAN/BLE\n",
                  (int)err, esp_err_to_name(err));
  } else {
    bool keepBleResetGuardActive = false;
    const bool keepBleResetGuardReadOk =
        resetNvsKeepBleGuardRead(keepBleResetGuardActive);
    const NvsKeepBleGuardBootActionPure keepBleBootAction =
        nvsKeepBleGuardBootActionPure(
            keepBleResetGuardReadOk, keepBleResetGuardActive);
    if (keepBleBootAction == NVS_KEEP_BLE_GUARD_SAFE_ERROR_PURE) {
      vehicleProfileNvsError = true;
      vehicleProfileSetupMode = true;
      P4CAN_SERIAL_PRINTLN("BLE-preserving reset guard unreadable -> SAFE SETUP MODE");
    } else if (keepBleBootAction == NVS_KEEP_BLE_GUARD_RECOVER_PURE) {
      if (!resetNvsKeepBleRecoverIfNeeded()) {
        vehicleProfileNvsError = true;
        P4CAN_SERIAL_PRINTLN("BLE-preserving reset recovery failed -> SAFE SETUP MODE");
      } else {
        P4CAN_SERIAL_PRINTLN("BLE-preserving reset recovered after interrupted reset");
      }
      vehicleProfileSetupMode = true;
    } else {
      CheckedPreferences profileProbe;
      bool universalInitialized = false;
      uint8_t storedProfile = VEHICLE_PROFILE_NONE;
      const bool profileProbeOpened =
          profileProbe.begin(VEHICLE_PROFILE_NAMESPACE, true);
      if (profileProbeOpened) {
        universalInitialized = profileProbe.getBool(VEHICLE_UNIVERSAL_INIT_KEY, false);
        storedProfile = profileProbe.getUChar(VEHICLE_PROFILE_KEY, VEHICLE_PROFILE_NONE);
        vehicleProfileMigrationNotice = profileProbe.getBool(VEHICLE_MIGRATION_NOTICE_KEY, false);
      }
      const bool profileProbeReadOk = profileProbeOpened && profileProbe.ok();
      profileProbe.end();

      if (!profileProbeReadOk) {
        vehicleProfileNvsError = true;
        vehicleProfileSetupMode = true;
        P4CAN_SERIAL_PRINTLN("Vehicle profile read failed -> SAFE SETUP MODE, preserving NVS");
      } else if (!vehicleProfileValid(storedProfile)) {
        if (!universalInitialized) {
          P4CAN_SERIAL_PRINTLN("Universal first boot: erasing previous NVS configuration...");
          if (nvs_flash_erase() == ESP_OK && nvs_flash_init() == ESP_OK &&
              vehicleProfileWriteBootstrapMarker(true)) {
            vehicleProfileMigrationNotice = true;
          } else {
            vehicleProfileNvsError = true;
            P4CAN_SERIAL_PRINTLN("Universal migration erase/re-init failed -> SAFE SETUP MODE");
          }
        }
        vehicleProfileSetupMode = true;
      } else if (!vehicleProfileLoadFromNvs()) {
        vehicleProfileSetupMode = true;
        P4CAN_SERIAL_PRINTLN("Vehicle profile invalid/incomplete -> SAFE SETUP MODE");
      }
    }
  }

  // 启动/欠压计数：NVS 就绪后累加，P 档重启后可在 /api/system/stats 看是 BROWNOUT 还是软复位。
  {
    CheckedPreferences dbg;
    if (dbg.begin("features", false) && dbg.ok()) {
      nvsBootCount = dbg.getUInt("bootCnt", 0) + 1;
      nvsBrownoutCount = dbg.getUInt("brownoutCnt", 0);
      if (bootResetReason == ESP_RST_BROWNOUT) nvsBrownoutCount++;
      // 开机提速：计数写 flash（写 + commit 要十几毫秒）挪到 BOOT OK 之后的后台任务。
      // RAM 里的 nvsBootCount 已经是最新值，/api/system/stats 立刻可读。
      nvsDeferredBootCounterPending = true;
      nvsDeferredBrownoutPending = (bootResetReason == ESP_RST_BROWNOUT);
    }
  }
  powerModeLoad();
  powerModeApplyCpu();
  // 开机提速：p4FltLoad() 和 p4FltStartTask() 已挪进 p4BootNetTask 并行执行，
  // 热点没起来之前 DNS 过滤本来也不干活。
  canTxBarrierMutex = xSemaphoreCreateMutex();
  if (!canTxBarrierMutex) {
    P4CAN_SERIAL_PRINTLN("CAN TX recovery barrier allocation failed! Rebooting...");
    restartP4CanSafely();
  }

  // No valid profile means fail-closed setup mode: Wi-Fi/Web/OTA/profile
  // selection only. CAN controllers, CAN tasks, recovery supervisor and BLE
  // are not initialized.
  if (vehicleProfileSetupMode || vehicleProfileNvsError) {
    P4CAN_SERIAL_PRINTF("PROFILE SETUP MODE profile=%u nvsError=%s migrationNotice=%s\n",
                  (unsigned)activeVehicleProfile, vehicleProfileNvsError ? "YES" : "NO",
                  vehicleProfileMigrationNotice ? "YES" : "NO");
    p4UpLoad();  // 中继意图要在 WiFi 模式选择前恢复（正常路径已挪进 p4BootNetTask）
    wifiApBootStart();
    powerModeApplyWifi();
    BaseType_t retWeb = xTaskCreatePinnedToCore(webTask, "web", 8192, nullptr, 1, &webTaskHandle, 0);
    if (retWeb != pdPASS) {
      P4CAN_SERIAL_PRINTF("Web task creation failed in setup mode: %d\n", retWeb);
      restartP4CanSafely();
    }
    P4CAN_SERIAL_PRINTLN("BOOT SAFE SETUP MODE");
    return;
  }

  P4CAN_SERIAL_PRINTF("Vehicle Profile=%s CAN A=%s CAN B=%s Turn=%s\n",
                vehicleProfileName(activeVehicleProfile),
                activeProfileCanAName(),
                activeProfileCanBName(),
                turnSignalVariantName(activeTurnSignalVariant));

  // ==== 开机提速：0x331 补发优先 ====
  // 先只加载补发依赖的配置（封禁车辆 / 召唤恢复 / 0x331 缓存），CAN B 装好立刻补发；
  // 其余功能配置、WiFi 后台任务和另外两路 CAN 都排在补发之后。
  nvsSchemaRead();
  (void)(featureConfigMigrateToSchema2() && featureConfigMigrateToSchema3());
  featureCfgLoad();
  // 优化重启 Bug：开关状态 + 0x331 缓存从 NVS 恢复（此前只写不读，重启必回默认）。
  // 必须赶在 CAN B 补发之前调，否则首帧可能带着默认值跑。
  eapNrLoad();

  // 引脚映射必须先载入：p4CanInstall 直接使用 p4CanTxPins/p4CanRxPins。
  P4CAN_SERIAL_PRINTLN("Driver-wake power detected. Starting CAN B for earliest 0x331...");
  p4CanGpioLoadAtBoot();
  P4CAN_SERIAL_PRINTF("CAN GPIO TX %d/%d/%d RX %d/%d/%d%s\n",
      p4CanTxPins[0], p4CanTxPins[1], p4CanTxPins[2],
      p4CanRxPins[0], p4CanRxPins[1], p4CanRxPins[2],
      p4CanGpioLastError[0] ? " (fallback)" : "");
  // 只先装 CAN B（0x331 走 chassis = 逻辑 B）：不等另外两路控制器，装好马上补发。
  const bool canBReady = p4CanInstall(p4CanBusB(), canUsbPassive(), TWAI_TX_QUEUE_LEN);
  twaiReady = canBReady && p4CanOnline[p4CanBusB()];
  Serial.printf("[P4-CAN] CAN%u %s TWAI%u TX%d RX%d %s: %s\n", (unsigned)(p4CanBusB() + 1),
      p4CanNames[p4CanBusB()], (unsigned)p4CanBusB(), p4CanTxPins[p4CanBusB()],
      p4CanRxPins[p4CanBusB()],
      canUsbPassive() ? "LISTEN_ONLY" : "NORMAL", esp_err_to_name(p4CanInitError[p4CanBusB()]));
  // 开机最优先补发：CAN B 刚上线、RX 任务还没启动、其他两路还没装、WiFi 还没起，
  // 先把缓存的 0x331 一次连续入队，抢在车机 MCU 读取 DAS 配置之前。
  eapNrBootPrime();
  canTwaiResetErrorAlertWindow();
  bool allCanReady = canBReady;
  for (uint8_t bus = 0; bus < P4_CAN_COUNT; ++bus) {
    if (bus == p4CanBusB()) continue;
    const bool ready = p4CanInstall(bus, canUsbPassive(), 32);
    allCanReady = ready && allCanReady;
    Serial.printf("[P4-CAN] CAN%u %s TWAI%u TX%d RX%d %s: %s\n", bus + 1,
        p4CanNames[bus], bus, p4CanTxPins[bus], p4CanRxPins[bus],
        canUsbPassive() ? "LISTEN_ONLY" : "NORMAL", esp_err_to_name(p4CanInitError[bus]));
  }
  nativeAReady = p4CanOnline[p4CanBusA()];
  if (!allCanReady) restartP4CanSafely();
  canInitTime = millis();
  bootCaptureMarkOnce(&bootCapCanInitDoneMs);

  // ==== 开机提速：WiFi 从这一刻起在独立任务里并行初始化 ====
  // 0x331 已经补发完，WiFi 慢的那段（SDIO 握手 + C6 启动）只和后面的配置加载、
  // CAN 任务启动并行。必须等 NVS 就绪（wifiApLoadConfig 要读 wifiap 命名空间）。
  // 优先级 1、绑 core 0：低于 CAN 接收任务（2~3），不会抢占 CAN 时序。
  {
    BaseType_t retNet = xTaskCreatePinnedToCore(p4BootNetTask, "netBoot", 8192, nullptr, 1, nullptr, 0);
    if (retNet != pdPASS) {
      P4CAN_SERIAL_PRINTLN("[BOOT] netBoot task creation failed; WiFi/DNS filter will start inline");
      p4UpLoad();
      p4FltLoad();
      if (!p4FltStartTask())
        P4CAN_SERIAL_PRINTLN("[P4-CAN WiFi] DNS filter task creation failed");
    }
  }

  // 其余功能配置（都不挡 0x331 补发）。
  continuousApControlLoad();
  nagCfgLoad();
  summonCfgLoad();
  fsdHideLoad();
  ulcCfgLoadAndMigrate();
  lightingSettingsLoad();
  // 自动换挡：Albert P2.3.0 引擎配置（features/autoShiftCfg v3 blob）
  gearShiftConfigLoad();
  // 动力狂暴 / 漂移模式已删除：旧键清理挪到 BOOT OK 之后的后台任务执行
  // （键不存在时 remove 不会产生 flash 写，正常开机几乎零成本）。
  serviceSettingsLoad();
  bmsInitialCapacityLoad();
  retiredLabSpeedSettingsCleanup();
  visionControlCfgLoad();
  autoLaneChangeLabCfgLoadAndMigrate();
  countryOverrideCfgLoad();
  r79CfgLoad();
  s3xyAutoLoadConfig();
  nvsSchemaFinalize();
  canBusOffPersistenceLoad();
  if (labMenuEnabled) {
    researchCaptureInit();
    driverMonitorCaptureInit();
  } else {
    P4CAN_SERIAL_PRINTLN("CAN Research Capture: LAB OFF · resources not allocated");
    P4CAN_SERIAL_PRINTLN("Driver Monitoring Capture: LAB OFF · resources not allocated");
  }

  P4CAN_SERIAL_PRINTF("Nag mode=%u id=0x%03X torqueCount=%u enabled=%u\n",
    nagCfg.mode, nagCfg.targetId, nagCfg.torqueCount, nagCfg.enabled);
  P4CAN_SERIAL_PRINTLN("Summon Monitor=ALWAYS_ON (state/capture/priority only)");
  P4CAN_SERIAL_PRINTF("LAB enabled=%s ULC alcOff=%u blind=%u ulcOff=%u confirmTiming=%u legacyGate=AUTOSTEER policyGate=AP_ACTIVE\n",
                labMenuEnabled ? "ON" : "OFF",
                (unsigned)lab3f8AlcMode, (unsigned)lab3f8UlcBlindMode,
                (unsigned)lab3f8UlcOffHighwayMode, (unsigned)ulcNoConfirmTimingMode);
  P4CAN_SERIAL_PRINTF("R79 mode=%u bit19=0 bit47=%s bit18Mode=%u mode1WaitMode=%u mode1DelayMs=%u mode2Reinject=%u mode2DelayMs=%u policy=DEFAULT_ON_MANUAL_DR_SUSPEND\n",
                (unsigned)r79TransportMode, r79Hw3Active() ? "STOCK" : "1",
                (unsigned)r79Bit18Policy,
                (unsigned)r79Mode1TxWaitMode, (unsigned)r79Mode1DelayMs,
                r79Mode2ReinjectEnabled ? 1u : 0u,
                (unsigned)r79Mode2DelayMs);
  P4CAN_SERIAL_PRINTF("S3XY bluetooth=%s auto-connect=%s registry=%u/%u\n",
                s3xyBluetoothEnabled ? "ON" : "OFF",
                s3xyAutoEnabled ? "true" : "false",
                (unsigned)s3xyRegisteredCount(), (unsigned)S3XY_MAX_DEVICES);

  // CAN B 的 0x331 开机补发已在配置加载之前完成（见上面「0x331 补发优先」）。
  // 这里只负责把三路 CAN 的接收/监督任务拉起来。
  if (!recoveryStartCanTasks()) restartP4CanSafely();
  if (xTaskCreatePinnedToCore(lightingTask, "lighting", 4096, nullptr, 1, nullptr, 0) != pdPASS) restartP4CanSafely();
  // 自动换挡服务任务：与参考工程同参数（12 KB 栈、优先级 2、core 0）
  if (xTaskCreatePinnedToCore(gearShiftTask, "autoShift", 12288, nullptr, 2, nullptr, 0) != pdPASS) restartP4CanSafely();
  bootCaptureMarkOnce(&bootCapCanTasksStartedMs);

  BaseType_t retSup = xTaskCreatePinnedToCore(canSupervisorTask, "canSup", 6144, nullptr, 3, &canSupervisorHandle, 0);
  if (retSup != pdPASS) {
    P4CAN_SERIAL_PRINTF("CAN supervisor task creation failed: %d\n", retSup);
    restartP4CanSafely();
  }

  P4CAN_SERIAL_PRINTF("[BOOT] CAN RX tasks started at %lu ms\n", (unsigned long)(millis() - bootTime));

  // Wi-Fi/web 在 CAN 接收链路活着之后才对外提供。
  // 开机提速：WiFi 早已在 p4BootNetTask 里并行初始化，这里只等它收尾，
  // 最多等 1500ms；超时说明后台卡住，退回同步再拉一次（wifiApBootStart 内部幂等）。
  for (uint16_t waitMs = 0; waitMs < 1500; waitMs += 10) {
    if (__atomic_load_n(&wifiApBootDone, __ATOMIC_ACQUIRE)) break;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  if (!__atomic_load_n(&wifiApBootDone, __ATOMIC_ACQUIRE)) {
    P4CAN_SERIAL_PRINTLN("[BOOT] netBoot not ready in 1500ms; starting WiFi inline");
    wifiApBootStart();
  }
  powerModeApplyWifi();
  BaseType_t retWeb = xTaskCreatePinnedToCore(webTask, "web", 8192, nullptr, 1, &webTaskHandle, 0);
  if (retWeb != pdPASS) {
    P4CAN_SERIAL_PRINTF("Web task creation failed: %d\n", retWeb);
    restartP4CanSafely();
  }

#if P4CAN_BLE_LOCKED
  // C5：编译期彻底剔除 S3XY/BLE 任务，蓝牙永不初始化，只保留 2.4G 热点。
  s3xyTaskHandle = nullptr;
  P4CAN_SERIAL_PRINTLN("S3XY: OFF · BLE permanently disabled (C5 locked build)");
#else
  // S3XY BLE task runs independently on core 0. If Bluetooth Master is OFF it
  // never initializes BLEDevice at all. If ON, the mapper remains lazy with no
  // saved target and auto-initializes for saved targets or explicit commands.
  if (s3xyBluetoothEnabled) {
    BaseType_t retS3xy = xTaskCreatePinnedToCore(s3xyMapperTask, "s3xyMap", 8192, nullptr, 1, &s3xyTaskHandle, 0);
    if (retS3xy != pdPASS) {
      P4CAN_SERIAL_PRINTF("S3XY mapper task creation failed: %d\n", retS3xy);
      // Mapping is diagnostic only; do not reboot or disturb proven CAN logic.
    }
  } else {
    s3xyTaskHandle = nullptr;
    P4CAN_SERIAL_PRINTLN("S3XY: OFF · BLE task not started");
  }
#endif

  P4CAN_SERIAL_PRINTLN("BOOT OK");
  // 开机提速：延后的 NVS 写/擦在这里兜底执行，此时对外服务已经可用。
  if (xTaskCreatePinnedToCore(nvsDeferredBootTask, "nvsHouse", 4096, nullptr, 1, nullptr, 0) != pdPASS)
    nvsDeferredBootWrites();  // 建不了任务就同步做完，保证计数不丢
  canUsbStartTask();
  __atomic_fetch_add(&canUsbControllerEpoch, 1U, __ATOMIC_RELAXED);
}

void loop() {
  serviceSettingsTick((uint32_t)millis());
  otaTickRecoveryRestart();
  p4UpLoop();
  if (!p4FltTaskHandle) p4FltTick();
#if P4CAN_SERIAL_DIAGNOSTICS
  static unsigned long lastBeatLog = 0;
  static uint32_t loopBeat = 0;
  loopBeat++;
  const unsigned long now = millis();

  if (now - lastBeatLog >= 5000) {
    lastBeatLog = now;
    const unsigned long canAgeMs = (lastCanFrameMs == 0) ? 999999 : (now - lastCanFrameMs);
    Serial.printf(
      "[BEAT] uptime=%lu loop=%lu canBeat=%lu canRxTotal=%lu webBeat=%lu canFrames=%lu canAgeMs=%lu nativeATxOk=%lu nativeATxFail=%lu sumTxOk=%lu sumTxFail=%lu heap=%u\n",
      now / 1000,
      (unsigned long)loopBeat,
      (unsigned long)canBeat,
      (unsigned long)canRxTotal(),
      (unsigned long)webBeat,
      (unsigned long)canRxTotal(),
      canAgeMs,
      (unsigned long)nativeATxOk,
      (unsigned long)nativeATxFail,
      (unsigned long)sumTxOk,
      (unsigned long)sumTxFail,
      ESP.getFreeHeap()
    );
  }
#endif
  vTaskDelay(pdMS_TO_TICKS(1000));
}
