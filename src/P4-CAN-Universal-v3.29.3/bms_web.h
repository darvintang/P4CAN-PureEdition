#pragma once
#include <cerrno>
#include <cstdlib>

// Read-only BMS web API. Values come from bms_decode.h; no CAN TX is performed
// by this file. SOH uses the manually saved initial full-pack capacity.
static void httpBmsStatus() {
  BmsValueState s;
  bmsSnapshot(&s);
  const uint32_t ageMs = s.seen ? (uint32_t)(millis() - s.lastMs) : 0;
  const bool online = s.seen && ageMs < 3000;
  const float manualKwh = bmsInitialCapacityManualSnapshot();
  const bool manualValid = bmsInitialCapacityValueValid(manualKwh);
  const bool bmsInitialValid = s.initialFullPackValid && s.initialFullPackKwh > 1.0f;
  const bool initialValid = manualValid;
  const float initialKwh = manualValid ? manualKwh : 0.0f;
  const bool capacityValid = s.fullPackValid && manualValid && s.fullPackKwh > 1.0f;
  float sohPct = capacityValid ? (s.fullPackKwh / manualKwh) * 100.0f : 0.0f;
  if (sohPct > 100.0f) sohPct = 100.0f;
  const char *initialSource = manualValid ? "manual" : "none";
  char buf[1800];
  snprintf(buf, sizeof(buf),
      "{\"ok\":true,\"online\":%s,\"seen\":%s,\"ageMs\":%lu,\"frames\":%lu,\"busMask\":%u,\"lastBus\":%u,"
      "\"has132\":%s,\"has292\":%s,\"has332\":%s,\"has33A\":%s,\"has312\":%s,\"has212\":%s,\"has352\":%s,"
      "\"packV\":%.2f,\"packA\":%.2f,\"powerKw\":%.2f,\"timeToFullH\":%.3f,"
      "\"socUI\":%.1f,\"socMin\":%.1f,\"socMax\":%.1f,\"socAvg\":%.1f,"
      "\"rangeKm\":%.1f,\"idealRangeKm\":%.1f,\"whKm\":%.1f,\"actualSoc\":%u,\"usableSoc\":%u,"
      "\"cellVMax\":%.3f,\"cellVMin\":%.3f,\"cellMaxIdx\":%u,\"cellMinIdx\":%u,"
      "\"packTMax\":%.2f,\"packTMin\":%.2f,\"thermistorTMax\":%.2f,\"thermistorTMin\":%.2f,\"minPackT\":%.2f,"
      "\"fullPackKwh\":%.2f,\"remainingKwh\":%.2f,"
      "\"initialFullPackKwh\":%.2f,\"initialFullPackBmsKwh\":%.2f,\"initialFullPackManualKwh\":%.2f,"
      "\"sohPct\":%.1f,\"fullPackValid\":%s,\"initialFullPackValid\":%s,\"capacityValid\":%s,"
      "\"initialFullPackBmsValid\":%s,\"initialFullPackManualValid\":%s,\"initialFullPackSource\":\"%s\"}",
      online ? "true" : "false", s.seen ? "true" : "false",
      (unsigned long)ageMs, (unsigned long)s.frames,
      (unsigned)s.busMask, (unsigned)s.lastBus,
      s.has132 ? "true" : "false", s.has292 ? "true" : "false",
      s.has332 ? "true" : "false", s.has33A ? "true" : "false",
      s.has312 ? "true" : "false", s.has212 ? "true" : "false",
      s.has352 ? "true" : "false",
      (double)s.packV, (double)s.packA, (double)s.powerKw, (double)s.timeToFullH,
      (double)s.socUI, (double)s.socMin, (double)s.socMax, (double)s.socAvg,
      (double)s.rangeKm, (double)s.idealRangeKm, (double)s.whKm,
      (unsigned)s.actualSoc, (unsigned)s.usableSoc,
      (double)s.cellVMax, (double)s.cellVMin, (unsigned)s.cellMaxIdx, (unsigned)s.cellMinIdx,
      (double)s.packTMax, (double)s.packTMin, (double)s.thermistorTMax,
      (double)s.thermistorTMin, (double)s.minPackT,
      (double)s.fullPackKwh, (double)s.remainingKwh,
      (double)initialKwh, (double)s.initialFullPackKwh, (double)manualKwh,
      (double)sohPct,
      s.fullPackValid ? "true" : "false",
      initialValid ? "true" : "false",
      capacityValid ? "true" : "false",
      bmsInitialValid ? "true" : "false",
      manualValid ? "true" : "false",
      initialSource);
  server.send(200, "application/json", buf);
}

static void httpBmsInitialCapacityUpdate() {
  if (!server.hasArg("kwh")) {
    server.send(400, "application/json", "{\"error\":\"missing-kwh\"}");
    return;
  }
  const String raw = server.arg("kwh");
  const char *start = raw.c_str();
  char *end = nullptr;
  errno = 0;
  const float kwh = std::strtof(start, &end);
  if (end == start || errno == ERANGE) {
    server.send(400, "application/json", "{\"error\":\"invalid-kwh\"}");
    return;
  }
  while (*end == ' ' || *end == '\t') ++end;
  if (end != start + raw.length() || (kwh != 0.0f && !bmsInitialCapacityValueValid(kwh))) {
    server.send(400, "application/json", "{\"error\":\"invalid-kwh\"}");
    return;
  }
  if (!bmsInitialCapacitySave(kwh)) {
    server.send(503, "application/json", "{\"error\":\"nvs-write-failed\"}");
    return;
  }
  httpBmsStatus();
}
