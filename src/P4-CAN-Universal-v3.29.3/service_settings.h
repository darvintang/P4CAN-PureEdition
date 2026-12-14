#pragma once
static portMUX_TYPE serviceSettingsMux=portMUX_INITIALIZER_UNLOCKED;
static void serviceSettingsLoad(){}

// ---------------------------------------------------------------------------
// [P4-SVCFIX] Service Mode entry.
//
// Round 1 (svcfix): the request was sent on BODY with an all-zero payload, once,
//   never retried. Fixed by mirroring the live 0x339 template, raising d5 bit7
//   only, and sending on the route that actually carries the car's own 0x339.
//
// Round 2 (legacy / older Model Y compatibility, this revision):
//   On newer 3/Y the car broadcasts 0x339 periodically, so there is always a
//   live template to mirror and the request lands in the car's own slot. On an
//   older Model Y the same module sees *zero* 0x339 on all three routes while
//   parked (observed as 0/0/0 in the panel on that car), while a newer car
//   accepts the mirrored request immediately. Two consequences:
//     - there is no live template, so the documented shape is sent blind - and
//       blind frames were only ever aimed at ONE route (p4CanBusB / CHASSIS);
//     - nobody knows which route the legacy VCSEC accepts the request on.
//   So this revision fans the request out instead of guessing once:
//     A. blind mode (no template) cycles BODY -> CHASSIS -> PARTY, 120 ms apart,
//        up to SERVICE_MODE_MAX_TX frames, so every route is tried many times;
//     B. template mode still mirrors the car's own frame on the template route
//        first, but if the car has not echoed after 1.2 s it also fans out to
//        the two remaining routes 250 ms apart, because on legacy cars the
//        route that carries 0x339 and the route that accepts the request are
//        not necessarily the same connector;
//     C. every send is counted per route so the panel shows exactly where the
//        module tried, and 0x284 d0 bit3 (UI_serviceMode) keeps confirming the
//        success on whichever route delivers it.
//   Nothing is persisted and the whole attempt expires after 12 s.
// ---------------------------------------------------------------------------
static constexpr uint16_t SERVICE_MODE_ID = 0x339u;         // VCSEC_authentication
static constexpr uint16_t SERVICE_MODE_ECHO_ID = 0x284u;    // UI_vehicleModes
static constexpr uint8_t SERVICE_MODE_D5 = 5u;
static constexpr uint8_t SERVICE_MODE_D5_SET = 0x80u;       // d5 bit7 = request
static constexpr uint8_t SERVICE_MODE_D5_CLEAR = 0x7Fu;
static constexpr uint8_t SERVICE_MODE_ECHO_D0 = 0u;
static constexpr uint8_t SERVICE_MODE_ECHO_MASK = 0x08u;    // d0 bit3 UI_serviceMode
static constexpr uint8_t SERVICE_MODE_MAX_TX = 24u;         // 3 routes x 8 tries
static constexpr uint32_t SERVICE_MODE_TEMPLATE_VALID_MS = 1500u;
static constexpr uint32_t SERVICE_MODE_PENDING_TIMEOUT_MS = 12000u;
static constexpr uint32_t SERVICE_MODE_BLIND_RETRY_MS = 120u;
static constexpr uint32_t SERVICE_MODE_FANOUT_DELAY_MS = 1200u;
static constexpr uint32_t SERVICE_MODE_FANOUT_RETRY_MS = 250u;

// Documented on-car shape, used only until (or if) the live frame is captured.
static uint8_t serviceModeTemplate[8] = {0x05u, 0xF1u, 0xFEu, 0x00u, 0x80u, 0x02u, 0x80u, 0x08u};
static uint8_t serviceModeTemplateDlc = 8u;
static bool serviceModeTemplateLive = false;
static uint32_t serviceModeTemplateMs = 0;
static uint8_t serviceModeTemplateBus = 0xFFu;
static bool serviceModePending = false;
static uint8_t serviceModeTxCount = 0;
static uint32_t serviceModeTxOk = 0, serviceModeTxFail = 0;
static bool serviceModeEchoSeen = false;
static uint32_t serviceModeEchoMs = 0;
static uint8_t serviceModeEchoBus = 0xFFu;
static uint32_t serviceModeArmedMs = 0;
static uint32_t serviceModeLastBlindMs = 0;
static uint32_t serviceModeLastFanoutMs = 0;
static uint8_t serviceModeBlindNext = 0;
static uint8_t serviceModeFanoutNext = 0;
static uint16_t serviceModeTxByBus[P4_CAN_COUNT] = {};

// Per physical route sightings of the two frames this feature depends on. The
// request is aimed at the route that actually carries the car's own 0x339
// instead of a hard-coded guess. 0x284 doubles as the vehicle's confirmation.
static uint32_t serviceMode339LastMs[P4_CAN_COUNT] = {};
static uint16_t serviceMode339Count[P4_CAN_COUNT] = {};
static uint16_t serviceMode284Count[P4_CAN_COUNT] = {};
static uint8_t serviceMode339Last[P4_CAN_COUNT][8] = {};

static uint8_t p4CanServiceModeBus(){
  uint8_t best=(uint8_t)p4CanBusB();
  uint32_t bestMs=0u;
  for(uint8_t b=0;b<P4_CAN_COUNT;++b){
    const uint32_t m=serviceMode339LastMs[b];
    if(m==0u)continue;
    if(bestMs==0u||(int32_t)(m-bestMs)>0){bestMs=m;best=b;}
  }
  return best;
}

// Sends the request frame on an explicit route. `fromRx` keeps the CAN receive
// task from ever parking on the barrier: that path uses a non-blocking take and
// a missed attempt is simply retried on the next tick.
static esp_err_t serviceModeTransmitOn(uint8_t bus,bool fromRx){
  const uint32_t epoch=canTxEpochSnapshot();
  if(bus>=P4_CAN_COUNT)return ESP_ERR_INVALID_ARG;
  if(!canTxBarrierMutex||xSemaphoreTake(canTxBarrierMutex,fromRx?0:pdMS_TO_TICKS(100))!=pdTRUE)return ESP_ERR_INVALID_STATE;
  esp_err_t err=ESP_ERR_INVALID_STATE;
  if(!canTxAdministrativeHold&&!canUsbPassive()&&p4CanAllRunning()&&epoch!=0u&&epoch==canTxBarrierState.epoch&&(bus!=P4_BODY||twaiNonSummonAdmissionOpen())){
    CanFrame out;out.bus=bus;out.can_id=SERVICE_MODE_ID;
    portENTER_CRITICAL(&serviceSettingsMux);
    out.can_dlc=serviceModeTemplateDlc<8u?serviceModeTemplateDlc:8u;
    memcpy(out.data,serviceModeTemplate,sizeof(out.data));
    portEXIT_CRITICAL(&serviceSettingsMux);
    out.data[SERVICE_MODE_D5]=(uint8_t)((out.data[SERVICE_MODE_D5]&SERVICE_MODE_D5_CLEAR)|SERVICE_MODE_D5_SET);
    err=p4CanSendFrame(&out);
    portENTER_CRITICAL(&serviceSettingsMux);
    if(err==ESP_OK){
      serviceModeTxOk++;
      if(serviceModeTxCount<255u)serviceModeTxCount++;
      if(serviceModeTxByBus[bus]<0xFFFFu)serviceModeTxByBus[bus]++;
    } else serviceModeTxFail++;
    portEXIT_CRITICAL(&serviceSettingsMux);
  }
  xSemaphoreGive(canTxBarrierMutex);
  return err;
}

static esp_err_t serviceModeTransmit(bool fromRx){
  return serviceModeTransmitOn(p4CanServiceModeBus(),fromRx);
}

// Picks the next route for a blind attempt: rotates over all three connectors
// instead of betting everything on CHASSIS.
static uint8_t serviceModeBlindBus(){
  for(uint8_t i=0;i<(uint8_t)P4_CAN_COUNT;++i){
    const uint8_t b=(uint8_t)((serviceModeBlindNext+i)%(uint8_t)P4_CAN_COUNT);
    if(b==P4_BODY&&!twaiNonSummonAdmissionOpen())continue;
    serviceModeBlindNext=(uint8_t)((b+1u)%(uint8_t)P4_CAN_COUNT);
    return b;
  }
  return p4CanServiceModeBus();
}

// Next route for the template fan-out: skips the route that is already being
// mirrored so the two never duplicate each other.
static uint8_t serviceModeFanoutBus(uint8_t templateBus){
  for(uint8_t i=0;i<(uint8_t)P4_CAN_COUNT;++i){
    const uint8_t b=(uint8_t)((serviceModeFanoutNext+i)%(uint8_t)P4_CAN_COUNT);
    serviceModeFanoutNext=(uint8_t)((b+1u)%(uint8_t)P4_CAN_COUNT);
    if(b==templateBus)continue;
    if(b==P4_BODY&&!twaiNonSummonAdmissionOpen())continue;
    return b;
  }
  return p4CanServiceModeBus();
}
// One armed request per explicit click: an immediate attempt on the primary
// route, then the tick keeps retrying / fanning out until the car confirms or
// the pending window expires. Nothing is persisted: a reboot never replays it.
static esp_err_t serviceSettingsEnter(){
  if(!canTxBarrierMutex||canTxAdministrativeHold||canUsbPassive()||!p4CanAllRunning()||canTxEpochSnapshot()==0u)
    return ESP_ERR_INVALID_STATE;
  portENTER_CRITICAL(&serviceSettingsMux);
  serviceModePending=true;
  serviceModeEchoSeen=false;
  serviceModeEchoBus=0xFFu;
  serviceModeTxCount=0u;
  serviceModeTxByBus[0]=serviceModeTxByBus[1]=serviceModeTxByBus[2]=0u;
  serviceModeArmedMs=(uint32_t)millis();
  serviceModeLastBlindMs=serviceModeArmedMs-0x80000000u;   // let the tick fire at once
  serviceModeLastFanoutMs=serviceModeArmedMs;
  const bool live=serviceModeTemplateLive&&(uint32_t)(serviceModeArmedMs-serviceModeTemplateMs)<=SERVICE_MODE_TEMPLATE_VALID_MS;
  portEXIT_CRITICAL(&serviceSettingsMux);
  serviceModeTransmit(false);
  (void)live;
  return ESP_OK;
}

static void serviceSettingsTick(uint32_t nowMs){
  portENTER_CRITICAL(&serviceSettingsMux);
  const bool pending=serviceModePending;
  const uint8_t count=serviceModeTxCount;
  const uint32_t armed=serviceModeArmedMs;
  const bool live=serviceModeTemplateLive&&(uint32_t)(nowMs-serviceModeTemplateMs)<=SERVICE_MODE_TEMPLATE_VALID_MS;
  const uint32_t lastBlind=serviceModeLastBlindMs;
  const uint32_t lastFanout=serviceModeLastFanoutMs;
  const uint8_t tplBus=serviceModeTemplateBus;
  portEXIT_CRITICAL(&serviceSettingsMux);
  if(!pending)return;
  if((uint32_t)(nowMs-armed)>=SERVICE_MODE_PENDING_TIMEOUT_MS){
    portENTER_CRITICAL(&serviceSettingsMux);serviceModePending=false;portEXIT_CRITICAL(&serviceSettingsMux);
    return;
  }
  if(count>=SERVICE_MODE_MAX_TX)return;
  if(live){
    // The RX hook mirrors one request per stock 0x339 on the template route.
    // If that has not produced the echo after 1.2 s, also try the other routes.
    if((uint32_t)(nowMs-armed)<SERVICE_MODE_FANOUT_DELAY_MS)return;
    if((uint32_t)(nowMs-lastFanout)<SERVICE_MODE_FANOUT_RETRY_MS)return;
    portENTER_CRITICAL(&serviceSettingsMux);serviceModeLastFanoutMs=nowMs;portEXIT_CRITICAL(&serviceSettingsMux);
    serviceModeTransmitOn(serviceModeFanoutBus(tplBus),false);
    return;
  }
  if((uint32_t)(nowMs-lastBlind)<SERVICE_MODE_BLIND_RETRY_MS)return;
  portENTER_CRITICAL(&serviceSettingsMux);serviceModeLastBlindMs=nowMs;portEXIT_CRITICAL(&serviceSettingsMux);
  serviceModeTransmitOn(serviceModeBlindBus(),false);
}

// Called from all three CAN receive paths. Caches the live 0x339 template,
// mirrors one request per stock frame while armed, and watches for the 0x284
// echo that tells us the vehicle actually entered Service Mode.
static void serviceModeObserve(uint8_t bus,uint32_t id,uint8_t dlc,const uint8_t *data,uint32_t epoch,uint32_t ms){
  if(!data||bus>=P4_CAN_COUNT)return;
  if(id==SERVICE_MODE_ID&&dlc>=(uint8_t)(SERVICE_MODE_D5+1u)){
    const uint8_t target=p4CanServiceModeBus();
    portENTER_CRITICAL(&serviceSettingsMux);
    if(serviceMode339Count[bus]<0xFFFFu)serviceMode339Count[bus]++;
    serviceMode339LastMs[bus]=ms;
    memcpy(serviceMode339Last[bus],data,8);
    if(bus==target){
      memcpy(serviceModeTemplate,data,8);
      serviceModeTemplateDlc=dlc;
      serviceModeTemplateLive=true;
      serviceModeTemplateMs=ms;
      serviceModeTemplateBus=bus;
    }
    const bool pending=serviceModePending;
    const uint8_t count=serviceModeTxCount;
    portEXIT_CRITICAL(&serviceSettingsMux);
    (void)epoch;
    if(bus==target&&pending&&count<SERVICE_MODE_MAX_TX)serviceModeTransmitOn(bus,true);
    return;
  }
  if(id==SERVICE_MODE_ECHO_ID&&dlc>=1u&&(data[SERVICE_MODE_ECHO_D0]&SERVICE_MODE_ECHO_MASK)!=0u){
    portENTER_CRITICAL(&serviceSettingsMux);
    if(serviceMode284Count[bus]<0xFFFFu)serviceMode284Count[bus]++;
    serviceModeEchoSeen=true;
    serviceModeEchoMs=ms;
    serviceModeEchoBus=bus;
    serviceModePending=false;
    portEXIT_CRITICAL(&serviceSettingsMux);
    return;
  }
  if(id==SERVICE_MODE_ECHO_ID&&dlc>=1u){
    portENTER_CRITICAL(&serviceSettingsMux);
    if(serviceMode284Count[bus]<0xFFFFu)serviceMode284Count[bus]++;
    portEXIT_CRITICAL(&serviceSettingsMux);
  }
}

// 中文名：车身 / 底盘 / PARTY，供接口与面板直接显示。
static const char *p4CanServiceModeBusName(uint8_t bus){
  return bus==P4_BODY?"BODY":bus==P4_CHASSIS?"CHASSIS":bus==P4_PARTY?"PARTY":"—";
}
