#pragma once
// ═══════════════════════════════════════════════════════════════════════════
// 中继域名过滤（DNS 层黑白名单）
// ═══════════════════════════════════════════════════════════════════════════
//
// 思路：中继连通后，把 AP 的 DHCP DNS 指到 AP 自己的地址（默认 192.168.4.1），本地起一个
// UDP:53 的小代理：
//   · 黑名单模式：命中列表（含子域后缀）返回 NXDOMAIN，其余转发上游；
//   · 白名单模式：只有命中列表才转发，其余一律 NXDOMAIN；
//   · 关闭：不劫持，DNS 继续用上游路由器下发的地址。
//   · 联网检测：可单独打开，把系统检测域名解析到 P4，再由 80 端口按平台
//     返回 200/204，避免手机把「已连接」误判成「无互联网」。
//
// 只能过滤域名，不做 IP/协议级过滤：ESP32-P4 的内存和转发性能撑不住
// 全量包过滤，域名层已经能挡住 OTA/遥测这类固定域名的请求。
// ═══════════════════════════════════════════════════════════════════════════

#include <WiFi.h>
#include <WiFiUdp.h>
#include <Preferences.h>
#include <esp_netif.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <string.h>

#define P4_FLT_NS "wifi"
#define P4_FLT_MODE_KEY "flt_mode"
#define P4_FLT_BLACK_KEY "flt_black"
#define P4_FLT_WHITE_KEY "flt_white"
#define P4_FLT_PROBE_KEY "flt_probe"
#define P4_FLT_PORTAL_KEY "flt_portal"
#define P4_FLT_MAX_TEXT 3500
#define P4_FLT_FWD_WAIT_MS 70
#define P4_FLT_PROBE_TTL 60

static uint8_t p4FltMode = 0;  // 0 关闭 / 1 黑名单 / 2 白名单
static String p4FltBlack;
static String p4FltWhite;
static bool p4FltProbe = true;  // 联网检测域名由 P4 直接返回成功
static bool p4FltPortal = true;   // 连接后自动打开配置页（强制门户，默认开）
static WiFiUDP p4FltUdp;
static WiFiUDP p4FltFwd;
static bool p4FltStarted = false;
static bool p4FltDhcpSelf = false;
static uint32_t p4FltQueries = 0;
static uint32_t p4FltBlocked = 0;
static uint32_t p4FltProbeHits = 0;
static SemaphoreHandle_t p4FltLock = nullptr;

static void p4FltLockInit() {
  if (!p4FltLock) p4FltLock = xSemaphoreCreateMutex();
}

struct P4FltLockGuard {
  P4FltLockGuard() { if (p4FltLock) xSemaphoreTake(p4FltLock, portMAX_DELAY); }
  ~P4FltLockGuard() { if (p4FltLock) xSemaphoreGive(p4FltLock); }
};

static bool p4FltProbeEnabled() {
  P4FltLockGuard lock;
  return p4FltProbe;
}

static const char *p4FltModeName(uint8_t mode) {
  if (mode == 1) return "black";
  if (mode == 2) return "white";
  return "off";
}

static int p4FltCountLines(const String &txt) {
  int n = 0;
  size_t i = 0;
  while (i < txt.length()) {
    int e = txt.indexOf('\n', i);
    if (e < 0) e = (int)txt.length();
    String line = txt.substring(i, e);
    line.trim();
    if (line.length() && line[0] != '#') n++;
    i = e + 1;
  }
  return n;
}

static void p4FltLoad() {
  p4FltLockInit();
  Preferences p;
  if (!p.begin(P4_FLT_NS, true)) return;
  p4FltMode = p.getUChar(P4_FLT_MODE_KEY, 0);
  p4FltBlack = p.getString(P4_FLT_BLACK_KEY, "");
  p4FltWhite = p.getString(P4_FLT_WHITE_KEY, "");
  p4FltProbe = p.getBool(P4_FLT_PROBE_KEY, true);
  p4FltPortal = p.getBool(P4_FLT_PORTAL_KEY, true);
  const bool portalDefaultMarked = p.getBool("flt_portal_def1", false);
  p.end();
  if (p4FltMode > 2) p4FltMode = 0;
  // 首次升级到默认开启版本：强制打开一次，之后尊重用户手动设置。
  if (!portalDefaultMarked) {
    p4FltPortal = true;
    Preferences w;
    if (w.begin(P4_FLT_NS, false)) {
      w.putBool(P4_FLT_PORTAL_KEY, true);
      w.putBool(P4_FLT_PROBE_KEY, false);
      w.putBool("flt_portal_def1", true);
      w.end();
    }
  }
  // 两个开关目标相反：门户开着时联网检测必须让路，否则手机会判定“有网”而不弹页。
  if (p4FltPortal) p4FltProbe = false;
}

static bool p4FltSave(uint8_t mode, const String &black, const String &white,
                      bool probe, bool portal) {
  Preferences p;
  if (!p.begin(P4_FLT_NS, false)) return false;
  const uint8_t oldMode = p.getUChar(P4_FLT_MODE_KEY, 0u);
  const String oldBlack = p.getString(P4_FLT_BLACK_KEY, "");
  const String oldWhite = p.getString(P4_FLT_WHITE_KEY, "");
  const bool oldProbe = p.getBool(P4_FLT_PROBE_KEY, false);
  const bool oldPortal = p.getBool(P4_FLT_PORTAL_KEY, false);
  bool ok = p.putUChar(P4_FLT_MODE_KEY, mode) == 1;
  if (ok) ok = p.putString(P4_FLT_BLACK_KEY, black) == black.length();
  if (ok) ok = p.putString(P4_FLT_WHITE_KEY, white) == white.length();
  if (ok) ok = p.putBool(P4_FLT_PROBE_KEY, probe);
  if (ok) ok = p.putBool(P4_FLT_PORTAL_KEY, portal);
  if (!ok) {
    // 任一键失败就尽量把旧值写回去，避免重启后加载半套配置。
    p.putUChar(P4_FLT_MODE_KEY, oldMode);
    p.putString(P4_FLT_BLACK_KEY, oldBlack);
    p.putString(P4_FLT_WHITE_KEY, oldWhite);
    p.putBool(P4_FLT_PROBE_KEY, oldProbe);
    p.putBool(P4_FLT_PORTAL_KEY, oldPortal);
  }
  p.end();
  return ok;
}

// 域名后缀匹配：tesla.com 命中 tesla.com 与 *.tesla.com
static bool p4FltMatchList(const String &list, const String &domain) {
  size_t i = 0;
  while (i < list.length()) {
    int e = list.indexOf('\n', i);
    if (e < 0) e = (int)list.length();
    String line = list.substring(i, e);
    line.trim();
    i = e + 1;
    if (!line.length() || line[0] == '#') continue;
    line.toLowerCase();
    if (line.startsWith("*.")) line = line.substring(2);
    if (line.startsWith(".")) line = line.substring(1);
    if (line.length() == 0) continue;
    if (domain == line) return true;
    if (domain.length() > line.length() &&
        domain.endsWith(line) &&
        domain[domain.length() - line.length() - 1] == '.') return true;
  }
  return false;
}

// 系统联网检测域名：这些域名不参与普通黑白名单，直接由 P4 回应，
// 避免严格过滤时手机/电脑把「中继已连接」误判成「无互联网」。
static bool p4FltIsProbeHost(const String &domain) {
  static const char *const hosts[] = {
    "captive.apple.com",
    "connectivitycheck.gstatic.com",
    "connectivitycheck.android.com",
    "clients3.google.com",
    "connect.rom.miui.com",
    "connectivitycheck.platform.hicloud.com",
    "connectivitycheck.platform.hihonorcloud.com",
    "wifi.vivo.com.cn",
    "conn1.oppomobile.com",
    "conn2.oppomobile.com",
    "connectivity.samsung.com.cn",
    "www.msftconnecttest.com",
    "www.msftncsi.com",
    "edge-http.microsoft.com",
    "detectportal.firefox.com",
    "firefox-portal-detection.com",
    "nmcheck.gnome.org",
    "connectivity-check.ubuntu.com",
    "network-test.debian.org",
    "cp.cloudflare.com",
    "connectivitycheck.grapheneos.network",
    "grapheneos.online",
  };
  for (size_t i = 0; i < sizeof(hosts) / sizeof(hosts[0]); ++i) {
    const char *host = hosts[i];
    if (domain.equals(host)) return true;
    const size_t hostLen = strlen(host);
    if (domain.length() > hostLen &&
        domain.endsWith(host) &&
        domain[domain.length() - hostLen - 1] == '.') return true;
  }
  return false;
}

static IPAddress p4FltApIp() {
  IPAddress ip = WiFi.softAPIP();
  if (ip != IPAddress(0, 0, 0, 0)) return ip;
  return IPAddress(192, 168, 4, 1);
}

// 门户只在“没有上游”时接管：中继一连通就让路，避免把真有网的手机也带去登录页。
static bool p4FltPortalActive() {
  return p4FltPortal && !p4UpConnected;
}

// 关闭接管时恢复 DHCP 下发的 DNS：有中继用上游，无中继回到网关（热点自身）。
static void p4FltRestoreDhcpDns() {
  if (p4UpConnected) { p4UpSyncDns(); return; }
  esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!ap) return;
  IPAddress ip = WiFi.softAPIP();
  if (ip == IPAddress(0, 0, 0, 0)) return;
  esp_ip4_addr_t dns = {};
  dns.addr = (uint32_t)ip;
  esp_netif_dhcps_stop(ap);
  esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER,
                         &dns, sizeof(dns));
  esp_netif_dhcps_start(ap);
}

static void p4FltSetDhcpDnsSelf() {
  esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (!ap) return;
  esp_netif_ip_info_t info = {};
  if (esp_netif_get_ip_info(ap, &info) != ESP_OK) return;
  esp_ip4_addr_t dns = info.ip;
  const esp_err_t stopErr = esp_netif_dhcps_stop(ap);
  esp_err_t optionErr = ESP_FAIL;
  if (stopErr == ESP_OK) {
    optionErr = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET,
        ESP_NETIF_DOMAIN_NAME_SERVER, &dns, sizeof(esp_ip4_addr_t));
  }
  const esp_err_t startErr = esp_netif_dhcps_start(ap);
  p4FltDhcpSelf = stopErr == ESP_OK && optionErr == ESP_OK && startErr == ESP_OK;
  if (!p4FltDhcpSelf) {
    // 至少把 DHCP 拉起来，别让客户端因为停 DHCP 后彻底拿不到地址。
    if (stopErr == ESP_OK && startErr != ESP_OK) {
      (void)esp_netif_dhcps_start(ap);
    }
  }
}

static bool p4FltParseQuestion(const uint8_t *buf, int len, char *name,
                               int nameSz, int *qEnd) {
  if (len < 12 || nameSz < 4) return false;
  if ((buf[2] & 0x80) != 0) return false;  // 不是查询
  int off = 12;
  int o = 0;
  while (off < len) {
    const uint8_t lab = buf[off];
    if (lab == 0) { off++; break; }
    if (lab > 63 || off + 1 + (int)lab > len) return false;
    if (o + (int)lab + 2 >= nameSz) return false;
    for (int k = 0; k < (int)lab; k++) {
      char ch = (char)buf[off + 1 + k];
      // 2026-12-11：标签里出现 0 字节或点号一律整包拒绝。
      // 否则 String 会在 0 字节处截断，黑名单看到的是前半段域名，
      // 上游解析的却是另一个名字，白名单可以被这样绕过。
      if (ch == '\0' || ch == '.') return false;
      if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
      name[o++] = ch;
    }
    name[o++] = '.';
    off += 1 + (int)lab;
  }
  if (o > 0 && name[o - 1] == '.') o--;
  name[o] = '\0';
  if (o == 0) return false;
  if (off + 4 > len) return false;
  *qEnd = off + 4;  // qtype + qclass
  return true;
}

static void p4FltReply(const uint8_t *req, int qEnd, IPAddress to, uint16_t port,
                       uint8_t rcode) {
  uint8_t out[512];
  if (qEnd < 12 || qEnd > (int)sizeof(out)) return;
  memcpy(out, req, qEnd);
  out[2] = (uint8_t)(0x80 | (req[2] & 0x01));  // QR=1, 保留 RD
  out[3] = (uint8_t)(0x80 | (rcode & 0x0F));   // RA=1 + rcode
  // 这里只复制了第一个问题，QDCOUNT 必须改成 1；否则头部计数与正文不一致。
  out[4] = 0; out[5] = qEnd > 12 ? 1 : 0;
  out[6] = 0; out[7] = 0;   // ANCOUNT
  out[8] = 0; out[9] = 0;   // NSCOUNT
  out[10] = 0; out[11] = 0; // ARCOUNT
  p4FltUdp.beginPacket(to, port);
  p4FltUdp.write(out, qEnd);
  p4FltUdp.endPacket();
}

static uint16_t p4FltRead16(const uint8_t *p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint16_t p4FltQuestionType(const uint8_t *req, int qEnd) {
  if (qEnd < 4) return 0;
  return p4FltRead16(req + qEnd - 4);
}

// 给检测域名回一个 A 记录，指向 P4 的 AP 地址；HTTP 请求随后由 web 任务
// 在 80 端口按 Host / 路径返回平台期望的 200/204。
static void p4FltReplyA(const uint8_t *req, int qEnd, IPAddress to,
                        uint16_t port, IPAddress ip) {
  uint8_t out[512];
  if (qEnd < 12 || qEnd + 16 > (int)sizeof(out)) return;
  memcpy(out, req, qEnd);
  out[2] = (uint8_t)(0x80 | (req[2] & 0x01));
  out[3] = 0x80;  // RA=1, RCODE=0
  // 只带第一个问题和一个答案，QDCOUNT 固定为 1，避免多问题查询头尾不一致。
  out[4] = 0; out[5] = qEnd > 12 ? 1 : 0;
  out[6] = 0; out[7] = 1;   // ANCOUNT=1
  out[8] = 0; out[9] = 0;
  out[10] = 0; out[11] = 0;
  int p = qEnd;
  out[p++] = 0xC0; out[p++] = 0x0C;  // 指向问题里的域名
  out[p++] = 0x00; out[p++] = 0x01;  // TYPE A
  out[p++] = 0x00; out[p++] = 0x01;  // CLASS IN
  out[p++] = 0x00; out[p++] = 0x00;
  out[p++] = 0x00; out[p++] = P4_FLT_PROBE_TTL;
  out[p++] = 0x00; out[p++] = 0x04;
  out[p++] = ip[0]; out[p++] = ip[1];
  out[p++] = ip[2]; out[p++] = ip[3];
  p4FltUdp.beginPacket(to, port);
  p4FltUdp.write(out, p);
  p4FltUdp.endPacket();
}

static IPAddress p4FltUpstream() {
  IPAddress up = WiFi.dnsIP(0);
  if (up == IPAddress(0, 0, 0, 0)) up = IPAddress(223, 5, 5, 5);
  return up;
}

static void p4FltStart() {
  if (p4FltStarted) return;
  if (!p4FltUdp.begin(53)) return;
  if (!p4FltFwd.begin(49153)) {
    p4FltUdp.stop();
    return;
  }
  p4FltStarted = true;
}

static void p4FltStop() {
  if (!p4FltStarted) return;
  p4FltUdp.stop();
  p4FltFwd.stop();
  p4FltStarted = false;
}

static void p4FltTick() {
  // 门户默认开启后，DNS 任务会在 setup 阶段、AP 还没启动时就运行。
  // 此时动 DHCP server 会让后面的 softAPConfig 失败，表现为整机没有热点。
  // 必须等 p4NetworkStartAp() 成功置位后再接管 DNS/DHCP。
  if (!__atomic_load_n(&p4NetworkApStarted, __ATOMIC_ACQUIRE)) return;
  P4FltLockGuard lock;
  // 关闭 WiFi 时 AP 标志会先清零；已拿到锁的 tick 也不能再重新开 DNS。
  if (!__atomic_load_n(&p4NetworkApStarted, __ATOMIC_ACQUIRE)) return;
  const uint8_t mode = p4FltMode;
  const bool probe = p4FltProbe;
  const bool portal = p4FltPortal && !p4UpConnected;

  // 门户模式不依赖中继：连上热点就接管 DNS。过滤/联网检测仍只在中继连通时接管。
  if (!portal && (!p4UpConnected || (mode == 0 && !probe))) {
    if (p4FltStarted) p4FltStop();
    if (p4FltDhcpSelf) { p4FltRestoreDhcpDns(); p4FltDhcpSelf = false; }
    return;
  }
  p4FltStart();
  if (!p4FltStarted) {
    if (p4FltDhcpSelf) { p4FltRestoreDhcpDns(); p4FltDhcpSelf = false; }
    return;
  }
  if (!p4FltDhcpSelf) {
    static bool dhcpTryStarted = false;
    static uint32_t lastDhcpTryMs = 0u;
    const uint32_t nowMs = (uint32_t)millis();
    if (!dhcpTryStarted || (uint32_t)(nowMs - lastDhcpTryMs) >= 2000u) {
      dhcpTryStarted = true;
      lastDhcpTryMs = nowMs;
      p4FltSetDhcpDnsSelf();
    }
  }

  int sz = p4FltUdp.parsePacket();
  if (sz <= 0) return;
  uint8_t req[512];
  if (sz > (int)sizeof(req)) return;
  const int n = p4FltUdp.read(req, sizeof(req));
  if (n < 12) return;
  IPAddress client = p4FltUdp.remoteIP();
  const uint16_t cport = p4FltUdp.remotePort();
  // 2026-12-11：只服务热点自己的客户端。53 端口原先对上游 Wi-Fi 也开着，
  // 同网段的人可以把 P4 当免费 DNS 代理使。
  const IPAddress apIp = p4FltApIp();
  if (client[0] != apIp[0] || client[1] != apIp[1] || client[2] != apIp[2]) return;

  char name[256];
  int qEnd = 0;
  if (!p4FltParseQuestion(req, n, name, sizeof(name), &qEnd)) return;
  const String domain(name);
  p4FltQueries++;

  // 强制门户：所有 A 查询都指向 P4，手机才会把「登录网络」的页面打开；
  // AAAA/HTTPS 记录返回空答复，促使系统回落到 A。
  if (portal) {
    if (p4FltQuestionType(req, qEnd) == 1) {
      p4FltReplyA(req, qEnd, client, cport, p4FltApIp());
    } else {
      p4FltReply(req, qEnd, client, cport, 0);
    }
    return;
  }

  // 联网检测优先于普通黑白名单：这些域名必须能解析到 P4，后面的 HTTP
  // 处理才能回 200/204。关闭该开关时恢复普通过滤行为。
  if (probe && p4FltIsProbeHost(domain)) {
    p4FltProbeHits++;
    if (p4FltQuestionType(req, qEnd) == 1) {
      p4FltReplyA(req, qEnd, client, cport, p4FltApIp());
    } else {
      // AAAA / HTTPS 等查询返回 NOERROR 空答复，让系统回落到 A 记录。
      p4FltReply(req, qEnd, client, cport, 0);
    }
    return;
  }

  bool blocked = false;
  if (mode == 1) {
    blocked = p4FltMatchList(p4FltBlack, domain);
  } else if (mode == 2) {
    blocked = !p4FltMatchList(p4FltWhite, domain);
  }
  if (blocked) {
    p4FltBlocked++;
    p4FltReply(req, qEnd, client, cport, 3);  // NXDOMAIN
    return;
  }

  // 放行：转发给上游并等一小会儿；局域网 RTT 通常 <10ms。
  const IPAddress up = p4FltUpstream();
  while (p4FltFwd.parsePacket() > 0) {  // 丢弃上一轮超时后迟到的响应
    uint8_t stale[64];
    p4FltFwd.read(stale, sizeof(stale));
  }
  p4FltFwd.beginPacket(up, 53);
  p4FltFwd.write(req, n);
  p4FltFwd.endPacket();
  const uint32_t t0 = (uint32_t)millis();
  while ((uint32_t)(millis() - t0) < P4_FLT_FWD_WAIT_MS) {
    const int rsz = p4FltFwd.parsePacket();
    if (rsz > 0) {
      // 2026-12-11：只认上游 DNS 自己回的包。49153 端口谁都能往里灌，
      // 不校验来源就会被塞入伪造答案。
      if (p4FltFwd.remoteIP() != up || p4FltFwd.remotePort() != 53) {
        uint8_t drop[64];
        p4FltFwd.read(drop, sizeof(drop));
        delay(1);
        continue;
      }
      uint8_t resp[1232];
      const int rn = p4FltFwd.read(resp, sizeof(resp));
      if (rn > 0) {
        // 只转发同一个 DNS 事务 ID 的响应，避免迟到的旧响应串包。
        if (rn < 2 || resp[0] != req[0] || resp[1] != req[1]) {
          delay(1);
          continue;
        }
        // 超过缓冲区时只转能放下的部分，并置 TC，让客户端改用 TCP 重查；
        // 不能把截断报文当完整响应悄悄发出去。
        if (rsz > rn && rn >= 4) resp[2] |= 0x02;
        p4FltUdp.beginPacket(client, cport);
        p4FltUdp.write(resp, rn);
        p4FltUdp.endPacket();
      }
      return;
    }
    delay(1);
  }
  p4FltReply(req, qEnd, client, cport, 2);  // SERVFAIL
}

static String p4FltJsonEsc(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    const char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((unsigned char)c < 0x20) o += ' ';
    else o += c;
  }
  return o;
}

static String p4FltStatusJson() {
  uint8_t mode = 0;
  bool probe = true;
  String black;
  String white;
  {
    P4FltLockGuard lock;
    mode = p4FltMode;
    probe = p4FltProbe;
    black = p4FltBlack;
    white = p4FltWhite;
  }
  String j = "{";
  j += "\"mode\":"; j += (int)mode;
  j += ",\"modeName\":\""; j += p4FltModeName(mode); j += "\"";
  j += ",\"blackCount\":"; j += p4FltCountLines(black);
  j += ",\"whiteCount\":"; j += p4FltCountLines(white);
  j += ",\"probe\":"; j += probe ? "true" : "false";
  j += ",\"portal\":"; j += p4FltPortal ? "true" : "false";
  j += ",\"portalActive\":"; j += p4FltPortalActive() ? "true" : "false";
  j += ",\"probeHits\":"; j += (unsigned long)p4FltProbeHits;
  j += ",\"running\":"; j += (p4FltStarted && (p4FltPortalActive() || (p4UpConnected && (mode != 0 || probe)))) ? "true" : "false";
  j += ",\"dhcpSelf\":"; j += p4FltDhcpSelf ? "true" : "false";
  j += ",\"queries\":"; j += (unsigned long)p4FltQueries;
  j += ",\"blocked\":"; j += (unsigned long)p4FltBlocked;
  j += ",\"black\":\""; j += p4FltJsonEsc(black); j += "\"";
  j += ",\"white\":\""; j += p4FltJsonEsc(white); j += "\"";
  j += "}";
  return j;
}

static bool p4FltSetConfig(uint8_t mode, const String &black, const String &white,
                           bool probe, String *err) {
  if (mode > 2) { if (err) *err = "bad-mode"; return false; }
  if (mode == 1 && p4FltCountLines(black) == 0) {
    if (err) *err = "empty-black";
    return false;
  }
  if (mode == 2 && p4FltCountLines(white) == 0) {
    if (err) *err = "empty-white";
    return false;
  }
  if (black.length() > P4_FLT_MAX_TEXT || white.length() > P4_FLT_MAX_TEXT) {
    if (err) *err = "list-too-long";
    return false;
  }
  bool portalNow = false;
  { P4FltLockGuard lock; portalNow = p4FltPortal; }
  if (probe) portalNow = false;  // 联网检测与门户互斥
  // 先落 NVS，成功后再切换运行时配置，避免 DNS 任务看到半套配置。
  if (!p4FltSave(mode, black, white, probe, portalNow)) {
    if (err) *err = "nvs-write";
    return false;
  }
  P4FltLockGuard lock;
  p4FltMode = mode;
  p4FltBlack = black;
  p4FltWhite = white;
  p4FltProbe = probe;
  p4FltPortal = portalNow;
  if (mode == 0 && !probe && !p4FltPortalActive()) {
    p4FltStop();
    if (p4FltDhcpSelf) { p4FltRestoreDhcpDns(); p4FltDhcpSelf = false; }
  } else if (p4UpConnected || p4FltPortalActive()) {
    p4FltStart();
    if (p4FltStarted) p4FltSetDhcpDnsSelf();
  }
  return true;
}

// 独立开关：只改联网检测响应，不改过滤模式/黑白名单。
static bool p4FltSetProbe(bool probe, String *err) {
  uint8_t mode;
  String black, white;
  {
    P4FltLockGuard lock;
    mode = p4FltMode;
    black = p4FltBlack;
    white = p4FltWhite;
  }
  const bool portalNow = probe ? false : p4FltPortal;  // 开检测就关门户
  if (!p4FltSave(mode, black, white, probe, portalNow)) {
    if (err) *err = "nvs-write";
    return false;
  }
  P4FltLockGuard lock;
  p4FltProbe = probe;
  p4FltPortal = portalNow;
  // 点击即生效：不依赖过滤模式，也不等下个 tick。
  const bool active = p4FltPortalActive() || (p4UpConnected && (mode != 0 || probe));
  if (!active) {
    p4FltStop();
    if (p4FltDhcpSelf) { p4FltRestoreDhcpDns(); p4FltDhcpSelf = false; }
  } else {
    p4FltStart();
    if (p4FltStarted) p4FltSetDhcpDnsSelf();
  }
  return true;
}

// 独立开关：连接热点后自动打开配置页。开启时强制关闭联网检测。
static bool p4FltSetPortal(bool on, String *err) {
  uint8_t mode;
  String black, white;
  {
    P4FltLockGuard lock;
    mode = p4FltMode;
    black = p4FltBlack;
    white = p4FltWhite;
  }
  const bool probeNow = on ? false : p4FltProbe;
  if (!p4FltSave(mode, black, white, probeNow, on)) {
    if (err) *err = "nvs-write";
    return false;
  }
  P4FltLockGuard lock;
  p4FltPortal = on;
  p4FltProbe = probeNow;
  const bool active = p4FltPortalActive() || (p4UpConnected && (mode != 0 || probeNow));
  if (!active) {
    p4FltStop();
    if (p4FltDhcpSelf) { p4FltRestoreDhcpDns(); p4FltDhcpSelf = false; }
  } else {
    p4FltStart();
    if (p4FltStarted) p4FltSetDhcpDnsSelf();
  }
  return true;
}

// loop() 只有 1 s 周期，不能在里面跑 DNS 代理；用独立任务按毫秒级轮询。
static TaskHandle_t p4FltTaskHandle = nullptr;

static void p4FltTask(void *arg) {
  (void)arg;
  for (;;) {
    p4FltTick();
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

static bool p4FltStartTask() {
  if (p4FltTaskHandle) return true;
  return xTaskCreatePinnedToCore(p4FltTask, "dnsFlt", 6144, nullptr, 2,
                                 &p4FltTaskHandle, 0) == pdPASS;
}
