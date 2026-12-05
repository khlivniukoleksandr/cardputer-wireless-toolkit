// Підозрювані пристрої (хто й чому потрапив під підозру) + посилений моніторинг одного пристрою
#include "app.h"

// ======================= ПРИЧИНИ =======================
struct ReasonInfo { const char *tag; uint8_t sev; const char *why; };
static const ReasonInfo REASONS[SR_COUNT] = {
  {"MITM", EV_ALERT, "Claims the router's IP (ARP spoofing) - it may intercept your traffic."},
  {"IP CONFLICT", EV_WARN, "Uses an IP another device already has: misconfig or spoofing."},
  {"SCAN", EV_ALERT, "Asked for 25+ addresses in 10 s: network scanner (nmap, malware or a smart hub)."},
  {"ARP FLOOD", EV_ALERT, "120+ ARP requests in 10 s: aggressive scan or a broken device."},
  {"ROGUE DHCP", EV_ALERT, "Hands out IPs instead of the router: can redirect devices to a fake gateway/DNS."},
  {"UPLOAD", EV_WARN, "Uploads over 30 kB/s for 20 s: backup, video call - or a data leak."},
  {"IOT UPLOAD", EV_ALERT, "Smart device uploads nonstop: camera stream to the cloud or a hijacked bot."},
  {"PKT FLOOD", EV_ALERT, "Over 150 packets/s for 10 s: DDoS-like flood or heavy video streaming."},
  {"SPIKE", EV_WARN, "Traffic 10x above its normal level for 15 s."},
  {"NEW", EV_ALERT, "Not in your known list: a new or unknown device joined the network."},
  {"DHCP LOOP", EV_WARN, "Asks for an IP again and again: rebooting, weak signal or can't get online."},
  {"STUCK LINK", EV_WARN, "Floods keep-alive frames the router doesn't answer: broken WiFi link that wastes airtime. Reboot it / check signal."},
};

struct Suspect {
  uint8_t mac[6];
  uint32_t ip;
  uint32_t first, last;
  uint16_t cnt[SR_COUNT];
  uint8_t lastReason;
  char detail[48];
};
static const int MAX_SUS = 16;
static Suspect sus[MAX_SUS];
static int susN = 0;
static portMUX_TYPE susMux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint8_t susLogPending = 0;
static uint8_t susLogMac[6];

void suspectMark(const uint8_t *mac, uint32_t ip, uint8_t reason, const char *detail) {
  if (!mac || reason >= SR_COUNT) return;
  uint32_t now = millis();
  portENTER_CRITICAL(&devMux);
  for (int i = 0; i < devCount; i++)
    if (memcmp(devs[i].mac, mac, 6) == 0) {
      devs[i].suspT = now ? now : 1;
      if (REASONS[reason].sev > devs[i].suspSev || now - devs[i].suspT > 600000) devs[i].suspSev = REASONS[reason].sev;
      break;
    }
  portEXIT_CRITICAL(&devMux);
  portENTER_CRITICAL(&susMux);
  int k = -1;
  for (int i = 0; i < susN; i++)
    if (memcmp(sus[i].mac, mac, 6) == 0) { k = i; break; }
  if (k < 0) {
    if (susN < MAX_SUS) k = susN++;
    else {  // витіснити найстаріший
      k = 0;
      for (int i = 1; i < susN; i++)
        if (sus[i].last < sus[k].last) k = i;
    }
    memset(&sus[k], 0, sizeof(Suspect));
    memcpy(sus[k].mac, mac, 6);
    sus[k].first = now;
  }
  Suspect &s = sus[k];
  if (ip) s.ip = ip;
  s.last = now;
  if (s.cnt[reason] < 65535) s.cnt[reason]++;
  s.lastReason = reason;
  if (detail) strlcpy(s.detail, detail, sizeof(s.detail));
  portEXIT_CRITICAL(&susMux);
  susLogPending = reason + 1;
  memcpy(susLogMac, mac, 6);
  {
    // запис на SD — поза критичною секцією (localtime_r бере блокування)
    static uint32_t lastLog[SR_COUNT];
    static uint8_t lastMac[SR_COUNT][6];
    if (now - lastLog[reason] > 30000 || !lastLog[reason] || memcmp(lastMac[reason], mac, 6)) {
      lastLog[reason] = now ? now : 1;
      memcpy(lastMac[reason], mac, 6);
      char ln[200];
      char ipb[16] = "";
      if (ip) snprintf(ipb, sizeof(ipb), "%u.%u.%u.%u", (unsigned)(ip & 255), (unsigned)(ip >> 8 & 255), (unsigned)(ip >> 16 & 255), (unsigned)(ip >> 24));
      snprintf(ln, sizeof(ln), "%s,%02X:%02X:%02X:%02X:%02X:%02X,%s,%s,\"%s\"", isoTime().c_str(), mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
               ipb, REASONS[reason].tag, detail ? detail : "");
      sdQueue("suspects.csv", ln, "datetime,mac,ip,reason,detail");
    }
  }
}

int suspectCount() { return susN; }

static int susSnapshot(Suspect *out) {
  portENTER_CRITICAL(&susMux);
  int n = susN;
  memcpy(out, sus, sizeof(Suspect) * n);
  portEXIT_CRITICAL(&susMux);
  std::sort(out, out + n, [](const Suspect &a, const Suspect &b) { return a.last > b.last; });
  return n;
}
static void susRemove(const uint8_t *mac) {
  portENTER_CRITICAL(&susMux);
  for (int i = 0; i < susN; i++)
    if (memcmp(sus[i].mac, mac, 6) == 0) { sus[i] = sus[--susN]; break; }
  portEXIT_CRITICAL(&susMux);
  portENTER_CRITICAL(&devMux);
  for (int i = 0; i < devCount; i++)
    if (memcmp(devs[i].mac, mac, 6) == 0) devs[i].suspT = 0;
  portEXIT_CRITICAL(&devMux);
}
static uint8_t susSev(const Suspect &s) {
  uint8_t v = 0;
  for (int r = 0; r < SR_COUNT; r++)
    if (s.cnt[r] && REASONS[r].sev > v) v = REASONS[r].sev;
  return v;
}
static String ago(uint32_t t) {
  uint32_t s = (millis() - t) / 1000;
  if (s < 60) return String(s) + "s";
  if (s < 3600) return String(s / 60) + "m";
  return String(s / 3600) + "h";
}
static String labelFor(const uint8_t *mac, uint32_t ip) {
  for (int i = 0; i < devViewN; i++)
    if (memcmp(devView[i].mac, mac, 6) == 0) return devLabel(devView[i]);
  return ip ? IPAddress(ip).toString() : macStr(mac);
}
static void wrapLines(std::vector<String> &L, const String &s, int w, const char *indent) {
  String rest = s;
  bool first = true;
  while (rest.length()) {
    int lim = first ? w : w - (int)strlen(indent);
    if ((int)rest.length() <= lim) { L.push_back(first ? rest : String(indent) + rest); break; }
    int cut = rest.lastIndexOf(' ', lim);
    if (cut <= 0) cut = lim;
    L.push_back(first ? rest.substring(0, cut) : String(indent) + rest.substring(0, cut));
    rest = rest.substring(cut);
    rest.trim();
    first = false;
  }
}

// ======================= ПОСИЛЕНИЙ МОНІТОРИНГ =======================
PingStat pFocus;
static volatile bool fOn = false;
static uint8_t fMac[6];
static uint32_t fIp = 0;
static Screen fBack = S_ALERTS;
static portMUX_TYPE fMux = portMUX_INITIALIZER_UNLOCKED;
static bool fPcap = false;

struct FocusStat {
  uint32_t secUpB, secDnB, secUpP, secDnP, secNul, secRty;  // поточна секунда
  uint32_t totUp, data, qos, nullf, mgmt, ctrl, retry, mcast;
  uint32_t sz[4];                                    // розміри вихідних кадрів
  int8_t rMin, rMax, rLast;
  uint32_t pArpReq, pArpRep, pDhcp, pMdns, pSsdp, pNbns, pIpv6, pIcmp, pTcp, pUdpOther, pToMe;
  uint16_t ports[6];
  uint16_t portCnt[6];
  uint32_t arpT[12];
  int arpTN;
};
static FocusStat F;
// посекундна історія (заповнюється в loop)
static uint16_t hUp[60], hDn[60], hPps[60];
static int hPos = 0;
static uint32_t secs = 0, activeSecs = 0, idleRun = 0;
static uint64_t sumUp = 0, sumDn = 0;
static uint32_t peakUp = 0, peakPps = 0;
static uint64_t sumNul = 0;
static uint32_t bursts[16];
static int burstN = 0;
static uint32_t fStart = 0;
static std::vector<String> fProbe;

bool focusActive() { return fOn; }

static void focusReset() {
  portENTER_CRITICAL(&fMux);
  memset(&F, 0, sizeof(F));
  F.rMin = 0;
  F.rMax = -127;
  portEXIT_CRITICAL(&fMux);
  memset(hUp, 0, sizeof(hUp));
  memset(hDn, 0, sizeof(hDn));
  memset(hPps, 0, sizeof(hPps));
  hPos = 0;
  secs = activeSecs = idleRun = 0;
  sumUp = sumDn = 0;
  peakUp = peakPps = 0;
  sumNul = 0;
  burstN = 0;
  fStart = millis();
  fProbe.clear();
}

void openFocus(const uint8_t *mac, uint32_t ip, Screen back) {
  if (!wifiConnected()) { toast("Connect to WiFi first", C_BAD); return; }
  bool same = fOn && memcmp(mac, fMac, 6) == 0;
  if (!same) {
    fOn = false;
    memcpy(fMac, mac, 6);
    focusReset();
  }
  fIp = ip;
  if (!fIp) {
    devSnapshot();
    for (int i = 0; i < devViewN; i++)
      if (memcmp(devView[i].mac, mac, 6) == 0) fIp = devView[i].ip;
  }
  fBack = back;
  fOn = true;
  logEvent(EV_INFO, "FOCUS", "Deep monitoring %s", macStr(mac).c_str());
  go(S_FOCUS);
}

// з Wi-Fi задачі: кожен кадр
void focusSniff(const uint8_t *f, int len, int8_t rssi) {
  if (!fOn) return;
  const uint8_t *a1 = f + 4, *a2 = f + 10;
  bool up = memcmp(a2, fMac, 6) == 0;
  bool dn = !up && memcmp(a1, fMac, 6) == 0;
  if (!up && !dn) return;
  uint8_t ftype = (f[0] >> 2) & 3, sub = (f[0] >> 4) & 0xF;
  portENTER_CRITICAL(&fMux);
  if (up) {
    F.secUpP++;
    F.totUp++;
    if (f[1] & 0x08) { F.retry++; F.secRty++; }
    F.rLast = rssi;
    if (F.rMin == 0 || rssi < F.rMin) F.rMin = rssi;
    if (rssi > F.rMax) F.rMax = rssi;
    if (ftype == 2) {
      if (sub & 4) { F.nullf++; F.secNul++; }
      else {
        F.secUpB += len;
        F.data++;
        if (sub & 8) F.qos++;
        F.sz[len < 128 ? 0 : len < 512 ? 1 : len < 1100 ? 2 : 3]++;
        if (len >= 24 && (f[1] & 1) && (f[16] & 1)) F.mcast++;
      }
    } else if (ftype == 0) F.mgmt++;
    else F.ctrl++;
  } else {
    F.secDnB += len;
    F.secDnP++;
  }
  portEXIT_CRITICAL(&fMux);
  if (fPcap && pcapActive && len > 4) pcapPush(f, len - 4, rssi);
}

// з lwIP: розшифровані кадри, що дійшли до нас (broadcast/multicast/unicast нам)
void focusEth(const uint8_t *e, int len) {
  if (!fOn || memcmp(e + 6, fMac, 6) != 0) return;
  uint16_t et = (e[12] << 8) | e[13];
  portENTER_CRITICAL(&fMux);
  if (et == 0x0806 && len >= 42) {
    uint16_t op = (e[20] << 8) | e[21];
    if (op == 1) {
      F.pArpReq++;
      uint32_t tpa;
      memcpy(&tpa, e + 38, 4);
      bool have = false;
      for (int i = 0; i < F.arpTN; i++)
        if (F.arpT[i] == tpa) have = true;
      if (!have) {
        if (F.arpTN < 12) F.arpT[F.arpTN++] = tpa;
        else { memmove(F.arpT, F.arpT + 1, 11 * 4); F.arpT[11] = tpa; }
      }
    } else F.pArpRep++;
  } else if (et == 0x86DD) F.pIpv6++;
  else if (et == 0x0800 && len >= 34) {
    const uint8_t *ip = e + 14;
    int ihl = (ip[0] & 0x0F) * 4;
    uint32_t dst;
    memcpy(&dst, ip + 16, 4);
    if (dst == (uint32_t)WiFi.localIP()) F.pToMe++;
    if (ip[9] == 1) F.pIcmp++;
    else if (ip[9] == 6) F.pTcp++;
    else if (ip[9] == 17 && len >= 14 + ihl + 8) {
      const uint8_t *u = ip + ihl;
      uint16_t sp = (u[0] << 8) | u[1], dp = (u[2] << 8) | u[3];
      if (dp == 67 || dp == 68) F.pDhcp++;
      else if (dp == 5353 || sp == 5353) F.pMdns++;
      else if (dp == 1900) F.pSsdp++;
      else if (dp == 137 || dp == 138) F.pNbns++;
      else {
        F.pUdpOther++;
        int k = -1, mi = 0;
        for (int i = 0; i < 6; i++) {
          if (F.ports[i] == dp) { k = i; break; }
          if (F.portCnt[i] < F.portCnt[mi]) mi = i;
        }
        if (k < 0) { k = mi; F.ports[k] = dp; F.portCnt[k] = 0; }
        F.portCnt[k]++;
      }
    }
  }
  portEXIT_CRITICAL(&fMux);
}

static void focusVerdict(std::vector<String> &L);
// щосекунди з loop
void focusTick() {
  if (susLogPending) {
    Serial.printf("  sus| %s %s\n", macStr(susLogMac).c_str(), REASONS[susLogPending - 1].tag);
    susLogPending = 0;
  }
  if (!fOn) return;
  static uint32_t last = 0;
  uint32_t now = millis();
  if (now - last < 1000) return;
  last = now;
  portENTER_CRITICAL(&fMux);
  uint32_t ub = F.secUpB, db = F.secDnB, up = F.secUpP, dp = F.secDnP, nul = F.secNul;
  F.secUpB = F.secDnB = F.secUpP = F.secDnP = F.secNul = F.secRty = 0;
  sumNul += nul;
  portEXIT_CRITICAL(&fMux);
  hUp[hPos] = min<uint32_t>(65535, ub / 10);
  hDn[hPos] = min<uint32_t>(65535, db / 10);
  hPps[hPos] = min<uint32_t>(65535, up + dp);
  hPos = (hPos + 1) % 60;
  secs++;
  sumUp += ub;
  sumDn += db;
  peakUp = max(peakUp, ub);
  peakPps = max(peakPps, up);
  // активність: дані, а не лише службові кадри
  bool active = ub > 300 || up - nul > 3;
  if (active) {
    activeSecs++;
    if (idleRun >= 3) {  // початок сплеску після тиші
      if (burstN < 16) bursts[burstN++] = now;
      else { memmove(bursts, bursts + 1, 15 * 4); bursts[15] = now; }
    }
    idleRun = 0;
  } else idleRun++;
  if (secs % 5 == 0) {
    FocusStat s;
    portENTER_CRITICAL(&fMux);
    s = F;
    portEXIT_CRITICAL(&fMux);
    if (secs % 20 == 0) {
      std::vector<String> V;
      focusVerdict(V);
      String all;
      for (auto &x : V) {
        Serial.println("  verdict| " + x);
        if (all.length()) all += " | ";
        all += x;
      }
      all.replace("\"", "'");
      char ln[60];
      snprintf(ln, sizeof(ln), "%lu,%lu,%lu,%lu,%d", (unsigned long)ub, (unsigned long)up, (unsigned long)db,
               (unsigned long)s.retry, (int)secs);
      uint8_t fm[6] = {0};
      focusMacOf(fm);
      sdAppend("focus.csv", isoTime() + "," + macStr(fm) + "," + ln + ",\"" + all + "\"",
               "datetime,mac,up_Bps,up_pps,down_Bps,retries,monitored_s,verdict");
    }
    Serial.printf("  focus| %ds up=%luB/s pps=%lu dn=%luB/s act=%lu%% bursts=%d data=%lu null=%lu mgmt=%lu retry=%lu arpReq=%lu tgts=%d dhcp=%lu mdns=%lu ssdp=%lu v6=%lu udp=%lu tome=%lu ping=%lu rssi=%d\n",
                  (int)secs, (unsigned long)ub, (unsigned long)up, (unsigned long)db, (unsigned long)(activeSecs * 100 / secs), burstN,
                  (unsigned long)s.data, (unsigned long)s.nullf, (unsigned long)s.mgmt, (unsigned long)s.retry,
                  (unsigned long)s.pArpReq, s.arpTN, (unsigned long)s.pDhcp, (unsigned long)s.pMdns, (unsigned long)s.pSsdp,
                  (unsigned long)s.pIpv6, (unsigned long)s.pUdpOther, (unsigned long)s.pToMe, (unsigned long)pFocus.last, (int)s.rLast);
  }
}

static void focusVerdict(std::vector<String> &L) {
  FocusStat s;
  portENTER_CRITICAL(&fMux);
  s = F;
  portEXIT_CRITICAL(&fMux);
  float avgUp = secs ? (float)sumUp / secs : 0;
  float act = secs ? (float)activeSecs / secs : 0;
  int n = 0;
  if (secs < 20) { L.push_back("Collecting... (" + String(secs) + "/20 s)"); return; }
  if (avgUp > 20000 && act > 0.7f) { wrapLines(L, "- Constant upload " + fmtRate(avgUp) + "/s: video stream (camera), backup or data leak.", 38, "  "); n++; }
  else if (avgUp > 3000 && act > 0.5f) { wrapLines(L, "- Steady upload " + fmtRate(avgUp) + "/s: streaming / sync.", 38, "  "); n++; }
  if (burstN >= 4) {
    float m = 0, v = 0;
    int k = burstN - 1;
    for (int i = 1; i < burstN; i++) m += bursts[i] - bursts[i - 1];
    m /= k;
    for (int i = 1; i < burstN; i++) { float d = bursts[i] - bursts[i - 1] - m; v += d * d; }
    float cv = sqrtf(v / k) / max(m, 1.0f);
    if (cv < 0.25f) {
      wrapLines(L, "- Phones home every ~" + String((int)lroundf(m / 1000)) + " s (regular bursts): cloud check-in / C2 beacon.", 38, "  ");
      n++;
    }
  }
  int arpDistinct = s.arpTN;
  if (arpDistinct >= 8) { wrapLines(L, "- ARP-asks many IPs (" + String(arpDistinct) + "+): scanning the LAN.", 38, "  "); n++; }
  if (s.pDhcp >= 3) { wrapLines(L, "- Repeats DHCP (" + String(s.pDhcp) + "x): reconnect loop / no IP.", 38, "  "); n++; }
  uint32_t pkts = s.data + s.nullf;
  float nulRate = secs ? (float)sumNul / secs : 0;
  int rtyPct = s.totUp ? s.retry * 100 / s.totUp : 0;
  float avgDn = secs ? (float)sumDn / secs : 0;
  if (nulRate > 40 && rtyPct > 50) {
    wrapLines(L, "! STUCK LINK: " + String((int)nulRate) + " keep-alive frames/s, " + String(rtyPct) +
                 "% retried, router " + (avgDn < 500 ? String("barely answers") : String("answers little")) +
                 ". It thinks it's connected but the link is broken - wastes airtime. Reboot it or improve its signal.", 38, "  ");
    n++;
  } else {
    if (s.totUp > 50 && rtyPct > 30) { wrapLines(L, "- " + String(rtyPct) + "% retries: weak or noisy link.", 38, "  "); n++; }
    if (pkts > 30 && s.nullf * 100 / pkts > 70 && nulRate < 10) { L.push_back("- Mostly sleeping (power-save)."); n++; }
  }
  if (s.rMax > -127 && s.rMax < -78) { wrapLines(L, "- Weak signal (" + String((int)s.rMax) + " dBm max): far away or behind walls.", 38, "  "); n++; }
  if (s.pSsdp + s.pMdns > 10) { L.push_back("- Advertises itself (SSDP/mDNS)."); n++; }
  if (s.pUdpOther > 20) { L.push_back("- Broadcasts custom UDP (see Proto)."); n++; }
  if (act < 0.1f && avgUp < 300) { L.push_back("- Quiet: almost no traffic."); n++; }
  if (s.data == 0 && (s.pToMe > 10 || pFocus.ok > 10)) {
    wrapLines(L, "- Its data frames are invisible: it uses WiFi 6 (802.11ax) rates the ESP32 can't decode. Only control frames & broadcasts are seen.", 38, "  ");
    n++;
  }
  if (!n) L.push_back("- Nothing unusual so far.");
}

// ======================= ЕКРАН: ПІДОЗРЮВАНІ =======================
static int aSel = 0, aTop = 0;
static bool aDetail = false;
static int dScroll = 0;
static uint8_t aMac[6];

void drawAlerts() {
  static Suspect v[MAX_SUS];
  int n = susSnapshot(v);
  devSnapshot();
  if (!aDetail) {
    char t[32];
    snprintf(t, sizeof(t), "SUSPECTS %d", n);
    drawHeader(t);
    const int y0 = HEAD_H + 1, rowH = 21, rows = 5;
    if (!n) {
      canvas.setTextDatum(middle_center);
      canvas.setFont(&fonts::FreeSansBold9pt7b);
      canvas.setTextColor(C_GOOD);
      canvas.drawString("ALL CLEAR", W / 2, 55);
      canvas.setFont(&fonts::Font0);
      canvas.setTextColor(C_DIM);
      canvas.drawString(wifiConnected() ? "Guard is watching this network" : "Connect to WiFi to start watching", W / 2, 76);
      canvas.setTextDatum(top_left);
      drawHint("`:back");
      return;
    }
    listScroll(aSel, aTop, n, rows);
    uint32_t now = millis();
    for (int r = 0; r < rows && aTop + r < n; r++) {
      const Suspect &s = v[aTop + r];
      int y = y0 + r * rowH;
      bool sel = aTop + r == aSel;
      uint8_t sev = susSev(s);
      uint16_t c = sev == EV_ALERT ? C_BAD : C_WARN;
      if (sel) { canvas.fillRoundRect(2, y + 1, W - 7, rowH - 2, 4, C_PANEL2); canvas.drawRoundRect(2, y + 1, W - 7, rowH - 2, 4, c); }
      bool fresh = now - s.last < 600000;
      if (!fresh || (now / 400) % 2) canvas.fillCircle(9, y + 7, 3, fresh ? c : C_LINE);
      canvas.setFont(&fonts::Font2);
      canvas.setTextDatum(top_left);
      canvas.setTextColor(C_TEXT);
      canvas.drawString(fit(labelFor(s.mac, s.ip), 128), 16, y + 1);
      String tags;
      int tot = 0;
      for (int k = 0; k < SR_COUNT; k++)
        if (s.cnt[k]) { tot += s.cnt[k]; if (tags.length()) tags += ","; tags += REASONS[k].tag; }
      canvas.setFont(&fonts::Font0);
      canvas.setTextColor(c);
      canvas.drawString(fit(tags, 150), 16, y + 13);
      canvas.setTextDatum(top_right);
      canvas.setTextColor(C_DIM);
      canvas.drawString("x" + String(tot) + " " + ago(s.last), W - 8, y + 4);
      canvas.drawString(fit(vendorOf(s.mac), 64), W - 8, y + 13);
      canvas.setTextDatum(top_left);
    }
    drawScrollbar(aTop, rows, n, y0, rows * rowH);
    drawHint("Enter:why F:deep monitor X:dismiss C:clear");
    return;
  }
  // деталі одного підозрюваного
  int k = -1;
  for (int i = 0; i < n; i++)
    if (memcmp(v[i].mac, aMac, 6) == 0) k = i;
  if (k < 0) { aDetail = false; return; }
  const Suspect &s = v[k];
  drawHeader("WHY SUSPICIOUS");
  std::vector<String> L;
  L.push_back(labelFor(s.mac, s.ip));
  L.push_back((s.ip ? IPAddress(s.ip).toString() + "  " : String("")) + macStr(s.mac));
  L.push_back(String("Vendor: ") + vendorOf(s.mac) + (isKnown(s.mac) ? "  [known]" : ""));
  L.push_back("First " + ago(s.first) + " ago, last " + ago(s.last) + " ago");
  if (s.detail[0]) wrapLines(L, String("Last: ") + s.detail, 38, "  ");
  for (int r = 0; r < SR_COUNT; r++) {
    if (!s.cnt[r]) continue;
    L.push_back(String(REASONS[r].sev == EV_ALERT ? "! " : "* ") + REASONS[r].tag + "  x" + String(s.cnt[r]));
    wrapLines(L, String("  ") + REASONS[r].why, 38, "  ");
  }
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  const int rows = 10, y0 = HEAD_H + 2;
  dScroll = constrain(dScroll, 0, max(0, (int)L.size() - rows));
  for (int i = 0; i < rows && i + dScroll < (int)L.size(); i++) {
    const String &t = L[i + dScroll];
    uint16_t c = C_TEXT;
    if (i + dScroll == 0) c = C_ACCENT2;
    else if (t.startsWith("! ")) c = C_BAD;
    else if (t.startsWith("* ")) c = C_WARN;
    else if (t.startsWith("  ") || t.startsWith("Last")) c = C_DIM;
    canvas.setTextColor(c);
    canvas.drawString(t.substring(0, 39), 3, y0 + i * 10);
  }
  drawScrollbar(dScroll, rows, L.size(), y0, rows * 10);
  // кнопка посиленого моніторингу
  canvas.fillRoundRect(W - 84, HINT_Y - 15, 80, 13, 6, C_BAD);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(C_TEXT);
  canvas.drawString("F: DEEP MONITOR", W - 44, HINT_Y - 9);
  canvas.setTextDatum(top_left);
  drawHint("T:track D:dir K:trust X:dismiss `:back");
}

static bool selSuspect(uint8_t *mac, uint32_t &ip) {
  static Suspect v[MAX_SUS];
  int n = susSnapshot(v);
  if (aDetail) {
    for (int i = 0; i < n; i++)
      if (memcmp(v[i].mac, aMac, 6) == 0) { memcpy(mac, v[i].mac, 6); ip = v[i].ip; return true; }
    return false;
  }
  if (aSel >= n) return false;
  memcpy(mac, v[aSel].mac, 6);
  ip = v[aSel].ip;
  return true;
}

void alertsInput(const Input &in) {
  uint8_t mac[6];
  uint32_t ip = 0;
  bool has = selSuspect(mac, ip);
  if (in.back) {
    if (aDetail) aDetail = false;
    else go(S_MENU);
    return;
  }
  if (aDetail) {
    if (in.up) dScroll--;
    if (in.down) dScroll++;
  } else {
    if (in.up) aSel--;
    if (in.down) aSel++;
    if (in.enter && has) { memcpy(aMac, mac, 6); aDetail = true; dScroll = 0; return; }
    if (key(in, 'c')) {
      portENTER_CRITICAL(&susMux);
      susN = 0;
      portEXIT_CRITICAL(&susMux);
      portENTER_CRITICAL(&devMux);
      for (int i = 0; i < devCount; i++) devs[i].suspT = 0;
      portEXIT_CRITICAL(&devMux);
      toast("Cleared");
    }
  }
  if (!has) return;
  if (key(in, 'f') || (aDetail && in.enter)) { openFocus(mac, ip, S_ALERTS); return; }
  if (key(in, 'x')) { susRemove(mac); aDetail = false; toast("Dismissed"); return; }
  if (key(in, 'k')) { addKnown(mac); susRemove(mac); aDetail = false; toast("Trusted & dismissed", C_GOOD); return; }
  if (key(in, 't') || key(in, 'd')) {
    devSnapshot();
    for (int i = 0; i < devViewN; i++)
      if (memcmp(devView[i].mac, mac, 6) == 0) {
        selectWifiTarget(devView[i]);
        if (key(in, 't')) openTracker(); else openDF(S_ALERTS);
        return;
      }
    toast("Device not in table", C_BAD);
  }
}

// ======================= ЕКРАН: ПОСИЛЕНИЙ МОНІТОРИНГ =======================
static int fPage = 0;
static int fScroll = 0;

void focusEnter() {
  if (fIp) pingStart(pFocus, fIp, 2);
  fScroll = 0;
}
void focusLeave() {
  pingStop(pFocus);
  if (fPcap) { pcapStop(); fPcap = false; }
}

static void drawFocusTraffic(const FocusStat &s) {
  uint32_t curUp = hUp[(hPos + 59) % 60] * 10, curDn = hDn[(hPos + 59) % 60] * 10;
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_ACCENT2);
  canvas.drawString("^" + fmtRate(curUp) + "/s", 3, 27);
  canvas.setTextColor(C_ACCENT);
  canvas.drawString("v" + fmtRate(curDn) + "/s", 72, 27);
  canvas.setTextColor(C_DIM);
  canvas.drawString(String(hPps[(hPos + 59) % 60]) + "fr/s", 140, 27);
  if (s.rLast) {
    canvas.setTextColor(rssiColor(s.rLast));
    canvas.setTextDatum(top_right);
    canvas.drawString(String((int)s.rLast) + "dBm", W - 3, 27);
    canvas.setTextDatum(top_left);
  }
  // графік: вгору — вихідний, вниз — вхідний
  const int gx = 3, gy = 64, gh = 26, gw = 180;
  uint32_t mx = 500;
  for (int i = 0; i < 60; i++) mx = max<uint32_t>(mx, max(hUp[i], hDn[i]) * 10);
  canvas.drawFastHLine(gx, gy, gw, C_LINE);
  for (int i = 0; i < 60; i++) {
    int j = (hPos + i) % 60;
    int hu = (int)((uint32_t)hUp[j] * 10 * gh / mx), hd = (int)((uint32_t)hDn[j] * 10 * gh / mx);
    if (hu) canvas.fillRect(gx + i * 3, gy - hu, 2, hu, C_ACCENT2);
    if (hd) canvas.fillRect(gx + i * 3, gy + 1, 2, hd, C_ACCENT);
  }
  canvas.setTextColor(C_DIM);
  canvas.drawString(fmtRate(mx), gx, 37);
  canvas.drawString("60s", gx + gw - 18, gy + gh - 6);
  // розміри пакетів
  const char *sl[4] = {"S", "M", "L", "XL"};
  uint32_t tot = s.sz[0] + s.sz[1] + s.sz[2] + s.sz[3];
  int bx = 190;
  canvas.setTextColor(C_DIM);
  canvas.drawString("sizes", bx, 37);
  for (int k = 0; k < 4; k++) {
    int y = 47 + k * 10;
    int w = tot ? (int)(s.sz[k] * 34 / tot) : 0;
    canvas.fillRect(bx + 16, y + 1, 30, 6, C_PANEL);
    canvas.fillRect(bx + 16, y + 1, min(30, w), 6, C_ACCENT2);
    canvas.setTextColor(C_DIM);
    canvas.drawString(sl[k], bx, y);
  }
  (void)sl;
  float avgUp = secs ? (float)sumUp / secs : 0, avgDn = secs ? (float)sumDn / secs : 0;
  int act = secs ? activeSecs * 100 / secs : 0;
  canvas.setTextColor(C_TEXT);
  canvas.drawString("avg ^" + fmtRate(avgUp) + " v" + fmtRate(avgDn) + "  peak " + fmtRate(peakUp) + "/s", 3, 94);
  canvas.setTextColor(C_DIM);
  canvas.drawString("active " + String(act) + "% of " + String(secs) + "s  bursts " + String(burstN) + "  keepalive " + String(secs ? (int)(sumNul / secs) : 0) + "/s", 3, 104);
  canvas.drawString("ping " + (pFocus.ok ? String(pFocus.last) + "ms loss " + String((int)pingLoss(pFocus)) + "%" : String(fIp ? "..." : "no IP")), 3, 114);
}

static void drawFocusLines(std::vector<String> &L) {
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  const int rows = 9, y0 = 27;
  fScroll = constrain(fScroll, 0, max(0, (int)L.size() - rows));
  for (int i = 0; i < rows && i + fScroll < (int)L.size(); i++) {
    const String &t = L[i + fScroll];
    uint16_t c = C_TEXT;
    if (t.startsWith("#")) c = C_ACCENT;
    else if (t.startsWith("!")) c = C_BAD;
    else if (t.startsWith("  ")) c = C_DIM;
    else if (t.startsWith("-")) c = C_WARN;
    canvas.setTextColor(c);
    canvas.drawString((t.startsWith("#") ? t.substring(1) : t).substring(0, 39), 3, y0 + i * 10);
  }
  drawScrollbar(fScroll, rows, L.size(), y0, rows * 10);
}

void drawFocus() {
  devSnapshot();
  String who = labelFor(fMac, fIp);
  drawHeader(("DEEP: " + who).substring(0, 26).c_str());
  const char *pages[3] = {"TRAFFIC", "PROTOCOLS", "VERDICT"};
  for (int i = 0; i < 3; i++) {
    int x = 3 + i * 79;
    bool a = i == fPage;
    canvas.fillRoundRect(x, 15, 76, 10, 4, a ? C_BAD : C_PANEL);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(a ? C_TEXT : C_DIM);
    canvas.drawString(pages[i], x + 38, 20);
  }
  canvas.setTextDatum(top_left);
  if (fPcap && pcapActive && (millis() / 500) % 2) canvas.fillCircle(W - 6, 6, 3, C_BAD);
  FocusStat s;
  portENTER_CRITICAL(&fMux);
  s = F;
  portEXIT_CRITICAL(&fMux);
  if (fPage == 0) drawFocusTraffic(s);
  else if (fPage == 1) {
    std::vector<String> L;
    uint32_t d = s.data + s.nullf;
    L.push_back("#Radio frames it sent");
    L.push_back("  data " + String(s.data) + " (QoS " + String(s.qos) + ")  null " + String(s.nullf));
    L.push_back("  mgmt " + String(s.mgmt) + "  ctrl " + String(s.ctrl) + "  retry " + String(s.totUp ? s.retry * 100 / s.totUp : 0) + "%");
    L.push_back("  multicast/bcast " + String(s.mcast) + (d ? "  sleep " + String(s.nullf * 100 / d) + "%" : String("")));
    L.push_back("  RSSI " + String((int)s.rMin) + ".." + String((int)s.rMax) + " dBm");
    L.push_back("#Broadcasts it sends (decoded)");
    L.push_back("  ARP req " + String(s.pArpReq) + " reply " + String(s.pArpRep) + "  DHCP " + String(s.pDhcp));
    L.push_back("  mDNS " + String(s.pMdns) + "  SSDP " + String(s.pSsdp) + "  NetBIOS " + String(s.pNbns));
    L.push_back("  IPv6 " + String(s.pIpv6) + "  ICMP " + String(s.pIcmp) + "  TCP " + String(s.pTcp) + "  to me " + String(s.pToMe));
    if (s.pUdpOther) {
      String p = "  UDP ports:";
      for (int i = 0; i < 6; i++)
        if (s.portCnt[i]) p += " " + String(s.ports[i]) + "x" + String(s.portCnt[i]);
      L.push_back(p);
    }
    if (s.arpTN) {
      L.push_back("#ARP looked for (" + String(s.arpTN) + ")");
      String a = " ";
      for (int i = 0; i < s.arpTN; i++) {
        String one = " ." + String(s.arpT[i] >> 24);
        if (a.length() + one.length() > 38) { L.push_back(a); a = " "; }
        a += one;
      }
      if (a.length() > 1) L.push_back(a);
    }
    L.push_back("  (unicast payload is WPA-encrypted)");
    drawFocusLines(L);
  } else {
    std::vector<String> L;
    L.push_back("#Behaviour (" + String(secs) + " s watched)");
    focusVerdict(L);
    // причини з таблиці підозрюваних
    static Suspect v[MAX_SUS];
    int n = susSnapshot(v);
    for (int i = 0; i < n; i++) {
      if (memcmp(v[i].mac, fMac, 6) != 0) continue;
      L.push_back("#Flagged by Guard");
      for (int r = 0; r < SR_COUNT; r++)
        if (v[i].cnt[r]) L.push_back(String("! ") + REASONS[r].tag + " x" + String(v[i].cnt[r]));
    }
    L.push_back("#Identity");
    L.push_back(String("  ") + vendorOf(fMac) + (fMac[0] & 2 ? " (random MAC)" : "") + (isKnown(fMac) ? " [known]" : ""));
    int di = -1;
    for (int i = 0; i < devViewN; i++)
      if (memcmp(devView[i].mac, fMac, 6) == 0) di = i;
    if (di >= 0 && devView[di].info[0]) L.push_back(String("  ") + devView[di].info);
    if (probeIp == fIp) probeTake(fProbe);
    if (probeRunning && probeIp == fIp) L.push_back("#Ports: probing " + String((int)probeProgress) + "%");
    else if (fProbe.size()) {
      L.push_back("#Ports & services");
      for (auto &x : fProbe) L.push_back("  " + x);
    } else L.push_back(fIp ? "  H: probe open ports" : "  (no IP - passive only)");
    drawFocusLines(L);
  }
  drawHint(fPage == 0 ? "Tab:page H:ports P:pcap T:track X:stop" : "Tab:page ;.:scroll H:ports P:pcap X:stop");
}

void focusInput(const Input &in) {
  if (in.back) { go(fBack == S_FOCUS ? S_MENU : fBack); return; }
  if (in.tab) { fPage = (fPage + 1) % 3; fScroll = 0; }
  if (in.up) fScroll--;
  if (in.down) fScroll++;
  if (key(in, 'h')) {
    if (!fIp) toast("No IP for this device", C_BAD);
    else { fProbe.clear(); probeStart(fIp); fPage = 2; toast("Probing ports..."); }
  }
  if (key(in, 'p')) {
    if (fPcap) { pcapStop(); fPcap = false; toast("pcap saved: " + pcapFile, C_GOOD, 2500); }
    else if (pcapStart("focus")) { fPcap = true; toast("Recording this device to SD", C_BAD); }
    else toast("No SD card", C_BAD);
  }
  if (key(in, 'r')) { focusReset(); toast("Stats reset"); }
  if (key(in, 't') || key(in, 'd')) {
    devSnapshot();
    for (int i = 0; i < devViewN; i++)
      if (memcmp(devView[i].mac, fMac, 6) == 0) {
        selectWifiTarget(devView[i]);
        if (key(in, 't')) openTracker(); else openDF(S_FOCUS);
        return;
      }
  }
  if (key(in, 'x')) {
    fOn = false;
    logEvent(EV_INFO, "FOCUS", "Stopped deep monitoring");
    toast("Deep monitoring stopped");
    go(fBack == S_FOCUS ? S_MENU : fBack);
  }
}

bool focusMacOf(uint8_t *mac) {
  if (!fOn) return false;
  memcpy(mac, fMac, 6);
  return true;
}
