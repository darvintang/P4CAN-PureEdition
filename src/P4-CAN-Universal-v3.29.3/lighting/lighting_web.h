#pragma once

static String lightingStatsJson() {
  portENTER_CRITICAL(&lightingSettingsMux);
  const bool ap = lightingPermission, strobe = lightingStrobe;
  const bool horn = lightingHornFlash, hornRun = lightingState.horn.active;
  const bool rearFogStrobe = lightingRearFogStrobe;
  const bool lowBeamFollow = lightingLowBeamFollowStrobe;
  const bool fogLampOn = lightingState.fogLamp == LIGHTING_3E3_ON
      && lightingState.fogLampMs != 0u
      && (uint32_t)(millis() - lightingState.fogLampMs) <= 1500u;
  const uint8_t mode = lightingBrakeMode;
  const uint8_t src = lightingHsSource;
  const uint16_t half = lightingHsHalfMs;
  const bool running = lightingHs2RunningPure(lightingState.hs2);
  const bool apRun = lightingState.run.running;
  const bool fogBurst = lightingState.fogBurst;
  const uint8_t fogEdge = lightingState.fogEdge;
  const uint8_t fogLamp = lightingState.fogLamp;
  const uint32_t fogLampMs = lightingState.fogLampMs;
  const uint32_t ok = lightingTxOk, fail = lightingTxFail;
  const uint8_t owner = lighting249Owner(lightingState);
  portEXIT_CRITICAL(&lightingSettingsMux);

  String j = "{";
  j += "\"ok\":true";
  j += ",\"apForcedHighBeam\":"; j += ap ? "true" : "false";
  j += ",\"highBeamStrobe\":"; j += strobe ? "true" : "false";
  j += ",\"hornFlash\":"; j += horn ? "true" : "false";
  j += ",\"hornRunning\":"; j += hornRun ? "true" : "false";
  j += ",\"rearFogStrobe\":"; j += rearFogStrobe ? "true" : "false";
  j += ",\"lowBeamFollow\":"; j += lowBeamFollow ? "true" : "false";
  j += ",\"pilotMode\":"; j += rearFogStrobe ? "1" : "0";
  j += ",\"rearFogLampOn\":"; j += fogLampOn ? "true" : "false";
  j += ",\"dynamicBrakeMode\":"; j += String((unsigned)mode);
  j += ",\"running\":"; j += (running || apRun || fogBurst) ? "true" : "false";
  j += ",\"apActive\":"; j += lightingApSnapshot(millis()) ? "true" : "false";
  j += ",\"stalkSupported\":";
  j += (activeTurnSignalVariant == TURN_SIGNAL_STALK) ? "true" : "false";
  j += ",\"hsSource\":"; j += String((unsigned)src);
  j += ",\"hsHalfMs\":"; j += String((unsigned)half);
  // 爆闪只有 0x249 一路，不再有「无拨杆」走法；保留字段只为旧页面不报错。
  j += ",\"pulseStalkless\":"; j += (src == 2u) ? "true" : "false";
  j += ",\"strobeRunning\":"; j += running ? "true" : "false";
  j += ",\"apRunning\":"; j += apRun ? "true" : "false";
  j += ",\"fogRunning\":"; j += fogBurst ? "true" : "false";
  j += ",\"fogEdge\":"; j += String((unsigned)fogEdge);
  j += ",\"rearFogLampStatus\":"; j += String((unsigned)fogLamp);
  j += ",\"rearFogLampFresh\":";
  j += (fogLampMs != 0u && (uint32_t)(millis() - fogLampMs) <= 1500u) ? "true" : "false";
  j += ",\"owner\":"; j += String((unsigned)owner);
  j += ",\"ownerName\":\""; j += lighting249OwnerNamePure(owner); j += "\"";
  j += ",\"txOk\":"; j += String((unsigned long)ok);
  j += ",\"txFail\":"; j += String((unsigned long)fail);
  j += "}";
  return j;
}

static void httpLightingStats() {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", lightingStatsJson());
}

static void httpLightingUpdate() {
  portENTER_CRITICAL(&lightingSettingsMux);
  const bool wasAp = lightingPermission, wasStrobe = lightingStrobe;
  bool ap = wasAp, strobe = wasStrobe, horn = lightingHornFlash;
  bool rearFog = lightingRearFogStrobe;
  bool lowBeam = lightingLowBeamFollowStrobe;
  uint8_t mode = lightingBrakeMode;
  uint8_t src = lightingHsSource;
  uint16_t half = lightingHsHalfMs;
  portEXIT_CRITICAL(&lightingSettingsMux);

  if (!server.hasArg("apForcedHighBeam") && !server.hasArg("highBeamStrobe") &&
      !server.hasArg("dynamicBrakeMode") && !server.hasArg("pulseSource") &&
      !server.hasArg("hsSpeed") && !server.hasArg("hornFlash") &&
      !server.hasArg("rearFogStrobe") && !server.hasArg("pilotMode") &&
      !server.hasArg("lowBeamFollow")) {
    server.send(400, "application/json", "{\"error\":\"no-setting\"}");
    return;
  }
  if (server.hasArg("apForcedHighBeam") && !httpBoolArg("apForcedHighBeam", ap)) {
    server.send(400, "application/json", "{\"error\":\"invalid-permission\"}");
    return;
  }
  if (server.hasArg("highBeamStrobe") && !httpBoolArg("highBeamStrobe", strobe)) {
    server.send(400, "application/json", "{\"error\":\"invalid-strobe\"}");
    return;
  }
  if (server.hasArg("rearFogStrobe") && !httpBoolArg("rearFogStrobe", rearFog)) {
    server.send(400, "application/json", "{\"error\":\"invalid-rear-fog-strobe\"}");
    return;
  }
  // 兼容旧页面参数：pilotMode=0 关，非 0 都当开
  if (server.hasArg("pilotMode") && !server.hasArg("rearFogStrobe")) {
    rearFog = server.arg("pilotMode") != "0";
  }
  if (server.hasArg("hornFlash") && !httpBoolArg("hornFlash", horn)) {
    server.send(400, "application/json", "{\"error\":\"invalid-horn-flash\"}");
    return;
  }
  if (server.hasArg("lowBeamFollow") && !httpBoolArg("lowBeamFollow", lowBeam)) {
    server.send(400, "application/json", "{\"error\":\"invalid-low-beam-follow\"}");
    return;
  }
  if (server.hasArg("pulseSource")) {
    const String value = server.arg("pulseSource");
    if (value != "0" && value != "1" && value != "2") {
      server.send(400, "application/json", "{\"error\":\"invalid-pulse-source\"}");
      return;
    }
    src = (uint8_t)value.toInt();
  }
  if (server.hasArg("hsSpeed")) {
    const long value = server.arg("hsSpeed").toInt();
    if (value < (long)LIGHTING_HS2_MIN_HALF_MS || value > (long)LIGHTING_HS2_MAX_HALF_MS) {
      server.send(400, "application/json", "{\"error\":\"invalid-hs-speed\"}");
      return;
    }
    half = (uint16_t)value;
  }
  if (server.hasArg("dynamicBrakeMode")) {
    const String value = server.arg("dynamicBrakeMode");
    if (value != "0" && value != "1" && value != "2") {
      server.send(400, "application/json", "{\"error\":\"invalid-brake-mode\"}");
      return;
    }
    mode = (uint8_t)value.toInt();
  }
  // 车型不再参与校验：有杆推拨杆、无杆长按远光键，运行时按「有没有 0x249」自己分流。
  // 老代码会拿 activeTurnSignalVariant 卡一道，焕新款被配成无杆就直接 409，
  // 表现就是开关点了没反应——那个门已经拆掉。
  if (!lightingSettingsSave(ap, mode, strobe, src, half, horn, rearFog, lowBeam)) {
    server.send(503, "application/json", "{\"error\":\"save-failed-or-busy\"}");
    return;
  }
  httpLightingStats();
}

static void httpLightingTrigger() {
  if (!server.hasArg("action") || server.arg("action") != "rearFogStrobe") {
    server.send(400, "application/json", "{\"error\":\"invalid-action\"}");
    return;
  }
  if (!lightingTriggerRearFog()) {
    server.send(409, "application/json", "{\"error\":\"no-template\"}");
    return;
  }
  httpLightingStats();
}
