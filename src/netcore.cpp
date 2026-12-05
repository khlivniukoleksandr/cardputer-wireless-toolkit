// Мережеве ядро: підключення, сніфер, таблиця пристроїв, ARP/DHCP/mDNS/SSDP/NBNS,
// Network Guard (трафік, ботнет-підозри, ARP-скан, MITM, rogue DHCP, deauth),
// визначення імен, пінг, Wake-on-LAN.
#include "app.h"
#include <WiFiUdp.h>
#include "lwip/ip_addr.h"
#include "lwip/etharp.h"
#include "lwip/netif.h"
#include "lwip/tcpip.h"

// ============================================================
//                    ВИРОБНИКИ ЗА MAC (OUI)
// ============================================================
struct Oui { uint32_t p; const char *v; uint8_t cls; };  // cls: 1=IoT, 2=камера
static const Oui OUIS[] = {
  {0x1CDBD4,"Espressif",1},{0x240AC4,"Espressif",1},{0x2462AB,"Espressif",1},{0x246F28,"Espressif",1},
  {0x24B2DE,"Espressif",1},{0x30AEA4,"Espressif",1},{0x3C6105,"Espressif",1},{0x3C71BF,"Espressif",1},
  {0x40F520,"Espressif",1},{0x483FDA,"Espressif",1},{0x4C11AE,"Espressif",1},{0x500291,"Espressif",1},
  {0x545AA6,"Espressif",1},{0x5CCF7F,"Espressif",1},{0x600194,"Espressif",1},{0x68C63A,"Espressif",1},
  {0x70039F,"Espressif",1},{0x7C9EBD,"Espressif",1},{0x807D3A,"Espressif",1},{0x840D8E,"Espressif",1},
  {0x84CCA8,"Espressif",1},{0x84F3EB,"Espressif",1},{0x8CAAB5,"Espressif",1},{0x94B97E,"Espressif",1},
  {0x98F4AB,"Espressif",1},{0xA020A6,"Espressif",1},{0xA4CF12,"Espressif",1},{0xA47B9D,"Espressif",1},
  {0xAC67B2,"Espressif",1},{0xB4E62D,"Espressif",1},{0xBCDDC2,"Espressif",1},{0xC44F33,"Espressif",1},
  {0xC45BBE,"Espressif",1},{0xC82B96,"Espressif",1},{0xCC50E3,"Espressif",1},{0xD8A01D,"Espressif",1},
  {0xD8BFC0,"Espressif",1},{0xDC4F22,"Espressif",1},{0xE09806,"Espressif",1},{0xE8DB84,"Espressif",1},
  {0xECFABC,"Espressif",1},{0xF008D1,"Espressif",1},{0xF4CFA2,"Espressif",1},{0xFCF5C4,"Espressif",1},
  {0x348518,"Espressif",1},{0x48E729,"Espressif",1},{0x7CDFA1,"Espressif",1},{0x10521C,"Espressif",1},
  {0x083AF2,"Espressif",1},{0x0CB815,"Espressif",1},{0x30C6F7,"Espressif",1},{0x58BF25,"Espressif",1},
  {0x64B708,"Espressif",1},{0x782184,"Espressif",1},{0x943CC6,"Espressif",1},{0xA842E3,"Espressif",1},
  {0xB8D61A,"Espressif",1},{0xC049EF,"Espressif",1},{0xE89F6D,"Espressif",1},{0xEC6260,"Espressif",1},
  {0xF412FA,"Espressif",1},{0x3C8427,"Espressif",1},{0x349454,"Espressif",1},{0x543204,"Espressif",1},
  {0x24DCC3,"Espressif",1},{0x34B472,"Espressif",1},{0x744DBD,"Espressif",1},{0x84FCE6,"Espressif",1},
  {0xA0A3B3,"Espressif",1},{0xC04E30,"Espressif",1},{0xDC5475,"Espressif",1},{0xE465B8,"Espressif",1},
  {0xF0F5BD,"Espressif",1},{0x6055F9,"Espressif",1},{0x80646F,"Espressif",1},{0x4CEBD6,"Espressif",1},
  {0x64E833,"Espressif",1},{0x68B6B3,"Espressif",1},{0xCCDBA7,"Espressif",1},{0xCC7B5C,"Espressif",1},
  {0xD48AFC,"Espressif",1},{0xE05A1B,"Espressif",1},{0xE831CD,"Espressif",1},{0xECDA3B,"Espressif",1},
  {0xF4650B,"Espressif",1},{0x98CDAC,"Espressif",1},{0xB0A732,"Espressif",1},
  {0xB827EB,"Raspberry Pi",0},{0xDCA632,"Raspberry Pi",0},{0xE45F01,"Raspberry Pi",0},{0xD83ADD,"Raspberry Pi",0},
  {0x2CCF67,"Raspberry Pi",0},
  {0x50C7BF,"TP-Link",0},{0x98DAC4,"TP-Link",0},{0x6032B1,"TP-Link",0},{0xB0BE76,"TP-Link",0},
  {0x14CC20,"TP-Link",0},{0xC006C3,"TP-Link",0},{0x54AF97,"TP-Link",0},{0xF4F26D,"TP-Link",0},
  {0xEC086B,"TP-Link",0},{0xA42BB0,"TP-Link",0},{0x30DE4B,"TP-Link",0},{0xD807B6,"TP-Link",0},
  {0x1C61B4,"TP-Link",0},{0x3C846A,"TP-Link",0},{0x788CB5,"TP-Link",0},{0x9C5322,"TP-Link",0},
  {0xEC750C,"TP-Link",0},
  {0x286C07,"Xiaomi",1},{0x640980,"Xiaomi",1},{0x7811DC,"Xiaomi",1},{0x7C49EB,"Xiaomi",1},
  {0x50EC50,"Xiaomi",1},{0x04CF8C,"Xiaomi",1},{0x8CBEBE,"Xiaomi",1},{0x9C9D7E,"Xiaomi",1},
  {0x34CE00,"Xiaomi",1},{0xF0B429,"Xiaomi",1},{0x50642B,"Xiaomi",1},{0x5448E6,"Xiaomi",1},
  {0x3CBD3E,"Xiaomi",1},
  {0xD4A651,"Tuya",1},{0x68572D,"Tuya",1},{0x10D561,"Tuya",1},{0x18DE50,"Tuya",1},
  {0x508A06,"Tuya",1},{0x84E342,"Tuya",1},{0xA09208,"Tuya",1},{0x381F8D,"Tuya",1},
  {0x7CF666,"Tuya",1},{0xCC8CBF,"Tuya",1},{0xFC671F,"Tuya",1},
  {0x4419B6,"Hikvision",2},{0xBCAD28,"Hikvision",2},{0xC056E3,"Hikvision",2},{0x4CBD8F,"Hikvision",2},
  {0x3CEF8C,"Dahua",2},{0x9002A9,"Dahua",2},{0xE0508B,"Dahua",2},{0x2CAA8E,"Wyze",2},
  {0xEC71DB,"Reolink",2},{0x9C8ECD,"Amcrest",2},
  {0xF4F5D8,"Google",0},{0xF4F5E8,"Google",0},{0x546009,"Google",0},{0x3C5AB4,"Google",0},
  {0xD86C63,"Google",0},{0x001A11,"Google",0},{0x74C246,"Amazon",1},{0xF0272D,"Amazon",1},
  {0x44650D,"Amazon",1},{0xFCA667,"Amazon",1},{0x6854FD,"Amazon",1},{0x0C47C9,"Amazon",1},
  {0x00E04C,"Realtek",0},{0xC83A35,"Tenda",0},{0xD83214,"Tenda",0},{0x8CF5A3,"Samsung",0},
  {0x5C0A5B,"Samsung",0},{0xBC72B1,"Samsung",0},{0xF47B5E,"Samsung",0},{0x34145F,"Samsung",0},
  {0x8425DB,"Samsung",0},{0x0017C9,"Samsung",0},{0x00155D,"Microsoft",0},{0x000C29,"VMware",0},
  {0x001132,"Synology",0},{0x90091E,"Ubiquiti",0},{0x245A4C,"Ubiquiti",0},{0x04D9F5,"ASUS",0},
  {0x2C4D54,"ASUS",0},{0x1062EB,"D-Link",0},{0xC8D3A3,"D-Link",0},{0x00177C,"Keenetic",0},
  {0x50FF20,"Keenetic",0},{0x18BB26,"FN-Link",1},{0x6023A4,"AI-Link",1},{0xA88055,"Tuya",1},
  {0x0C7043,"Sony",0},{0x8C1645,"LG",0},{0xA823FE,"LG",0},{0xB42E99,"GIGABYTE",0},{0x00D861,"MSI",0},
};
static const Oui *ouiOf(const uint8_t *m) {
  uint32_t p = ((uint32_t)m[0] << 16) | ((uint32_t)m[1] << 8) | m[2];
  for (auto &o : OUIS)
    if (o.p == p) return &o;
  return nullptr;
}
const char *vendorOf(const uint8_t *m) {
  if (m[0] & 0x02) return "Random MAC";
  const Oui *o = ouiOf(m);
  return o ? o->v : "Unknown";
}
bool isCamVendor(const uint8_t *m) { const Oui *o = ouiOf(m); return o && o->cls == 2; }
bool isIotVendor(const uint8_t *m) { const Oui *o = ouiOf(m); return o && o->cls >= 1; }
String macStr(const uint8_t *m) {
  char b[20];
  snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
  return b;
}
String devLabel(const Dev &d) {
  if (d.name[0]) return d.name;
  if (d.ip) return IPAddress(d.ip).toString();
  return macStr(d.mac);
}

// ============================================================
//                     ТАБЛИЦЯ ПРИСТРОЇВ
// ============================================================
Dev devs[MAX_DEV];
volatile int devCount = 0;
portMUX_TYPE devMux = portMUX_INITIALIZER_UNLOCKED;
Dev devView[MAX_DEV];
int devViewN = 0;

volatile bool bssidValid = false;
uint8_t bssid[6];
uint32_t gwIp = 0;
uint8_t gwMac[6];
volatile bool gwMacValid = false;
volatile uint32_t connDeauthCnt = 0;
float deauthRate = 0;

static int devFindLocked(const uint8_t *m) {
  for (int i = 0; i < devCount; i++)
    if (memcmp(devs[i].mac, m, 6) == 0) return i;
  return -1;
}
static int devAddLocked(const uint8_t *m) {
  int i = devFindLocked(m);
  if (i >= 0) return i;
  if (devCount >= MAX_DEV) {  // витіснити найстаріший неактивний без IP
    uint32_t oldest = UINT32_MAX;
    int vi = -1;
    for (int k = 0; k < devCount; k++) {
      uint32_t t = max(devs[k].lastHeard, devs[k].lastArp);
      if (!devs[k].ip && t < oldest) { oldest = t; vi = k; }
    }
    if (vi < 0) return -1;
    i = vi;
  } else {
    i = devCount;
    devCount = devCount + 1;
  }
  memset(&devs[i], 0, sizeof(Dev));
  memcpy(devs[i].mac, m, 6);
  devs[i].rssiF = NAN;
  devs[i].firstSeen = millis();
  return i;
}
void devClear() {
  portENTER_CRITICAL(&devMux);
  devCount = 0;
  portEXIT_CRITICAL(&devMux);
  gwMacValid = false;
}
void devSnapshot() {
  portENTER_CRITICAL(&devMux);
  devViewN = devCount;
  memcpy(devView, devs, sizeof(Dev) * devViewN);
  portEXIT_CRITICAL(&devMux);
}
int devFindByIp(uint32_t ip) {
  for (int i = 0; i < devViewN; i++)
    if (devView[i].ip == ip) return i;
  return -1;
}

// відкладені тривоги з контексту Wi-Fi задачі
struct PendAlert { uint8_t sev; char cat[6]; char msg[64]; };
static PendAlert pend[8];
static volatile int pendN = 0;
static portMUX_TYPE pendMux = portMUX_INITIALIZER_UNLOCKED;
static void pendAlert(uint8_t sev, const char *cat, const char *msg) {
  portENTER_CRITICAL(&pendMux);
  if (pendN < 8) {
    pend[pendN].sev = sev;
    strlcpy(pend[pendN].cat, cat, 6);
    strlcpy(pend[pendN].msg, msg, 64);
    pendN = pendN + 1;
  }
  portEXIT_CRITICAL(&pendMux);
}
static void flushPend() {
  PendAlert tmp[8];
  int n;
  portENTER_CRITICAL(&pendMux);
  n = pendN;
  memcpy(tmp, pend, sizeof(PendAlert) * n);
  pendN = 0;
  portEXIT_CRITICAL(&pendMux);
  for (int i = 0; i < n; i++) logEvent(tmp[i].sev, tmp[i].cat, "%s", tmp[i].msg);
}
static void ipStr(uint32_t ip, char *b) {
  snprintf(b, 16, "%u.%u.%u.%u", ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, ip >> 24);
}

// ============================================================
//                   СНІФЕР (режим підключення)
// ============================================================
static void snifferCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = p->payload;
  int len = p->rx_ctrl.sig_len;
  if (len < 16) return;
  uint8_t ftype = (f[0] >> 2) & 3, sub = (f[0] >> 4) & 0xF;
  bool toDS = f[1] & 1, fromDS = f[1] & 2;
  if (type == WIFI_PKT_CTRL) {
    if (!(sub == 8 || sub == 9 || sub == 10 || sub == 11)) return;
  } else if (len < 24) {
    return;
  }
  const uint8_t *a1 = f + 4, *a2 = f + 10, *a3 = f + 16;
  int8_t rssi = p->rx_ctrl.rssi;
  uint32_t now = millis();

  if (targetType == T_WIFI && memcmp(a2, targetMac, 6) == 0) pushSample(rssi);
  focusSniff(f, len, rssi);
  if (ftype == 0 && (sub == 12 || sub == 10)) connDeauthCnt = connDeauthCnt + 1;
  if (!bssidValid) return;

  const uint8_t *client = nullptr;
  bool down = false;
  if (ftype == 2) {
    if (toDS && !fromDS && memcmp(a1, bssid, 6) == 0) client = a2;
    else if (fromDS && !toDS && memcmp(a2, bssid, 6) == 0 && !(a1[0] & 1)) { client = a1; down = true; }
  } else if (ftype == 0) {
    if (memcmp(a3, bssid, 6) == 0 && memcmp(a2, bssid, 6) != 0) client = a2;
  } else if (ftype == 1) {
    if (memcmp(a1, bssid, 6) == 0) client = a2;
  }
  if (!client || (client[0] & 1)) return;

  portENTER_CRITICAL(&devMux);
  int i = down ? devFindLocked(client) : devAddLocked(client);
  if (i >= 0) {
    Dev &d = devs[i];
    if (down) { d.dnB += len; d.dnP++; }
    else {
      d.rssi = rssi;
      d.rssiF = isnan(d.rssiF) ? rssi : d.rssiF * 0.8f + rssi * 0.2f;
      d.lastHeard = now;
      d.pkts++;
      if (ftype == 2) {
        if (sub & 4) d.nulP++;          // null / QoS-null: keep-alive без даних
        else { d.upB += len; d.upP++; }
      }
      if (f[1] & 0x08) d.rtyP++;        // повторна передача
    }
  }
  portEXIT_CRITICAL(&devMux);
}

static bool snifferOn = false;
void snifferEnable(bool on) {
  if (on == snifferOn) return;
  if (on) {
    wifi_promiscuous_filter_t flt = {};
    flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA | WIFI_PROMIS_FILTER_MASK_CTRL;
    esp_wifi_set_promiscuous_filter(&flt);
    wifi_promiscuous_filter_t cflt = {};
    cflt.filter_mask = WIFI_PROMIS_CTRL_FILTER_MASK_RTS | WIFI_PROMIS_CTRL_FILTER_MASK_BA |
                       WIFI_PROMIS_CTRL_FILTER_MASK_BAR | WIFI_PROMIS_CTRL_FILTER_MASK_PSPOLL;
    esp_wifi_set_promiscuous_ctrl_filter(&cflt);
    esp_wifi_set_promiscuous_rx_cb(&snifferCb);
  }
  esp_wifi_set_promiscuous(on);
  snifferOn = on;
}

// ============================================================
//         ПЕРЕХОПЛЕННЯ ВХІДНИХ ПАКЕТІВ (ARP/DHCP/mDNS/SSDP/NBNS)
// ============================================================
static netif_input_fn origInput = nullptr;
static uint32_t myNet = 0, myMask = 0, myIpAddr = 0;
static uint32_t lastGwSpoof = 0, lastRogueDhcp = 0, lastConflict = 0;

struct Loc { uint32_t ip; char url[72]; };
static Loc ssdpLoc[12];
static volatile int ssdpLocN = 0;

static void setDevStr(int i, const char *name, const char *info, uint8_t prio) {
  Dev &d = devs[i];
  if (name && name[0] && prio >= d.namePrio) {
    strlcpy(d.name, name, sizeof(d.name));
    d.namePrio = prio;
  }
  if (info && info[0] && (!d.info[0] || prio >= 3)) strlcpy(d.info, info, sizeof(d.info));
}
static void setByIp(uint32_t ip, const char *name, const char *info, uint8_t prio) {
  portENTER_CRITICAL(&devMux);
  for (int i = 0; i < devCount; i++)
    if (devs[i].ip == ip) { setDevStr(i, name, info, prio); break; }
  portEXIT_CRITICAL(&devMux);
}

static void handleArp(const uint8_t *a) {
  uint16_t op = (a[6] << 8) | a[7];
  if (op != 1 && op != 2) return;
  const uint8_t *sha = a + 8;
  uint32_t spa, tpa;
  memcpy(&spa, a + 14, 4);
  memcpy(&tpa, a + 24, 4);
  if (sha[0] & 1) return;
  uint32_t now = millis();
  char msg[64], ipb[16];

  // підміна шлюзу (ARP-спуфінг / MITM)
  if (spa == gwIp && gwIp) {
    if (!gwMacValid) { memcpy(gwMac, sha, 6); gwMacValid = true; }
    else if (memcmp(gwMac, sha, 6) != 0 && now - lastGwSpoof > 30000) {
      lastGwSpoof = now;
      snprintf(msg, sizeof(msg), "MITM? Gateway IP claimed by %02X:%02X:%02X:%02X:%02X:%02X",
               sha[0], sha[1], sha[2], sha[3], sha[4], sha[5]);
      pendAlert(EV_ALERT, "MITM", msg);
      suspectMark(sha, spa, SR_MITM, msg);
    }
  }
  if (!spa || (spa & myMask) != myNet) return;

  int alertKind = 0;
  uint8_t otherMac[6];
  portENTER_CRITICAL(&devMux);
  // конфлікт IP: та сама адреса в іншого MAC
  for (int k = 0; k < devCount; k++) {
    if (devs[k].ip == spa && memcmp(devs[k].mac, sha, 6) != 0) {
      if (now - devs[k].lastArp < 30000) { alertKind = 1; memcpy(otherMac, devs[k].mac, 6); }
      devs[k].ip = 0;
    }
  }
  int i = devAddLocked(sha);
  if (i >= 0) {
    Dev &d = devs[i];
    d.ip = spa;
    d.lastArp = now;
    if (op == 1 && tpa != spa) {  // запит до іншої адреси — облік сканування
      if (now - d.arpWin > 10000) { d.arpWin = now; memset(d.arpBits, 0, sizeof(d.arpBits)); d.arpReq = 0; }
      uint8_t last = tpa >> 24;
      d.arpBits[last >> 5] |= 1u << (last & 31);
      d.arpReq++;
      int distinct = 0;
      for (int k = 0; k < 8; k++) distinct += __builtin_popcount(d.arpBits[k]);
      if ((distinct >= 25 || d.arpReq >= 120) && (!d.lastAlert || now - d.lastAlert > 120000)) {
        d.lastAlert = now;
        alertKind = d.arpReq >= 120 ? 3 : 2;
        memcpy(otherMac, d.mac, 6);
      }
    }
  }
  portEXIT_CRITICAL(&devMux);

  ipStr(spa, ipb);
  if (alertKind == 1 && now - lastConflict > 30000) {
    lastConflict = now;
    snprintf(msg, sizeof(msg), "IP conflict %s: %02X:%02X:%02X.. vs %02X:%02X:%02X..", ipb,
             otherMac[3], otherMac[4], otherMac[5], sha[3], sha[4], sha[5]);
    pendAlert(EV_WARN, "ARP", msg);
    suspectMark(sha, spa, SR_IPCONF, msg);
  } else if (alertKind == 2) {
    snprintf(msg, sizeof(msg), "%s scans network (ARP sweep)%s", ipb, spa == gwIp ? " - router" : "");
    pendAlert(spa == gwIp ? EV_INFO : EV_ALERT, "SCAN", msg);
    if (spa != gwIp) suspectMark(sha, spa, SR_SCAN, msg);
  } else if (alertKind == 3) {
    snprintf(msg, sizeof(msg), "ARP flood from %s", ipb);
    pendAlert(EV_ALERT, "ARP", msg);
    suspectMark(sha, spa, SR_ARPFLOOD, msg);
  }
}

// --- DNS-імена (mDNS) ---
static int dnsName(const uint8_t *msg, int len, int off, char *out, int outLen, int depth = 0) {
  int o = 0, jumpedEnd = -1;
  while (off < len && depth < 8) {
    uint8_t l = msg[off];
    if (l == 0) { off++; break; }
    if ((l & 0xC0) == 0xC0) {
      if (off + 1 >= len) return -1;
      int ptr = ((l & 0x3F) << 8) | msg[off + 1];
      if (jumpedEnd < 0) jumpedEnd = off + 2;
      off = ptr;
      depth++;
      continue;
    }
    off++;
    if (off + l > len) return -1;
    if (o && o < outLen - 1) out[o++] = '.';
    for (int k = 0; k < l && o < outLen - 1; k++) out[o++] = msg[off + k];
    off += l;
  }
  out[o] = 0;
  return jumpedEnd >= 0 ? jumpedEnd : off;
}

static void handleMdns(const uint8_t *m, int len, uint32_t src) {
  if (len < 12 || !(m[2] & 0x80)) return;
  int qd = (m[4] << 8) | m[5];
  int rr = ((m[6] << 8) | m[7]) + ((m[8] << 8) | m[9]) + ((m[10] << 8) | m[11]);
  int off = 12;
  char name[64], rd[64];
  for (int q = 0; q < qd && off < len; q++) {
    off = dnsName(m, len, off, name, sizeof(name));
    if (off < 0) return;
    off += 4;
  }
  char host[24] = "", svc[36] = "";
  uint32_t hostIp = 0;
  for (int r = 0; r < rr && off + 10 <= len; r++) {
    off = dnsName(m, len, off, name, sizeof(name));
    if (off < 0 || off + 10 > len) return;
    uint16_t type = (m[off] << 8) | m[off + 1];
    uint16_t rdl = (m[off + 8] << 8) | m[off + 9];
    int rdo = off + 10;
    if (rdo + rdl > len) return;
    if (type == 1 && rdl == 4) {  // A
      char *dot = strstr(name, ".local");
      if (dot) *dot = 0;
      memcpy(&hostIp, m + rdo, 4);
      strlcpy(host, name, sizeof(host));
      if (hostIp && host[0]) setByIp(hostIp, host, nullptr, 2);
    } else if (type == 12) {  // PTR
      if (dnsName(m, len, rdo, rd, sizeof(rd)) > 0) {
        if (strstr(name, "in-addr.arpa")) {  // зворотний запит → ім'я
          char *dot = strstr(rd, ".local");
          if (dot) *dot = 0;
          setByIp(src, rd, nullptr, 2);
        } else if (name[0] == '_' && !svc[0]) {
          // "_googlecast._tcp.local" або "Instance._airplay._tcp.local"
          const char *s = name[0] == '_' && strstr(name, "_services") ? rd : name;
          const char *u = strchr(s, '_');
          if (u) {
            strlcpy(svc, u + 1, sizeof(svc));
            char *d2 = strchr(svc, '.');
            if (d2) *d2 = 0;
          }
        }
      }
    }
    off = rdo + rdl;
  }
  if (svc[0]) {
    char info[36];
    snprintf(info, sizeof(info), "mDNS: %s", svc);
    setByIp(src, nullptr, info, 1);
  }
}

static void handleDhcp(const uint8_t *d, int len, uint32_t src) {
  if (len < 244 || d[236] != 99 || d[237] != 130 || d[238] != 83 || d[239] != 99) return;
  uint8_t op = d[0];
  const uint8_t *chaddr = d + 28;
  char host[24] = "", vend[36] = "";
  uint32_t server = 0;
  uint8_t mtype = 0;
  int o = 240;
  while (o + 1 < len && d[o] != 255) {
    uint8_t c = d[o];
    if (c == 0) { o++; continue; }
    uint8_t l = d[o + 1];
    if (o + 2 + l > len) break;
    const uint8_t *v = d + o + 2;
    if (c == 12) { int n = min<int>(l, sizeof(host) - 1); memcpy(host, v, n); host[n] = 0; }
    else if (c == 60) { int n = min<int>(l, sizeof(vend) - 1); memcpy(vend, v, n); vend[n] = 0; }
    else if (c == 54 && l == 4) memcpy(&server, v, 4);
    else if (c == 53 && l == 1) mtype = v[0];
    o += 2 + l;
  }
  if (op == 1) {
    if (chaddr[0] & 1) return;
    bool loop = false;
    uint32_t now = millis(), dip = 0;
    portENTER_CRITICAL(&devMux);
    int i = devAddLocked(chaddr);
    if (i >= 0) {
      setDevStr(i, host, vend, 4);
      Dev &d = devs[i];
      if (!d.dhcpWin || now - d.dhcpWin > 60000) { d.dhcpWin = now; d.dhcpN = 0; }
      if (d.dhcpN < 255) d.dhcpN++;
      loop = d.dhcpN == 4;
      dip = d.ip;
    }
    portEXIT_CRITICAL(&devMux);
    if (loop) {
      char msg[64];
      snprintf(msg, sizeof(msg), "DHCP loop: %s asked for IP 4x/min", host[0] ? host : macStr(chaddr).c_str());
      pendAlert(EV_WARN, "DHCP", msg);
      suspectMark(chaddr, dip, SR_DHCPLOOP, msg);
    }
    if (host[0] || vend[0]) {
      char msg[64];
      snprintf(msg, sizeof(msg), "DHCP %s %s", host[0] ? host : "?", vend);
      pendAlert(EV_INFO, "DHCP", msg);
    }
  } else if (op == 2 && (mtype == 2 || mtype == 5)) {
    uint32_t s = server ? server : src;
    if (s && gwIp && s != gwIp && millis() - lastRogueDhcp > 60000) {
      lastRogueDhcp = millis();
      char ipb[16], msg[64];
      ipStr(s, ipb);
      snprintf(msg, sizeof(msg), "Rogue DHCP server %s (router is not)", ipb);
      pendAlert(EV_ALERT, "DHCP", msg);
      uint8_t rm[6];
      bool found = false;
      portENTER_CRITICAL(&devMux);
      for (int k = 0; k < devCount; k++)
        if (devs[k].ip == s) { memcpy(rm, devs[k].mac, 6); found = true; break; }
      portEXIT_CRITICAL(&devMux);
      if (found) suspectMark(rm, s, SR_ROGUEDHCP, msg);
    }
  }
}

static void handleSsdp(const uint8_t *d, int len, uint32_t src) {
  char buf[400];
  int n = min(len, (int)sizeof(buf) - 1);
  memcpy(buf, d, n);
  buf[n] = 0;
  for (int i = 0; i < n; i++) if (buf[i] >= 'a' && buf[i] <= 'z' && (i == 0 || buf[i - 1] == '\n')) buf[i] -= 32;
  char *s = strstr(buf, "\nSERVER:");
  if (!s) s = strstr(buf, "\nServer:");
  if (s) {
    s += 8;
    while (*s == ' ') s++;
    char info[36];
    int k = 0;
    while (*s && *s != '\r' && *s != '\n' && k < 35) info[k++] = *s++;
    info[k] = 0;
    setByIp(src, nullptr, info, 1);
  }
  char *l = strstr(buf, "\nLOCATION:");
  if (!l) l = strstr(buf, "\nLocation:");
  if (l && ssdpLocN < 12) {
    l += 10;
    while (*l == ' ') l++;
    for (int i = 0; i < ssdpLocN; i++) if (ssdpLoc[i].ip == src) return;
    int k = 0;
    char url[72];
    while (*l && *l != '\r' && *l != '\n' && k < 71) url[k++] = *l++;
    url[k] = 0;
    ssdpLoc[ssdpLocN].ip = src;
    strlcpy(ssdpLoc[ssdpLocN].url, url, sizeof(url));
    ssdpLocN = ssdpLocN + 1;
  }
}

static void nbDecode(const uint8_t *enc, char *out) {  // 32 символи → 15 + суфікс
  for (int i = 0; i < 15; i++) out[i] = ((enc[i * 2] - 'A') << 4) | (enc[i * 2 + 1] - 'A');
  out[15] = 0;
  for (int i = 14; i >= 0 && out[i] == ' '; i--) out[i] = 0;
}
static void handleNbns(const uint8_t *d, int len, uint32_t src) {
  if (len < 12) return;
  bool resp = d[2] & 0x80;
  int an = (d[6] << 8) | d[7];
  if (resp && an >= 1 && len > 12 + 34 + 10) {
    int o = 12;
    if (d[o] == 0x20) o += 34; else return;
    uint16_t type = (d[o] << 8) | d[o + 1];
    if (type != 0x21) return;
    o += 10;
    if (o >= len) return;
    int cnt = d[o++];
    for (int i = 0; i < cnt && o + 18 <= len; i++, o += 18) {
      uint8_t suffix = d[o + 15];
      uint16_t flags = (d[o + 16] << 8) | d[o + 17];
      if (suffix == 0x00 && !(flags & 0x8000)) {
        char nm[16];
        memcpy(nm, d + o, 15);
        nm[15] = 0;
        for (int k = 14; k >= 0 && nm[k] == ' '; k--) nm[k] = 0;
        setByIp(src, nm, "NetBIOS (Windows/Samba)", 1);
        return;
      }
    }
  } else if (!resp && len >= 12 + 34) {
    uint8_t opcode = (d[2] >> 3) & 0x0F;
    if ((opcode == 5 || opcode == 8 || opcode == 9) && d[12] == 0x20) {  // реєстрація імені
      char nm[16];
      nbDecode(d + 13, nm);
      if (nm[0]) setByIp(src, nm, nullptr, 1);
    }
  }
}

static void inspect(const uint8_t *e, int len) {
  focusEth(e, len);
  uint16_t et = (e[12] << 8) | e[13];
  if (et == 0x0806 && len >= 42) { handleArp(e + 14); return; }
  if (et != 0x0800 || len < 14 + 28) return;
  const uint8_t *ip = e + 14;
  int ihl = (ip[0] & 0x0F) * 4;
  if (ip[9] != 17 || len < 14 + ihl + 8) return;
  uint32_t src;
  memcpy(&src, ip + 12, 4);
  const uint8_t *u = ip + ihl;
  uint16_t sp = (u[0] << 8) | u[1], dp = (u[2] << 8) | u[3];
  const uint8_t *pl = u + 8;
  int pll = len - (pl - e);
  if (pll <= 0) return;
  if ((sp == 68 && dp == 67) || (sp == 67 && dp == 68)) handleDhcp(pl, pll, src);
  else if (sp == 5353) handleMdns(pl, pll, src);
  else if (sp == 1900) handleSsdp(pl, pll, src);
  else if (sp == 137 || dp == 137) handleNbns(pl, pll, src);
}

static err_t hookInput(struct pbuf *p, struct netif *inp) {
  if (p && p->len >= 42) inspect((const uint8_t *)p->payload, p->len);
  return origInput(p, inp);
}

static struct netif *staNetif() {
  uint32_t me = (uint32_t)WiFi.localIP();
  struct netif *nif = nullptr;
  LOCK_TCPIP_CORE();
  for (struct netif *n = netif_list; n; n = n->next)
    if (netif_is_up(n) && ip4_addr_get_u32(netif_ip4_addr(n)) == me) nif = n;
  if (nif && nif->input != hookInput) {
    origInput = nif->input;
    nif->input = hookInput;
  }
  myMask = (uint32_t)WiFi.subnetMask();
  myIpAddr = me;
  myNet = me & myMask;
  UNLOCK_TCPIP_CORE();
  return nif;
}

// ============================================================
//                    ARP-СКАНУВАННЯ МЕРЕЖІ
// ============================================================
volatile bool arpRunning = false;
static volatile bool arpAbort = false;
volatile int arpProgress = 0;

static bool ipKnown(uint32_t ip) {
  bool f = false;
  portENTER_CRITICAL(&devMux);
  for (int i = 0; i < devCount && !f; i++) f = devs[i].ip == ip;
  portEXIT_CRITICAL(&devMux);
  return f;
}

static void arpScanTask(void *) {
  uint32_t me = (uint32_t)WiFi.localIP();
  struct netif *nif = staNetif();
  if (nif) {
    uint32_t base = me & 0x00FFFFFF;  // /24
    const int rounds = 3;
    for (int r = 0; r < rounds && !arpAbort; r++) {
      for (int h = 1; h < 255 && !arpAbort; h++) {
        uint32_t ip = base | ((uint32_t)h << 24);
        if (ip != me && (r == 0 || !ipKnown(ip))) {
          ip4_addr_t a;
          ip4_addr_set_u32(&a, ip);
          LOCK_TCPIP_CORE();
          etharp_request(nif, &a);
          UNLOCK_TCPIP_CORE();
          delay(4);
        }
        arpProgress = (r * 254 + h) * 100 / (rounds * 254 + 40);
      }
      for (int k = 0; k < 15 && !arpAbort; k++) delay(100);
    }
  }
  arpProgress = 100;
  Serial.printf("ARP scan done: %d devices\n", (int)devCount);
  bool chain = !arpAbort;
  arpRunning = false;
  if (chain) resolverStart();
  vTaskDelete(nullptr);
}
void arpStart() {
  if (arpRunning || !wifiConnected()) return;
  arpAbort = false;
  arpRunning = true;
  arpProgress = 0;
  xTaskCreatePinnedToCore(arpScanTask, "arp", 4096, nullptr, 1, nullptr, 0);
}
void arpStop() {
  arpAbort = true;
  for (int i = 0; i < 200 && (arpRunning || resolverRunning); i++) delay(10);
}

// ============================================================
//         ВИЗНАЧЕННЯ ІМЕН: mDNS reverse, NetBIOS, SSDP/UPnP
// ============================================================
volatile bool resolverRunning = false;

static int dnsQuery(uint8_t *b, const char *name, uint16_t type, uint16_t id) {
  memset(b, 0, 12);
  b[0] = id >> 8; b[1] = id & 0xFF;
  b[5] = 1;  // qdcount
  int o = 12;
  const char *s = name;
  while (*s) {
    const char *dot = strchr(s, '.');
    int l = dot ? dot - s : strlen(s);
    b[o++] = l;
    memcpy(b + o, s, l);
    o += l;
    s += l + (dot ? 1 : 0);
  }
  b[o++] = 0;
  b[o++] = type >> 8; b[o++] = type & 0xFF;
  b[o++] = 0; b[o++] = 1;
  return o;
}

static String xmlTag(const String &x, const char *tag) {
  String open = String("<") + tag + ">";
  int a = x.indexOf(open);
  if (a < 0) return "";
  a += open.length();
  int b = x.indexOf("</", a);
  if (b < 0) return "";
  String v = x.substring(a, b);
  v.trim();
  return v;
}

static void fetchUpnp(uint32_t ip, const char *url) {
  // http://host:port/path
  String u = url;
  if (!u.startsWith("http://")) return;
  u = u.substring(7);
  int sl = u.indexOf('/');
  String hp = sl >= 0 ? u.substring(0, sl) : u;
  String path = sl >= 0 ? u.substring(sl) : "/";
  int colon = hp.indexOf(':');
  uint16_t port = colon >= 0 ? hp.substring(colon + 1).toInt() : 80;
  WiFiClient c;
  if (!c.connect(IPAddress(ip), port, 1200)) return;
  c.printf("GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", path.c_str(), hp.c_str());
  String x;
  uint32_t t0 = millis();
  while (millis() - t0 < 2000 && x.length() < 3000) {
    while (c.available() && x.length() < 3000) x += (char)c.read();
    if (!c.connected() && !c.available()) break;
    delay(5);
  }
  c.stop();
  String fn = xmlTag(x, "friendlyName"), mf = xmlTag(x, "manufacturer"), md = xmlTag(x, "modelName");
  if (fn.length() || md.length()) {
    String info = mf.length() ? mf + " " + md : md;
    setByIp(ip, fn.c_str(), info.c_str(), 3);
  }
}

static void resolverTask(void *) {
  WiFiUDP u;
  u.begin(50123);
  uint8_t b[300];
  // 1) SSDP M-SEARCH (відповіді unicast на наш порт). Лише rootdevice: ssdp:all давав
  //    десятки відповідей від кожного пристрою і з'їдав ~27 КБ купи
  const char *ms = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\nST: upnp:rootdevice\r\n\r\n";
  for (int k = 0; k < 2; k++) {
    u.beginPacket(IPAddress(239, 255, 255, 250), 1900);
    u.write((const uint8_t *)ms, strlen(ms));
    u.endPacket();
    for (int k = 0; k < 10; k++) {
      while (u.parsePacket()) u.flush();
      delay(10);
    }
  }
  // 2) mDNS перелік сервісів (legacy unicast → відповіді на наш порт)
  int n = dnsQuery(b, "_services._dns-sd._udp.local", 12, 0x1234);
  u.beginPacket(IPAddress(224, 0, 0, 251), 5353);
  u.write(b, n);
  u.endPacket();
  // 3) для кожного IP: зворотний mDNS + NetBIOS NBSTAT
  devSnapshot();
  for (int i = 0; i < devViewN; i++) {
    uint32_t ip = devView[i].ip;
    if (!ip || ip == myIpAddr) continue;
    char rev[40];
    snprintf(rev, sizeof(rev), "%u.%u.%u.%u.in-addr.arpa", ip >> 24, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF);
    n = dnsQuery(b, rev, 12, 0x2000 + i);
    u.beginPacket(IPAddress(ip), 5353);
    u.write(b, n);
    u.endPacket();
    // NBSTAT "*"
    uint8_t nb[50] = {0};
    nb[0] = 0x30; nb[1] = i; nb[5] = 1;
    nb[12] = 0x20;
    nb[13] = 'C'; nb[14] = 'K';
    for (int k = 15; k < 45; k++) nb[k] = 'A';
    nb[45] = 0; nb[46] = 0; nb[47] = 0x21; nb[48] = 0; nb[49] = 1;
    u.beginPacket(IPAddress(ip), 137);
    u.write(nb, 50);
    u.endPacket();
    // вичитувати чергу одразу: інакше десятки відповідей (по ~1.6 КБ) з'їдають купу
    for (int k = 0; k < 3; k++) {
      while (u.parsePacket()) u.flush();
      delay(5);
    }
  }
  // чекаємо відповіді (їх розбирає перехоплювач)
  for (int t = 0; t < 300; t++) {
    while (u.parsePacket()) u.flush();
    delay(10);
  }
  u.stop();
  // 4) опис UPnP-пристроїв
  for (int i = 0; i < ssdpLocN; i++) fetchUpnp(ssdpLoc[i].ip, ssdpLoc[i].url);
  devSnapshot();
  int named = 0;
  for (int i = 0; i < devViewN; i++) if (devView[i].name[0] || devView[i].info[0]) named++;
  Serial.printf("Resolver done: %d of %d devices identified\n", named, devViewN);
  for (int i = 0; i < devViewN; i++)
    Serial.printf("  %-15s %s %-11s name=\"%s\" info=\"%s\"\n", devView[i].ip ? IPAddress(devView[i].ip).toString().c_str() : "-",
                  macStr(devView[i].mac).c_str(), vendorOf(devView[i].mac), devView[i].name, devView[i].info);
  resolverRunning = false;
  vTaskDelete(nullptr);
}
void resolverStart() {
  if (resolverRunning || !wifiConnected()) return;
  resolverRunning = true;
  ssdpLocN = 0;
  xTaskCreatePinnedToCore(resolverTask, "resolve", 6144, nullptr, 1, nullptr, 0);
}

// ============================================================
//              NETWORK GUARD — щосекундний аналіз
// ============================================================
static uint32_t connectedAt = 0;
void guardTick() {
  flushPend();
  uint32_t now = millis();
  static uint32_t lastDeauthCnt = 0, lastDeauthAlert = 0;
  static uint8_t deauthHot = 0;
  uint32_t dc = connDeauthCnt;
  deauthRate = dc - lastDeauthCnt;
  lastDeauthCnt = dc;
  if (!wifiConnected()) return;
  if (deauthRate >= 5) deauthHot++; else deauthHot = 0;
  if (deauthHot == 3 && now - lastDeauthAlert > 60000) {
    lastDeauthAlert = now;
    logEvent(EV_ALERT, "DEAUTH", "Deauth/disassoc %d/s on ch%d - WiFi attack?", (int)deauthRate, (int)WiFi.channel());
  }

  struct A { uint8_t kind; uint8_t mac[6]; uint32_t ip; float v; char name[24]; };
  A al[6];
  int an = 0;
  bool settle = now - connectedAt < 45000;  // перші 45 с лише навчаємось
  portENTER_CRITICAL(&devMux);
  for (int i = 0; i < devCount; i++) {
    Dev &d = devs[i];
    d.upRate = d.upB - d.lUpB;
    d.dnRate = d.dnB - d.lDnB;
    d.upPps = d.upP - d.lUpP;
    d.lUpB = d.upB; d.lDnB = d.dnB; d.lUpP = d.upP;
    d.nulPps = d.nulP - d.lNulP;
    uint32_t rty = d.rtyP - d.lRtyP, allF = d.upPps + d.nulPps;
    d.rtyPct = allF > 5 ? 100.0f * rty / allF : 0;
    d.lNulP = d.nulP; d.lRtyP = d.rtyP;
    d.upHist[d.hpos] = (uint16_t)min(65535.0f, d.upRate / 100.0f + (d.upRate > 0 ? 1 : 0));
    d.hpos = (d.hpos + 1) % 30;
    if (now - d.firstSeen > 60000) d.baseUp = d.baseUp * 0.995f + d.upRate * 0.005f;
    else d.baseUp = d.baseUp * 0.9f + d.upRate * 0.1f;
    int kind = 0;
    // великий вихідний потік
    if (d.upRate > 30000) d.hvy++; else d.hvy = 0;
    if (d.hvy == 20) kind = isIotVendor(d.mac) || isCamVendor(d.mac) ? 2 : 1;
    // флуд пакетами
    if (d.upPps > 150) d.fld++; else d.fld = 0;
    if (d.fld == 10) kind = 3;
    // сплеск відносно звичного
    if (now - d.firstSeen > 120000 && d.upRate > 20000 && d.upRate > 10 * max(d.baseUp, 2000.0f)) d.spk++;
    else d.spk = 0;
    if (d.spk == 15) kind = 4;
    // "завислий" клієнт: шквал keep-alive/повторів, роутер майже не відповідає
    if (d.nulPps > 60 && d.rtyPct > 50 && d.dnRate < 500) d.stk++; else d.stk = 0;
    if (d.stk == 15) kind = 8;
    // присутність
    bool pres = (d.lastHeard && now - d.lastHeard < 180000) || (d.lastArp && now - d.lastArp < 180000);
    if (pres != d.present) {
      d.present = pres;
      if (!settle && an < 6) kind = kind ? kind : (pres ? 5 : 6);
    }
    bool info = kind >= 5 && kind <= 6;  // join/left — без обмеження частоти
    if (kind && an < 6 && (info || !d.lastAlert || now - d.lastAlert > (kind == 8 ? 600000u : 120000u))) {
      if (!info) d.lastAlert = now;
      al[an].kind = kind;
      memcpy(al[an].mac, d.mac, 6);
      al[an].ip = d.ip;
      al[an].v = kind == 3 ? d.upPps : kind == 8 ? d.nulPps : d.upRate;
      strlcpy(al[an].name, d.name, 24);
      an++;
    }
  }
  portEXIT_CRITICAL(&devMux);

  static uint32_t lastDbg = 0;
  if (scr == S_GUARD && now - lastDbg > 5000) {
    lastDbg = now;
    devSnapshot();
    Serial.print("  guard|");
    for (int i = 0; i < devViewN; i++)
      if (devView[i].upRate > 500 || devView[i].upPps > 5)
        Serial.printf(" %s up=%dB/s %dpps dn=%dB/s;", devLabel(devView[i]).c_str(), (int)devView[i].upRate,
                      (int)devView[i].upPps, (int)devView[i].dnRate);
    Serial.println();
  }

  for (int k = 0; k < an; k++) {
    A &a = al[k];
    char who[48];
    if (a.name[0]) snprintf(who, sizeof(who), "%s", a.name);
    else if (a.ip) snprintf(who, sizeof(who), "%s", IPAddress(a.ip).toString().c_str());
    else snprintf(who, sizeof(who), "%s", macStr(a.mac).c_str());
    char det[64];
    switch (a.kind) {
      case 1:
        snprintf(det, sizeof(det), "Heavy upload %dkB/s: %s", (int)(a.v / 1000), who);
        logEvent(EV_WARN, "TRAF", "%s", det);
        suspectMark(a.mac, a.ip, SR_HEAVY, det);
        break;
      case 2:
        snprintf(det, sizeof(det), "IoT %s uploads %dkB/s nonstop (camera/bot?)", who, (int)(a.v / 1000));
        logEvent(EV_ALERT, "BOT?", "%s", det);
        suspectMark(a.mac, a.ip, SR_BOT, det);
        break;
      case 3:
        snprintf(det, sizeof(det), "%dpk/s for 10s from %s (flood or video)", (int)a.v, who);
        logEvent(EV_ALERT, "FLOOD", "%s", det);
        suspectMark(a.mac, a.ip, SR_FLOOD, det);
        break;
      case 4:
        snprintf(det, sizeof(det), "Traffic spike %dkB/s: %s", (int)(a.v / 1000), who);
        logEvent(EV_WARN, "SPIKE", "%s", det);
        suspectMark(a.mac, a.ip, SR_SPIKE, det);
        break;
      case 8:
        snprintf(det, sizeof(det), "%s: %d keep-alives/s unanswered - stuck link", who, (int)a.v);
        logEvent(EV_WARN, "STUCK", "%s", det);
        suspectMark(a.mac, a.ip, SR_STUCK, det);
        break;
      case 5: logEvent(EV_INFO, "JOIN", "%s online (%s)", who, vendorOf(a.mac)); break;
      case 6: logEvent(EV_INFO, "LEFT", "%s offline", who); break;
    }
    if (a.kind == 5 || a.kind == 6) {
      String w = who;
      w.replace(",", " ");
      sdAppend("presence.csv", isoTime() + (a.kind == 5 ? ",join," : ",left,") + macStr(a.mac) + "," +
                                  (a.ip ? IPAddress(a.ip).toString() : String("")) + "," + vendorOf(a.mac) + "," + w,
               "datetime,event,mac,ip,vendor,name");
    }
  }
}

// ============================================================
//                    ПІДКЛЮЧЕННЯ ДО WI-FI
// ============================================================
volatile bool gotIp = false;
volatile uint8_t lastDiscReason = 0;
String connSsid, pendPass;
uint32_t connStart = 0;
bool connFailed = false;
String connError;

bool wifiConnected() { return WiFi.status() == WL_CONNECTED && gotIp; }

// BLE та Wi-Fi ділять радіо й пам'ять: на час BLE Wi-Fi вимикається
static bool suspended = false, resumeConnect = false;
bool wifiSuspended() { return suspended; }
void wifiSuspend() {
  if (suspended) return;
  resumeConnect = wifiConnected() || (connSsid.length() && !connFailed);
  arpStop();
  pingStop(pTrack);
  snifferEnable(false);
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  gotIp = false;
  bssidValid = false;
  suspended = true;
}
void wifiResume() {
  if (!suspended) return;
  suspended = false;
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  if (resumeConnect && !creds.empty()) {
    int ci = findCred(connSsid);
    if (ci < 0) ci = 0;
    connSsid = creds[ci].ssid;
    pendPass = creds[ci].pass;
    WiFi.begin(creds[ci].ssid.c_str(), creds[ci].pass.c_str());
  }
}

static void onWifiEvent(arduino_event_id_t e, arduino_event_info_t info) {
  if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    lastDiscReason = info.wifi_sta_disconnected.reason;
    gotIp = false;
    bssidValid = false;
  } else if (e == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    gotIp = true;
    lastDiscReason = 0;
  }
}

void netInit() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.onEvent(onWifiEvent);
}

void onConnected() {
  memcpy(bssid, WiFi.BSSID(), 6);
  bssidValid = true;
  gwIp = (uint32_t)WiFi.gatewayIP();
  connectedAt = millis();
  staNetif();
  snifferEnable(true);
  configTzTime("EET-2EEST,M3.5.0/3,M10.5.0/4", "pool.ntp.org", "time.google.com");
  logEvent(EV_INFO, "WIFI", "Connected %s ip %s ch%d", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(),
           (int)WiFi.channel());
}

void startConnect(const String &ssid, const String &pass) {
  arpStop();
  pingStop(pTrack);
  targetType = T_NONE;
  snifferEnable(false);
  WiFi.disconnect();
  delay(80);
  devClear();
  connSsid = ssid;
  pendPass = pass;
  connStart = millis();
  connFailed = false;
  connError = "";
  lastDiscReason = 0;
  gotIp = false;
  if (pass.length()) WiFi.begin(ssid.c_str(), pass.c_str());
  else WiFi.begin(ssid.c_str());
}

// ============================================================
//                         PING
// ============================================================
PingStat pTrack, pGw, pNet;

static void onPingOk(esp_ping_handle_t h, void *arg) {
  PingStat *ps = (PingStat *)arg;
  uint32_t t = 0;
  esp_ping_get_profile(h, ESP_PING_PROF_TIMEGAP, &t, sizeof(t));
  if (ps->ok == 0) { ps->mn = t; ps->mx = t; ps->avg = t; }
  ps->jit = ps->jit * 0.85f + fabsf((float)t - (float)ps->last) * 0.15f;
  ps->last = t;
  ps->mn = min(ps->mn, t);
  ps->mx = max(ps->mx, t);
  ps->avg = ps->avg * 0.9f + t * 0.1f;
  ps->ok = ps->ok + 1;
  ps->hist[ps->hpos] = (uint16_t)min<uint32_t>(t + 1, 65000);
  ps->hpos = (ps->hpos + 1) % 60;
  ps->lossBits = (ps->lossBits << 1);
  if (ps->lossN < 64) ps->lossN++;
}
static void onPingTo(esp_ping_handle_t, void *arg) {
  PingStat *ps = (PingStat *)arg;
  ps->fail = ps->fail + 1;
  ps->hist[ps->hpos] = 0;
  ps->hpos = (ps->hpos + 1) % 60;
  ps->lossBits = (ps->lossBits << 1) | 1;
  if (ps->lossN < 64) ps->lossN++;
}
float pingLoss(const PingStat &ps) {
  if (!ps.lossN) return 0;
  uint64_t mask = ps.lossN >= 64 ? ~0ULL : ((1ULL << ps.lossN) - 1);
  return 100.0f * __builtin_popcountll(ps.lossBits & mask) / ps.lossN;
}
void pingStop(PingStat &ps) {
  if (!ps.h) return;
  esp_ping_stop(ps.h);
  esp_ping_delete_session(ps.h);
  ps.h = nullptr;
}
void pingStart(PingStat &ps, uint32_t ip, int rate) {
  pingStop(ps);
  ps.ok = 0; ps.fail = 0; ps.last = 0; ps.mn = 0; ps.mx = 0; ps.avg = 0; ps.jit = 0;
  memset(ps.hist, 0, sizeof(ps.hist));
  ps.hpos = 0; ps.lossBits = 0; ps.lossN = 0;
  ps.ip = ip;
  if (!ip || rate <= 0 || !wifiConnected()) return;
  esp_ping_config_t pc = ESP_PING_DEFAULT_CONFIG();
  ip_addr_t a;
  IP_ADDR4(&a, ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF);
  pc.target_addr = a;
  pc.count = ESP_PING_COUNT_INFINITE;
  pc.interval_ms = 1000 / rate;
  pc.timeout_ms = 1000;
  pc.data_size = 16;
  pc.task_stack_size = 3072;
  esp_ping_callbacks_t cb = {};
  cb.cb_args = &ps;
  cb.on_ping_success = onPingOk;
  cb.on_ping_timeout = onPingTo;
  if (esp_ping_new_session(&pc, &cb, &ps.h) == ESP_OK) esp_ping_start(ps.h);
  else ps.h = nullptr;
}

// ============================================================
//                 WAKE-ON-LAN / ЕКСПОРТ
// ============================================================
void sendWol(const uint8_t *mac) {
  uint8_t pkt[102];
  memset(pkt, 0xFF, 6);
  for (int i = 0; i < 16; i++) memcpy(pkt + 6 + i * 6, mac, 6);
  WiFiUDP u;
  u.begin(50124);
  IPAddress bc = WiFi.broadcastIP();
  for (int k = 0; k < 3; k++) {
    u.beginPacket(bc, 9); u.write(pkt, sizeof(pkt)); u.endPacket();
    u.beginPacket(IPAddress(255, 255, 255, 255), 9); u.write(pkt, sizeof(pkt)); u.endPacket();
    delay(20);
  }
  u.stop();
  logEvent(EV_INFO, "WOL", "Wake-on-LAN sent to %s", macStr(mac).c_str());
}

String devicesCsv() {
  devSnapshot();
  String out = "ip,mac,vendor,name,info,rssi,up_Bps,down_Bps,known\r\n";
  char b[256];
  for (int i = 0; i < devViewN; i++) {
    Dev &d = devView[i];
    snprintf(b, sizeof(b), "%s,%s,%s,\"%s\",\"%s\",%d,%d,%d,%d\r\n", d.ip ? IPAddress(d.ip).toString().c_str() : "",
             macStr(d.mac).c_str(), vendorOf(d.mac), d.name, d.info, isnan(d.rssiF) ? 0 : (int)d.rssiF,
             (int)d.upRate, (int)d.dnRate, isKnown(d.mac) ? 1 : 0);
    out += b;
  }
  return out;
}
bool exportDevices() {
  if (!sdOk && !sdInit()) return false;
  devSnapshot();
  String fn = sdNextName("devices", "csv");
  String out = devicesCsv();
  if (!sdWriteText(fn, out)) return false;
  toast("Saved " + fn.substring(fn.lastIndexOf('/') + 1), C_GOOD);
  return true;
}
