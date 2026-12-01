// Екрани: пристрої, трекер, інфо, Guard, пошук камер, діагностика мережі
#include "app.h"

// ======================= ТРЕКЕР: ДАНІ =======================
volatile uint8_t targetType = T_NONE;
uint8_t targetMac[6];
uint32_t targetIp = 0;
char targetName[24] = "";

struct Sample { uint32_t t; int8_t r; };
static const int SAMP_N = 256;
static Sample samples[SAMP_N];
static volatile uint32_t sampHead = 0;
static portMUX_TYPE sampMux = portMUX_INITIALIZER_UNLOCKED;

void pushSample(int8_t rssi) {
  portENTER_CRITICAL(&sampMux);
  samples[sampHead % SAMP_N] = {(uint32_t)millis(), rssi};
  sampHead = sampHead + 1;
  portEXIT_CRITICAL(&sampMux);
  dfPush(rssi);
}

static float kfX = NAN, kfP = 0;
static uint32_t kfLast = 0;
static float winStd = 0;
static uint32_t lastSampleMs = 0;
static int pktRate = 0;
static const int HIST_N = 117;
static int8_t hist[HIST_N];
static int histPos = 0;
static uint32_t histLast = 0;
static int minR = 0, maxR = -127;
static uint32_t lastBeep = 0;

void trackerReset() {
  kfX = NAN; kfP = 0; kfLast = 0; winStd = 0; lastSampleMs = 0; pktRate = 0;
  memset(hist, 0, sizeof(hist)); histPos = 0;
  minR = 0; maxR = -127;
  portENTER_CRITICAL(&sampMux);
  sampHead = 0;
  portEXIT_CRITICAL(&sampMux);
}

void selectWifiTarget(const Dev &d) {
  bool same = targetType == T_WIFI && memcmp(targetMac, d.mac, 6) == 0;
  targetType = T_NONE;
  memcpy(targetMac, d.mac, 6);
  targetIp = d.ip;
  strlcpy(targetName, devLabel(d).c_str(), sizeof(targetName));
  if (!same) trackerReset();
  targetType = T_WIFI;
}
void selectBleTarget(const uint8_t *addr, const char *name) {
  bool same = targetType == T_BLE && memcmp(targetMac, addr, 6) == 0;
  targetType = T_NONE;
  memcpy(targetMac, addr, 6);
  targetIp = 0;
  strlcpy(targetName, name, sizeof(targetName));
  if (!same) trackerReset();
  targetType = T_BLE;
}
void openTracker() {
  if (targetType == T_NONE) { toast("Pick a device first", C_BAD); return; }
  if (targetType == T_WIFI && !wifiConnected()) { toast("WiFi not connected", C_BAD); return; }
  go(S_TRACK);
}
static Screen infoBack = S_DEVICES;
static std::vector<String> probeShown;
static int infoScroll = 0;
void openInfo(Screen back) {
  if (targetType != T_WIFI || !targetIp) { toast("No IP - can't probe", C_BAD); return; }
  infoBack = back;
  infoScroll = 0;
  if (!probeRunning && probeIp != targetIp) { probeShown.clear(); probeStart(targetIp); }
  go(S_INFO);
}

// 75-й перцентиль вікна 1.5 с → фільтр Калмана
static void trackerUpdate() {
  uint32_t now = millis();
  static int8_t buf[SAMP_N];
  int n = 0, cnt1s = 0;
  uint32_t newest = 0;
  portENTER_CRITICAL(&sampMux);
  uint32_t head = sampHead;
  int avail = head < (uint32_t)SAMP_N ? (int)head : SAMP_N;
  for (int k = 0; k < avail; k++) {
    const Sample &s = samples[(head - 1 - k) % SAMP_N];
    uint32_t age = now - s.t;
    if (age > 1500) break;
    buf[n++] = s.r;
    if (age <= 1000) cnt1s++;
    if (s.t > newest) newest = s.t;
  }
  portEXIT_CRITICAL(&sampMux);
  pktRate = cnt1s;
  if (n == 0) return;
  lastSampleMs = newest;
  std::sort(buf, buf + n);
  float z = buf[(n * 3) / 4];
  float mean = 0;
  for (int i = 0; i < n; i++) mean += buf[i];
  mean /= n;
  float var = 0;
  for (int i = 0; i < n; i++) var += (buf[i] - mean) * (buf[i] - mean);
  winStd = sqrtf(var / n);
  if (isnan(kfX)) { kfX = z; kfP = 9; kfLast = now; }
  else {
    float dt = (now - kfLast) / 1000.0f;
    kfLast = now;
    const float Q = 6.0f;
    const float R = 4.0f + 16.0f / (float)max(1, n);
    kfP += Q * dt;
    float K = kfP / (kfP + R);
    kfX += K * (z - kfX);
    kfP *= (1 - K);
  }
  int zi = (int)z;
  if (minR == 0 || zi < minR) minR = zi;
  if (zi > maxR) maxR = zi;
}
static bool trackFresh() { return lastSampleMs && millis() - lastSampleMs < 3000 && !isnan(kfX); }
float trackerRssi() { return trackFresh() ? kfX : NAN; }
static float distOf(float r) { return powf(10.0f, (cfg.rssi1m - r) / (10.0f * ENV_N[cfg.envIdx])); }
static const char *proxText(float r) {
  if (r >= cfg.rssi1m + 3) return "RIGHT HERE";
  if (r >= cfg.rssi1m - 8) return "VERY CLOSE";
  if (r >= cfg.rssi1m - 18) return "CLOSE";
  if (r >= cfg.rssi1m - 28) return "NEAR";
  if (r >= cfg.rssi1m - 40) return "FAR";
  return "VERY FAR";
}

void trackerTick() {
  uint32_t now = millis();
  static uint32_t lastUpd = 0;
  if (targetType != T_NONE && now - lastUpd >= 100) { lastUpd = now; trackerUpdate(); }
  if (now - histLast >= 250) {
    histLast = now;
    hist[histPos] = trackFresh() ? (int8_t)lroundf(kfX) : 0;
    histPos = (histPos + 1) % HIST_N;
  }
  if (scr == S_TRACK && cfg.sound && trackFresh()) {
    float k = constrain((kfX + 95.0f) / 55.0f, 0.0f, 1.0f);
    uint32_t interval = (uint32_t)(1400 - 1330 * k);
    if (now - lastBeep >= interval) {
      lastBeep = now;
      M5Cardputer.Speaker.tone(500 + 2500 * k, 18);
    }
  }
}

// ======================= ЕКРАН: ПРИСТРОЇ =======================
static int devSel = 0, devTop = 0;
static uint8_t devSort = 0;  // 0 сигнал, 1 IP, 2 трафік
static int devOrder[MAX_DEV];

static void sortDevs() {
  uint32_t now = millis();
  for (int i = 0; i < devViewN; i++) devOrder[i] = i;
  std::sort(devOrder, devOrder + devViewN, [&](int ia, int ib) {
    const Dev &a = devView[ia], &b = devView[ib];
    if (devSort == 0) {
      float ra = (a.lastHeard && now - a.lastHeard < 15000 && !isnan(a.rssiF)) ? a.rssiF : -200;
      float rb = (b.lastHeard && now - b.lastHeard < 15000 && !isnan(b.rssiF)) ? b.rssiF : -200;
      if (ra != rb) return ra > rb;
    } else if (devSort == 2) {
      float ta = a.upRate + a.dnRate, tb = b.upRate + b.dnRate;
      if (ta != tb) return ta > tb;
    }
    uint32_t xa = a.ip ? __builtin_bswap32(a.ip) : 0xFFFFFFFF;
    uint32_t xb = b.ip ? __builtin_bswap32(b.ip) : 0xFFFFFFFF;
    if (xa != xb) return xa < xb;
    return memcmp(a.mac, b.mac, 6) < 0;
  });
}

static String devTag(const Dev &d) {
  uint32_t myIp = (uint32_t)WiFi.localIP();
  if (d.ip && d.ip == myIp) return "This device";
  if (bssidValid && memcmp(d.mac, bssid, 6) == 0) return "Access point";
  if (d.ip && d.ip == gwIp) return "Router";
  if (d.info[0]) return d.info;
  return vendorOf(d.mac);
}

void drawDevices() {
  devSnapshot();
  sortDevs();
  char title[40];
  snprintf(title, sizeof(title), "DEVICES %d%s", devViewN, resolverRunning ? " naming.." : "");
  drawHeader(title);
  const int y0 = HEAD_H + 1, rowH = 22, rows = 5;
  if (arpRunning) canvas.fillRect(0, HEAD_H - 1, W * arpProgress / 100, 1, C_ACCENT2);
  if (!devViewN) drawEmpty(arpRunning ? "Scanning network..." : "No devices. Press R", arpRunning);
  listScroll(devSel, devTop, devViewN, rows);
  uint32_t now = millis();
  for (int r = 0; r < rows && devTop + r < devViewN; r++) {
    const Dev &d = devView[devOrder[devTop + r]];
    int y = y0 + r * rowH;
    bool sel = devTop + r == devSel;
    bool tgt = targetType == T_WIFI && memcmp(d.mac, targetMac, 6) == 0;
    bool kn = isKnown(d.mac);
    if (sel) {
      canvas.fillRoundRect(2, y + 1, W - 7, rowH - 2, 4, C_PANEL2);
      canvas.drawRoundRect(2, y + 1, W - 7, rowH - 2, 4, C_ACCENT);
    }
    if (tgt) canvas.fillRect(3, y + 4, 2, rowH - 8, C_ACCENT2);
    canvas.setTextDatum(top_left);
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(d.name[0] ? C_TEXT : d.ip ? C_TEXT : C_DIM);
    String l1 = d.name[0] ? String(d.name) : d.ip ? IPAddress(d.ip).toString() : String("(no IP)");
    canvas.drawString(fit(l1, 104), 8, y + 3);
    canvas.setFont(&fonts::Font0);
    String tag = devTag(d);
    canvas.setTextColor(tag == "Espressif" || isIotVendor(d.mac) ? C_ACCENT2 : tag == "Random MAC" || tag == "Unknown" ? C_DIM : C_ACCENT);
    canvas.drawString(fit(tag, 90), 114, y + 3);
    canvas.setTextColor(C_DIM);
    String l2 = devSort == 2 ? "^" + fmtRate(d.upRate) + " v" + fmtRate(d.dnRate)
                             : (d.name[0] && d.ip ? IPAddress(d.ip).toString() : macStr(d.mac));
    canvas.drawString(l2, 114, y + 12);
    if (kn) { canvas.setTextColor(C_GOOD); canvas.drawString("*", 106, y + 12); }
    // підозріла активність за останні 10 хв — блимаюча точка
    if (d.suspT && now - d.suspT < 600000 && (now / 350) % 2)
      canvas.fillCircle(108, y + 6, 3, d.suspSev >= EV_ALERT ? C_BAD : C_WARN);
    bool heard = d.lastHeard && now - d.lastHeard < 15000 && !isnan(d.rssiF);
    if (heard) {
      int rv = (int)lroundf(d.rssiF);
      drawBars(220, y + 5, rv, rssiColor(rv));
      canvas.setTextColor(rssiColor(rv));
      canvas.setTextDatum(top_right);
      canvas.drawString(String(rv), 218, y + 12);
      canvas.setTextDatum(top_left);
    } else {
      canvas.setTextColor(C_LINE);
      canvas.drawString("--", 222, y + 7);
    }
  }
  drawScrollbar(devTop, rows, devViewN, y0, rows * rowH);
  const char *sorts[] = {"S:sig", "S:ip", "S:traf"};
  String hint = String("Enter:track F:deep I:info K:known ") + sorts[devSort];
  drawHint(hint.c_str());
}

void devicesInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.up) devSel--;
  if (in.down) devSel++;
  bool has = devSel < devViewN;
  const Dev *d = has ? &devView[devOrder[devSel]] : nullptr;
  if (key(in, 'r') && !arpRunning) { arpStart(); toast("Rescanning..."); }
  if (key(in, 'n') && !resolverRunning) { resolverStart(); toast("Resolving names..."); }
  if (key(in, 's')) devSort = (devSort + 1) % 3;
  if (key(in, 'e') && !exportDevices()) toast("No SD card", C_BAD);
  if (key(in, 'k') && d) {
    if (isKnown(d->mac)) toast("Already known");
    else { addKnown(d->mac); toast("Marked as known", C_GOOD); }
  }
  if (key(in, 'w') && d) { sendWol(d->mac); toast("Magic packet sent", C_GOOD); }
  if (key(in, 'f') && d) { openFocus(d->mac, d->ip, S_DEVICES); return; }
  if (key(in, 'i') && d) { selectWifiTarget(*d); openInfo(S_DEVICES); }
  if (in.enter && d) { selectWifiTarget(*d); openTracker(); }
}

// ======================= ЕКРАН: ТРЕКЕР =======================
static void drawGauge(int cx, int cy, int r0, int r1, float val, bool live) {
  canvas.fillArc(cx, cy, r0, r1, 180, 360, C_PANEL2);
  float t = constrain((val + 95.0f) / 60.0f, 0.0f, 1.0f);
  if (live) {
    float end = 180 + 180 * t;
    for (float a = 180; a < end; a += 4) {
      float tt = (a - 180) / 180.0f;
      canvas.fillArc(cx, cy, r0, r1, a, min(a + 4.5f, end), rssiColor(-95 + 60 * tt));
    }
    float ar = end * PI / 180;
    float rm = (r1 + r0) / 2.0f;
    canvas.fillCircle(cx + cosf(ar) * rm, cy + sinf(ar) * rm, 4, C_TEXT);
  }
  for (int k = 0; k <= 6; k++) {
    float ar = (180 + k * 30) * PI / 180;
    canvas.drawLine(cx + cosf(ar) * (r1 + 2), cy + sinf(ar) * (r1 + 2), cx + cosf(ar) * (r1 + 5),
                    cy + sinf(ar) * (r1 + 5), C_LINE);
  }
}

void drawTrack() {
  drawHeader(targetType == T_BLE ? "TRACKER (BLE)" : "TRACKER (WiFi)");
  uint32_t now = millis();
  bool live = trackFresh();
  float v = isnan(kfX) ? -100 : kfX;
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_ACCENT2);
  canvas.drawString(fit(targetName, 90), 4, 16);
  canvas.setTextColor(C_DIM);
  canvas.drawString(macStr(targetMac), 98, 16);
  canvas.setTextColor(C_ACCENT);
  canvas.setTextDatum(top_right);
  canvas.drawString(targetType == T_BLE ? "BLE" : fit(vendorOf(targetMac), 34), W - 3, 16);
  canvas.setTextDatum(top_left);

  const int gx = 56, gy = 86;
  drawGauge(gx, gy, 40, 50, v, live);
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::Font4);
  canvas.setTextColor(live ? rssiColor(v) : C_DIM);
  canvas.drawString(isnan(kfX) ? String("--") : String((int)lroundf(v)), gx, gy - 16);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString("dBm", gx, gy - 1);

  const int px = 116;
  canvas.setTextDatum(top_left);
  if (live) {
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextColor(rssiColor(v));
    canvas.drawString(proxText(v), px, 28);
    float d = distOf(v);
    float spread = max(2.0f, winStd);
    float dLo = distOf(v + spread), dHi = distOf(v - spread);
    canvas.setFont(&fonts::Font4);
    canvas.setTextColor(C_TEXT);
    String ds = d < 10 ? String(d, 1) : String((int)lroundf(d));
    if (d > 50) ds = ">50";
    canvas.drawString(ds, px, 47);
    int dx = px + canvas.textWidth(ds) + 3;
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(C_DIM);
    canvas.drawString("m", dx, 55);
    canvas.setFont(&fonts::Font0);
    char rng[32];
    snprintf(rng, sizeof(rng), "range %.1f-%.1f m", dLo, min(dHi, 99.0f));
    canvas.drawString(rng, px, 74);
    int old = hist[(histPos - 8 + HIST_N) % HIST_N];
    const int ax = 220, ay = 54;
    if (old != 0) {
      float dlt = v - old;
      canvas.setTextDatum(top_center);
      if (dlt > 1.5f) {
        canvas.fillTriangle(ax, ay - 10, ax - 8, ay + 3, ax + 8, ay + 3, C_BAD);
        canvas.setTextColor(C_BAD);
        canvas.drawString("HOT", ax, ay + 6);
      } else if (dlt < -1.5f) {
        canvas.fillTriangle(ax, ay + 3, ax - 8, ay - 10, ax + 8, ay - 10, 0x3D9F);
        canvas.setTextColor(0x3D9F);
        canvas.drawString("COLD", ax, ay + 6);
      } else {
        canvas.fillRoundRect(ax - 7, ay - 5, 14, 4, 1, C_DIM);
        canvas.setTextColor(C_DIM);
        canvas.drawString("same", ax, ay + 6);
      }
      canvas.setTextDatum(top_left);
    }
  } else {
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextColor(C_DIM);
    canvas.drawString(lastSampleMs ? "WEAK / FAR" : "LISTENING", px, 30);
    canvas.setFont(&fonts::Font0);
    if (lastSampleMs) canvas.drawString("last heard " + String((now - lastSampleMs) / 1000) + "s ago", px, 52);
    else canvas.drawString("waiting for packets...", px, 52);
    const char *why = targetType == T_BLE ? "BLE advertising" : targetIp ? (cfg.pingRate ? "pinging to wake it" : "ping is off") : "passive (no IP)";
    canvas.drawString(why, px, 64);
  }
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  char st[48];
  if (targetType == T_WIFI && targetIp && cfg.pingRate > 0)
    snprintf(st, sizeof(st), "%dpk/s ping %lums", pktRate, (unsigned long)pTrack.last);
  else
    snprintf(st, sizeof(st), "%dpk/s min%d max%d", pktRate, minR, maxR);
  canvas.drawString(st, px, 84);
  const int hy = 95, hh = 27;
  canvas.drawRoundRect(1, hy - 2, W - 2, hh + 4, 3, C_PANEL2);
  int y1m = hy + hh - (int)(hh * constrain((cfg.rssi1m + 95.0f) / 60.0f, 0.0f, 1.0f));
  for (int x = 4; x < W - 4; x += 4) canvas.drawPixel(x, y1m, C_LINE);
  for (int i = 0; i < HIST_N; i++) {
    int val = hist[(histPos + i) % HIST_N];
    if (val == 0) continue;
    int h = max(1, (int)(hh * constrain((val + 95.0f) / 60.0f, 0.0f, 1.0f)));
    canvas.drawFastVLine(3 + i * 2, hy + hh - h, h, rssiColor(val));
  }
  drawHint(targetType == T_WIFI ? "D:direction C:1m I:info M:snd R:reset" : "D:direction C:calib1m M:snd R:reset");
}

static Screen trackBack() { return targetType == T_BLE ? S_BLE : S_DEVICES; }

void trackInput(const Input &in) {
  if (in.back) { go(trackBack()); return; }
  if (key(in, 'm')) { cfg.sound = !cfg.sound; saveSettings(); toast(cfg.sound ? "Sound ON" : "Sound OFF"); }
  if (key(in, 'r')) { trackerReset(); toast("Reset"); }
  if (key(in, 'c')) {
    if (trackFresh()) {
      cfg.rssi1m = (int)lroundf(kfX);
      saveSettings();
      toast("1 m = " + String(cfg.rssi1m) + " dBm saved", C_GOOD);
    } else toast("No signal to calibrate", C_BAD);
  }
  if (key(in, 'i') && targetType == T_WIFI) openInfo(S_TRACK);
  if (key(in, 'd')) openDF(S_TRACK);
}

// ======================= ЕКРАН: ІНФО =======================
void drawInfo() {
  drawHeader("DEVICE INFO");
  probeTake(probeShown);
  devSnapshot();
  int di = devFindByIp(targetIp);
  std::vector<String> L;
  L.push_back("IP:  " + (targetIp ? IPAddress(targetIp).toString() : String("-")));
  L.push_back("MAC: " + macStr(targetMac));
  L.push_back(String("Vendor: ") + vendorOf(targetMac) + (isKnown(targetMac) ? "  [known]" : ""));
  if (targetMac[0] & 0x02) L.push_back(" randomized MAC: phone / laptop");
  if (di >= 0) {
    const Dev &d = devView[di];
    if (d.name[0]) L.push_back(String("Name: ") + d.name);
    if (d.info[0]) L.push_back(String("Info: ") + d.info);
    L.push_back("Traffic ^" + fmtRate(d.upRate) + "/s v" + fmtRate(d.dnRate) + "/s base " + fmtRate(d.baseUp));
  }
  if (probeRunning) L.push_back("Probing ports & HTTP...");
  for (auto &s : probeShown) L.push_back(s);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  const int lineH = 10, rows = 11, y0 = HEAD_H + 2;
  infoScroll = constrain(infoScroll, 0, max(0, (int)L.size() - rows));
  for (int i = 0; i < rows && i + infoScroll < (int)L.size(); i++) {
    const String &s = L[i + infoScroll];
    uint16_t c = C_TEXT;
    if (s.startsWith("GUESS")) c = C_GOOD;
    else if (s.startsWith("Open")) c = C_KEY;
    else if (s.startsWith(":")) c = C_ACCENT2;
    else if (s.startsWith("Name") || s.startsWith("Info")) c = C_ACCENT;
    else if (s.startsWith("Probing")) c = C_ACCENT2;
    else if (s.startsWith(" ")) c = C_DIM;
    canvas.setTextColor(c);
    canvas.drawString(s.substring(0, 39), 3, y0 + i * lineH);
  }
  drawScrollbar(infoScroll, rows, L.size(), y0, rows * lineH);
  if (probeRunning) {
    canvas.fillRect(0, HEAD_H - 1, W * probeProgress / 100, 1, C_ACCENT2);
    drawSpinner(W - 14, HINT_Y - 12, 7, C_ACCENT2);
  }
  drawHint("H:re-probe T:track K:known ;.:scroll `:back");
}

void infoInput(const Input &in) {
  if (in.back) { go(infoBack); return; }
  if (in.up) infoScroll--;
  if (in.down) infoScroll++;
  if (key(in, 'h')) { probeShown.clear(); probeStart(targetIp); }
  if (key(in, 't')) openTracker();
  if (key(in, 'k')) { addKnown(targetMac); toast("Marked as known", C_GOOD); }
}

// ======================= ЕКРАН: GUARD =======================
static int gView = 0, gSel = 0, gTop = 0;

void drawGuard() {
  devSnapshot();
  drawHeader(gView ? "GUARD: ALERTS" : "GUARD: TOP TALKERS");
  int online = 0, unknown = 0;
  uint32_t now = millis();
  float totUp = 0, totDn = 0;
  for (int i = 0; i < devViewN; i++) {
    const Dev &d = devView[i];
    if (d.present) online++;
    if (d.present && !isKnown(d.mac)) unknown++;
    totUp += d.upRate;
    totDn += d.dnRate;
  }
  // підсумок
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  int alerts = 0;
  for (int i = 0; i < eventCount(); i++) { Event e; if (eventGet(i, e) && e.sev == EV_ALERT) alerts++; }
  canvas.fillRoundRect(2, 15, W - 4, 13, 3, alerts ? 0x6000 : C_PANEL);
  canvas.setTextColor(alerts ? C_BAD : C_GOOD);
  canvas.drawString(alerts ? String(alerts) + " ALERT(S)" : String("ALL CLEAR"), 6, 18);
  canvas.setTextColor(C_DIM);
  canvas.drawString(String(online) + " on  " + String(unknown) + " unk  ^" + fmtRate(totUp) + " v" + fmtRate(totDn) +
                    (deauthRate > 0 ? "  DA" + String((int)deauthRate) : ""), 74, 18);
  if (gView == 0) {
    static int ord[MAX_DEV];
    int n = 0;
    for (int i = 0; i < devViewN; i++) if (devView[i].present || devView[i].upRate + devView[i].dnRate > 0) ord[n++] = i;
    std::sort(ord, ord + n, [](int a, int b) {
      return devView[a].upRate + devView[a].dnRate > devView[b].upRate + devView[b].dnRate;
    });
    const int y0 = 30, rowH = 19, rows = 5;
    listScroll(gSel, gTop, n, rows);
    if (!n) drawEmpty("Collecting traffic...", true);
    for (int r = 0; r < rows && gTop + r < n; r++) {
      const Dev &d = devView[ord[gTop + r]];
      int y = y0 + r * rowH;
      bool sel = gTop + r == gSel;
      if (sel) canvas.fillRoundRect(2, y, W - 6, rowH - 1, 3, C_PANEL2);
      bool kn = isKnown(d.mac);
      canvas.setTextColor(kn ? C_TEXT : C_WARN);
      canvas.drawString(fit(devLabel(d), 92), 5, y + 2);
      canvas.setTextColor(C_DIM);
      canvas.drawString(fit(d.info[0] ? String(d.info) : String(vendorOf(d.mac)), 92), 5, y + 10);
      canvas.setTextColor(d.upRate > 30000 ? C_BAD : C_ACCENT2);
      canvas.drawString("^" + fmtRate(d.upRate), 100, y + 2);
      canvas.setTextColor(C_ACCENT);
      canvas.drawString("v" + fmtRate(d.dnRate), 100, y + 10);
      drawSpark(146, y + 2, 88, 14, d.upHist, 30, d.hpos, d.upRate > 30000 ? C_BAD : C_ACCENT2, 0);
    }
    drawScrollbar(gTop, rows, n, y0, rows * rowH);
    drawHint("Tab:alerts Enter:track F:deep K:all known");
  } else {
    std::vector<Event> L;
    for (int i = 0; i < eventCount(); i++) { Event e; if (eventGet(i, e) && e.sev >= EV_WARN) L.push_back(e); }
    const int y0 = 30, rowH = 19, rows = 5;
    listScroll(gSel, gTop, L.size(), rows);
    if (L.empty()) drawEmpty("No alerts", false);
    for (int r = 0; r < rows && gTop + r < (int)L.size(); r++) {
      const Event &e = L[gTop + r];
      int y = y0 + r * rowH;
      uint16_t c = e.sev == EV_ALERT ? C_BAD : C_WARN;
      canvas.fillRect(2, y + 1, 2, rowH - 3, c);
      canvas.setTextColor(C_DIM);
      canvas.drawString(timeStr(e.t, e.epoch), 7, y + 1);
      canvas.setTextColor(c);
      canvas.drawString(e.cat, 60, y + 1);
      canvas.setTextColor(C_TEXT);
      String m = e.msg;
      canvas.drawString(m.substring(0, 38), 7, y + 10);
    }
    drawHint("Tab:talkers ;.:scroll `:back");
  }
}

void guardInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.tab) { gView ^= 1; gSel = gTop = 0; }
  if (in.up) gSel--;
  if (in.down) gSel++;
  if (gView == 0 && key(in, 'k')) {
    int c = 0;
    for (int i = 0; i < devViewN; i++) if (!isKnown(devView[i].mac)) { addKnown(devView[i].mac); c++; }
    toast(String(c) + " devices marked known", C_GOOD);
  }
  if (gView == 0 && in.enter) {
    static int ord[MAX_DEV];
    int n = 0;
    for (int i = 0; i < devViewN; i++) if (devView[i].present || devView[i].upRate + devView[i].dnRate > 0) ord[n++] = i;
    std::sort(ord, ord + n, [](int a, int b) {
      return devView[a].upRate + devView[a].dnRate > devView[b].upRate + devView[b].dnRate;
    });
    if (gSel < n) { selectWifiTarget(devView[ord[gSel]]); openTracker(); }
  }
  if (gView == 0 && key(in, 'f')) {
    static int ord[MAX_DEV];
    int n = 0;
    for (int i = 0; i < devViewN; i++) if (devView[i].present || devView[i].upRate + devView[i].dnRate > 0) ord[n++] = i;
    std::sort(ord, ord + n, [](int a, int b) {
      return devView[a].upRate + devView[a].dnRate > devView[b].upRate + devView[b].dnRate;
    });
    if (gSel < n) openFocus(devView[ord[gSel]].mac, devView[ord[gSel]].ip, S_GUARD);
  }
}

// ======================= ЕКРАН: ПОШУК КАМЕР =======================
struct CamCand { int idx; float avg; float cont; float score; };
static CamCand cams[MAX_DEV];
static int camN = 0, camSel = 0, camTop = 0;

static void camRank() {
  devSnapshot();
  camN = 0;
  for (int i = 0; i < devViewN; i++) {
    const Dev &d = devView[i];
    if (d.ip == (uint32_t)WiFi.localIP() || (bssidValid && memcmp(d.mac, bssid, 6) == 0)) continue;
    float sum = 0;
    int active = 0;
    for (int k = 0; k < 30; k++) { sum += d.upHist[k] * 100.0f; if (d.upHist[k] >= 30) active++; }
    float avg = sum / 30.0f;
    float cont = active / 30.0f;
    if (avg < 500) continue;
    float mult = isCamVendor(d.mac) ? 2.5f : isIotVendor(d.mac) ? 1.6f : (d.mac[0] & 2) ? 0.4f : 1.0f;
    float score = (avg / 1000.0f) * (0.3f + cont) * mult;
    cams[camN++] = {i, avg, cont, score};
  }
  std::sort(cams, cams + camN, [](const CamCand &a, const CamCand &b) { return a.score > b.score; });
}

void drawCam() {
  camRank();
  drawHeader("HIDDEN CAMERA FINDER");
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_DIM);
  canvas.drawString("Cameras upload video nonstop. Top suspects:", 4, 16);
  const int y0 = 27, rowH = 19, rows = 5;
  listScroll(camSel, camTop, camN, rows);
  if (!camN) drawEmpty("Watching uploads (30s)...", true);
  for (int r = 0; r < rows && camTop + r < camN; r++) {
    const CamCand &c = cams[camTop + r];
    const Dev &d = devView[c.idx];
    int y = y0 + r * rowH;
    bool sel = camTop + r == camSel;
    if (sel) canvas.fillRoundRect(2, y, W - 6, rowH - 1, 3, C_PANEL2);
    bool likely = c.avg > 20000 && c.cont > 0.7f;
    bool maybe = c.avg > 5000 && c.cont > 0.5f;
    canvas.setTextColor(likely ? C_BAD : maybe ? C_WARN : C_TEXT);
    canvas.drawString(fit(devLabel(d), 100), 5, y + 2);
    canvas.setTextColor(C_DIM);
    canvas.drawString(fit(String(vendorOf(d.mac)) + " " + (int)(c.cont * 100) + "% on", 100), 5, y + 10);
    canvas.setTextColor(likely ? C_BAD : maybe ? C_WARN : C_DIM);
    canvas.drawString(likely ? "LIKELY CAM" : maybe ? "maybe" : "low", 110, y + 2);
    canvas.setTextColor(C_ACCENT2);
    canvas.drawString("^" + fmtRate(c.avg) + "/s", 110, y + 10);
    int bw = (int)min(70.0f, c.score * 3);
    canvas.fillRect(164, y + 5, 70, 6, C_PANEL);
    canvas.fillRect(164, y + 5, bw, 6, likely ? C_BAD : maybe ? C_WARN : C_ACCENT);
  }
  drawHint("Enter:track & find I:info `:back");
}

void camInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.up) camSel--;
  if (in.down) camSel++;
  if ((in.enter || key(in, 'i')) && camSel < camN) {
    selectWifiTarget(devView[cams[camSel].idx]);
    if (in.enter) openTracker(); else openInfo(S_CAM);
  }
}

// ======================= ЕКРАН: ДІАГНОСТИКА =======================
static volatile bool dnsRun = false;
static volatile uint32_t dnsLast = 0, dnsOk = 0, dnsFail = 0;
static float dnsAvg = 0;
static uint16_t dnsHist[60];
static volatile int dnsPos = 0;

static void dnsTask(void *) {
  while (dnsRun) {
    char host[48];
    snprintf(host, sizeof(host), "x%lu.google.com", (unsigned long)esp_random() % 1000000);
    IPAddress ip;
    uint32_t t0 = millis();
    WiFi.hostByName(host, ip);  // NXDOMAIN теж міряє повний цикл до DNS
    uint32_t dt = millis() - t0;
    if (dt < 4000) { dnsLast = dt; dnsOk = dnsOk + 1; dnsAvg = dnsAvg ? dnsAvg * 0.8f + dt * 0.2f : dt; dnsHist[dnsPos] = dt + 1; }
    else { dnsFail = dnsFail + 1; dnsHist[dnsPos] = 0; }
    dnsPos = (dnsPos + 1) % 60;
    for (int i = 0; i < 30 && dnsRun; i++) delay(100);
  }
  vTaskDelete(nullptr);
}

void diagStart() {
  pingStart(pGw, gwIp ? gwIp : (uint32_t)WiFi.gatewayIP(), 5);
  pingStart(pNet, (uint32_t)IPAddress(1, 1, 1, 1), 2);
  memset(dnsHist, 0, sizeof(dnsHist));
  dnsLast = dnsOk = dnsFail = 0;
  dnsAvg = 0;
  if (!dnsRun) {
    dnsRun = true;
    xTaskCreatePinnedToCore(dnsTask, "dns", 4096, nullptr, 1, nullptr, 0);
  }
}
void diagStop() {
  pingStop(pGw);
  pingStop(pNet);
  dnsRun = false;
}

static void diagPanel(int y, const char *name, const PingStat &ps) {
  canvas.fillRoundRect(2, y, W - 4, 34, 4, C_PANEL);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_DIM);
  canvas.drawString(name, 6, y + 3);
  float loss = pingLoss(ps);
  bool up = ps.ok > 0 && loss < 100;
  canvas.setFont(&fonts::Font4);
  canvas.setTextColor(!up ? C_BAD : ps.last > 150 ? C_WARN : C_GOOD);
  canvas.drawString(up ? String(ps.last) : String("--"), 6, y + 11);
  int tw = canvas.textWidth(up ? String(ps.last) : String("--"));
  canvas.setFont(&fonts::Font0);
  canvas.drawString("ms", 8 + tw, y + 22);
  canvas.setTextColor(C_DIM);
  char b[48];
  snprintf(b, sizeof(b), "avg%d min%lu max%lu jit%d loss%d%%", (int)ps.avg, (unsigned long)ps.mn,
           (unsigned long)ps.mx, (int)ps.jit, (int)loss);
  canvas.drawString(b, 66, y + 3);
  drawSpark(66, y + 13, 168, 18, ps.hist, 60, ps.hpos, C_ACCENT, 0);
  for (int i = 0; i < 60; i++)
    if (!ps.hist[(ps.hpos + i) % 60] && i >= 60 - min(60, ps.lossN)) canvas.fillRect(66 + i * 168 / 60, y + 29, 2, 2, C_BAD);
}

void drawDiag() {
  drawHeader("NETWORK DIAGNOSTICS");
  diagPanel(15, "ROUTER", pGw);
  diagPanel(51, "INTERNET", pNet);
  // DNS
  int y = 87;
  canvas.fillRoundRect(2, y, W - 4, 35, 4, C_PANEL);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString("DNS", 6, y + 3);
  canvas.setFont(&fonts::Font4);
  canvas.setTextColor(dnsOk ? (dnsLast > 300 ? C_WARN : C_GOOD) : C_DIM);
  canvas.drawString(dnsOk ? String(dnsLast) : String("--"), 6, y + 11);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString("avg " + String((int)dnsAvg) + "ms ok " + String(dnsOk) + " fail " + String(dnsFail), 66, y + 3);
  drawSpark(66, y + 13, 168, 18, dnsHist, 60, dnsPos, C_ACCENT2, 0);
  drawHint("R:reset `:back");
}

void diagInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (key(in, 'r')) {
    pingStart(pGw, gwIp ? gwIp : (uint32_t)WiFi.gatewayIP(), 5);
    pingStart(pNet, (uint32_t)IPAddress(1, 1, 1, 1), 2);
    toast("Reset");
  }
}
