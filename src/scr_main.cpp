// Екрани: меню, Wi-Fi, пароль, підключення, журнал, налаштування
#include "app.h"

// ============================ МЕНЮ ============================
// Рівень 0: карусель розділів (гортання вбік). Рівень 1: пункти розділу.
enum ItemReq : uint8_t { R_NONE, R_WIFI, R_TARGET };
enum ItemAct : uint8_t { A_SCREEN, A_TRACK, A_DF, A_LAUNCHER, A_FOCUS };
struct MenuItem { const char *name; const char *desc; Screen s; uint8_t icon; uint8_t req; uint8_t act; };
struct Section { const char *name; uint16_t col; uint8_t icon; const MenuItem *items; int n; };

static const MenuItem IT_WIFI[] = {
  {"Networks", "Scan & connect, saved passwords", S_WIFI, 0, R_NONE, A_SCREEN},
  {"Devices", "Who is on this network: IP / MAC / name", S_DEVICES, 1, R_WIFI, A_SCREEN},
  {"Tracker", "Geiger counter: walk to the device", S_TRACK, 2, R_TARGET, A_TRACK},
  {"Direction", "Gyro direction finder: turn 360 to aim", S_DF, 12, R_TARGET, A_DF},
  {"Guard", "Top talkers, botnet, ARP scan, MITM", S_GUARD, 3, R_WIFI, A_SCREEN},
  {"Air monitor", "Channels, deauth, evil twin, pcap", S_AIR, 4, R_NONE, A_SCREEN},
  {"Camera finder", "Spot hidden WiFi cameras by uploads", S_CAM, 5, R_WIFI, A_SCREEN},
  {"Diagnostics", "Ping, jitter, loss, DNS speed", S_DIAG, 6, R_WIFI, A_SCREEN},
};
static const MenuItem IT_BLE[] = {
  {"Scanner", "All Bluetooth LE devices around", S_BLE, 7, R_NONE, A_SCREEN},
  {"Tracker", "Geiger counter to the BLE device", S_TRACK, 2, R_TARGET, A_TRACK},
  {"Direction", "Gyro direction finder for BLE", S_DF, 12, R_TARGET, A_DF},
  {"BLE Guard", "AirTag stalking & BLE spam alarm", S_BLEGUARD, 8, R_NONE, A_SCREEN},
  {"Sensors", "Thermometers: pvvx / ATC / BTHome", S_SENSORS, 9, R_NONE, A_SCREEN},
};
static const MenuItem IT_IR[] = {
  {"TV Remote", "100+ brands, 360+ remotes", S_IR, 13, R_NONE, A_SCREEN},
  {"Find my TV", "Try every POWER code until your TV reacts", S_IRFIND, 14, R_NONE, A_SCREEN},
  {"Universal", "Every code for POWER / VOL / MUTE / CH", S_IRUNI, 19, R_NONE, A_SCREEN},
  {"SD .ir files", "Flipper / Bruce remotes from the SD card", S_IRFILES, 20, R_NONE, A_SCREEN},
  {"Code / Scan", "Send any code or scan for unknown ones", S_IRCUSTOM, 15, R_NONE, A_SCREEN},
};
static const MenuItem IT_ALERT[] = {
  {"Suspects", "Who was flagged and why", S_ALERTS, 17, R_NONE, A_SCREEN},
  {"Deep monitor", "Watch one device as closely as possible", S_FOCUS, 18, R_NONE, A_FOCUS},
  {"Guard", "Live traffic of all devices", S_GUARD, 3, R_WIFI, A_SCREEN},
  {"Event log", "All events: alerts, joins (also on SD)", S_LOG, 10, R_NONE, A_SCREEN},
};
static const MenuItem IT_RADIO[] = {
  {"GPS", "Position, satellites, track log", S_GPS, 23, R_NONE, A_SCREEN},
  {"Wardriving", "Map WiFi networks with GPS (WiGLE)", S_WARDRIVE, 24, R_NONE, A_SCREEN},
  {"LoRa chat", "Meshtastic-compatible text chat, nodes", S_LORA, 25, R_NONE, A_SCREEN},
  {"Sub-GHz", "868/433 MHz spectrum, waterfall, bursts", S_SUBGHZ, 26, R_NONE, A_SCREEN},
  {"ESP-NOW chat", "Talk to other Cardputers, no router", S_NOW, 28, R_NONE, A_SCREEN},
};
static const MenuItem IT_SENS[] = {
  {"Sound", "Sound level, spectrum, ultrasonic beacons", S_SOUND, 21, R_NONE, A_SCREEN},
  {"Motion", "Level, vibration meter, motion guard", S_MOTION, 22, R_NONE, A_SCREEN},
  {"Environment", "Grove ENV/CO2/light sensors, auto-detect", S_ENV, 27, R_NONE, A_SCREEN},
};
static const MenuItem IT_SYS[] = {
  {"Settings", "Sound, screen, calibration, data", S_SETTINGS, 11, R_NONE, A_SCREEN},
  {"Launcher", "Exit to bmorcelli Launcher", S_MENU, 16, R_NONE, A_LAUNCHER},
};
static const Section SECTIONS[] = {
  {"WiFi", 0x05BF, 0, IT_WIFI, 8},
  {"Alerts", 0xF8A2, 4, IT_ALERT, 4},
  {"Bluetooth", 0x7B5F, 1, IT_BLE, 5},
  {"Infrared", 0xFA20, 2, IT_IR, 5},
  {"Radio", 0xFD20, 5, IT_RADIO, sizeof(IT_RADIO) / sizeof(MenuItem)},
  {"Sensors", 0x9E7F, 6, IT_SENS, sizeof(IT_SENS) / sizeof(MenuItem)},
  {"System", 0x2E8B, 3, IT_SYS, 2},
};
static const int NSEC = sizeof(SECTIONS) / sizeof(Section);
static int secSel = 0, menuLevel = 0;
static int itemSel[NSEC] = {0}, itemTop[NSEC] = {0};
static float carPos = 0;     // анімована позиція каруселі
static float slideOff = 0;   // анімований зсув списку при перемиканні розділу

static String secStatus(int sec) {
  switch (SECTIONS[sec].icon) {
    case 0:
      if (wifiSuspended()) return "paused for Bluetooth";
      if (wifiConnected()) return WiFi.SSID() + " - " + String((int)devCount) + " dev";
      if (connSsid.length() && !connFailed) return "connecting " + connSsid;
      return "not connected";
    case 1: return bleCount() ? String(bleCount()) + " devices seen" : String("scan & track BLE");
    case 2: return String("remote: ") + irBrandName();
    case 4: {
      int n = suspectCount();
      if (n) return String(n) + " suspect" + (n > 1 ? "s" : "") + (focusActive() ? ", deep mon ON" : "");
      return alertCounter ? String(alertCounter) + " new event(s)" : String("all clear");
    }
    case 5: return loraStatusLine();
    case 6: {
      if (motionGuardActive()) return "MOTION GUARD ARMED";
      String e = envStatusLine();
      return e.length() ? e : String("sound, motion, environment");
    }
    default: return String("settings, launcher");
  }
}

static bool itemEnabled(const MenuItem &it) {
  if (it.req == R_WIFI) return wifiConnected();
  if (it.req == R_TARGET) return targetType != T_NONE;
  if (it.act == A_FOCUS) return focusActive();
  if (it.act == A_LAUNCHER) return launcherAvailable();
  return true;
}

static String itemStatus(const MenuItem &it) {
  switch (it.s) {
    case S_WIFI: return wifiConnected() ? String("ON") : String("");
    case S_DEVICES: return devCount ? String((int)devCount) : String("");
    case S_TRACK:
    case S_DF: return targetType != T_NONE ? fit(targetName, 60) : String("no target");
    case S_LOG: return alertCounter ? String(alertCounter) + "!" : String("");
    case S_BLE: return bleCount() ? String(bleCount()) : String("");
    case S_ALERTS: return suspectCount() ? String(suspectCount()) + "!" : String("");
    case S_FOCUS: {
      uint8_t m[6];
      return focusMacOf(m) ? macStr(m).substring(9) : String("off");
    }
    case S_IR: return irBrandName();
    default: return "";
  }
}

static void drawCard(int s, float d) {
  const Section &S = SECTIONS[s];
  float ad = fabsf(d);
  float sc = 1.0f - min(ad, 1.0f) * 0.28f;
  int cw = (int)(150 * sc), ch = (int)(94 * sc);
  int cx = W / 2 + (int)(d * 150);
  int cy = 18 + 47;
  if (cx + cw / 2 < 0 || cx - cw / 2 > W) return;
  float dim = min(ad, 1.0f) * 0.55f;
  uint16_t col = lerp565(S.col, C_BG, dim);
  uint16_t bg = lerp565(lerp565(S.col, C_BG, 0.78f), C_BG, dim);
  canvas.fillRoundRect(cx - cw / 2, cy - ch / 2, cw, ch, 10, bg);
  canvas.drawRoundRect(cx - cw / 2, cy - ch / 2, cw, ch, 10, col);
  if (ad < 0.5f) canvas.drawRoundRect(cx - cw / 2 + 1, cy - ch / 2 + 1, cw - 2, ch - 2, 9, col);
  drawSectionIcon(S.icon, cx, cy - (int)(16 * sc), sc, col, bg);
  canvas.setTextDatum(middle_center);
  canvas.setFont(sc > 0.9f ? &fonts::FreeSansBold12pt7b : &fonts::FreeSansBold9pt7b);
  canvas.setTextColor(lerp565(C_TEXT, C_BG, dim));
  canvas.drawString(S.name, cx, cy + (int)(20 * sc));
  if (ad < 0.5f) {
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(S.icon == 4 && suspectCount() ? C_BAD : C_DIM);
    canvas.drawString(fit(secStatus(s), cw - 10), cx, cy + 38);
  }
}

static void drawCarousel() {
  drawHeader("DEVICE ANALYZER " APP_VERSION);
  // анімація
  float target = secSel;
  float diff = target - carPos;
  if (diff > NSEC / 2.0f) carPos += NSEC;
  if (diff < -NSEC / 2.0f) carPos -= NSEC;
  carPos += (target - carPos) * 0.35f;
  if (fabsf(target - carPos) < 0.01f) carPos = target;
  // спершу бокові, потім центральна
  int order[NSEC];
  for (int i = 0; i < NSEC; i++) order[i] = i;
  auto dOf = [&](int s) {
    float d = s - carPos;
    while (d > NSEC / 2.0f) d -= NSEC;
    while (d < -NSEC / 2.0f) d += NSEC;
    return d;
  };
  std::sort(order, order + NSEC, [&](int a, int b) { return fabsf(dOf(a)) > fabsf(dOf(b)); });
  for (int k = 0; k < NSEC; k++) drawCard(order[k], dOf(order[k]));
  // крапки сторінок
  for (int i = 0; i < NSEC; i++) {
    int x = W / 2 - (NSEC - 1) * 6 + i * 12;
    if (i == secSel) canvas.fillRoundRect(x - 5, 115, 10, 4, 2, SECTIONS[i].col);
    else canvas.fillCircle(x, 117, 2, C_LINE);
  }
  // стрілки по боках
  canvas.fillTriangle(3, 65, 9, 59, 9, 71, C_DIM);
  canvas.fillTriangle(W - 3, 65, W - 9, 59, W - 9, 71, C_DIM);
  drawHint(",/:swipe Enter:open");
}

static void drawSectionList(int s, int xo) {
  const Section &S = SECTIONS[s];
  // ліва смуга з великою іконкою
  uint16_t bg = lerp565(S.col, C_BG, 0.8f);
  canvas.fillRoundRect(xo + 2, 15, 50, 107, 8, bg);
  drawSectionIcon(S.icon, xo + 27, 46, 0.62f, S.col, bg);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(S.col);
  canvas.drawString(String(s + 1) + "/" + String(NSEC), xo + 27, 112);
  // список
  int &sel = itemSel[s], &top = itemTop[s];
  const int rows = 5, rowH = 19, x0 = xo + 56, y0 = 15;
  listScroll(sel, top, S.n, rows);
  for (int r = 0; r < rows && top + r < S.n; r++) {
    const MenuItem &it = S.items[top + r];
    int y = y0 + r * rowH;
    bool isSel = top + r == sel;
    bool en = itemEnabled(it);
    uint16_t rb = isSel ? S.col : C_BG;
    if (isSel) canvas.fillRoundRect(x0, y, W - x0 + xo - 6, rowH - 2, 5, S.col);
    uint16_t ic = isSel ? C_BG : en ? S.col : C_LINE;
    if (it.s == S_LOG && alertCounter && !isSel) ic = C_BAD;
    if (it.s == S_ALERTS && suspectCount() && !isSel && (millis() / 400) % 2) ic = C_BAD;
    drawMenuIcon(it.icon, x0 + 11, y + 8, ic, rb);
    canvas.setFont(&fonts::Font2);
    canvas.setTextDatum(middle_left);
    canvas.setTextColor(isSel ? C_BG : en ? C_TEXT : C_DIM);
    canvas.drawString(it.name, x0 + 24, y + 8);
    String st = itemStatus(it);
    if (st.length()) {
      canvas.setFont(&fonts::Font0);
      canvas.setTextDatum(middle_right);
      canvas.setTextColor(isSel ? C_BG : (it.s == S_LOG || it.s == S_ALERTS ? C_BAD : C_DIM));
      canvas.drawString(fit(st, 62), xo + W - 10, y + 8);
    }
  }
  drawScrollbar(top, rows, S.n, y0, rows * rowH);
  // опис
  const MenuItem &cur = S.items[sel];
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(itemEnabled(cur) ? C_DIM : C_WARN);
  String d = cur.desc;
  if (!itemEnabled(cur))
    d = cur.req == R_WIFI ? "Connect to WiFi first"
        : cur.req == R_TARGET ? "Pick a device in Devices / Scanner first"
        : cur.act == A_FOCUS ? "Press F on a suspect or a device"
                             : "Launcher not found";
  canvas.drawString(fit(d, W - x0 + xo - 4), x0 + 2, y0 + rows * rowH + 2);
}

void drawMenu() {
  if (menuLevel == 0) { drawCarousel(); return; }
  const Section &S = SECTIONS[secSel];
  drawHeader(S.name);
  canvas.fillRect(0, HEAD_H - 2, W, 2, S.col);
  slideOff *= 0.6f;
  if (fabsf(slideOff) < 1) slideOff = 0;
  drawSectionList(secSel, (int)slideOff);
  drawHint(";.:move ,/:section Enter:open `:back");
}

static void openItem(const MenuItem &it) {
  if (it.req == R_WIFI && !wifiConnected()) { toast("Connect to WiFi first", C_BAD); return; }
  switch (it.act) {
    case A_TRACK: openTracker(); return;
    case A_DF: openDF(S_MENU); return;
    case A_FOCUS:
      if (focusActive()) go(S_FOCUS); else toast("Press F on a suspect or device", C_WARN);
      return;
    case A_LAUNCHER:
      if (launcherAvailable()) exitToLauncher(); else toast("Launcher not installed", C_BAD);
      return;
    default: break;
  }
  if (it.s == S_WIFI) wifiScanBegin();
  if (it.s == S_DEVICES && devCount == 0 && !arpRunning) arpStart();
  go(it.s);
}

void menuInput(const Input &in) {
  if (menuLevel == 0) {
    if (in.left || in.up) secSel = (secSel + NSEC - 1) % NSEC;
    if (in.right || in.down) secSel = (secSel + 1) % NSEC;
    if (in.enter) { menuLevel = 1; slideOff = 0; }
    for (char c : in.text) if (c >= '1' && c <= '0' + NSEC) { secSel = c - '1'; menuLevel = 1; slideOff = 0; }
    return;
  }
  const Section &S = SECTIONS[secSel];
  if (in.back) { menuLevel = 0; carPos = secSel; return; }
  if (in.left) { secSel = (secSel + NSEC - 1) % NSEC; slideOff = -W; return; }
  if (in.right) { secSel = (secSel + 1) % NSEC; slideOff = W; return; }
  for (char c : in.text)
    if (c >= '1' && c <= '0' + NSEC && c - '1' != secSel) {
      slideOff = (c - '1') > secSel ? W : -W;
      secSel = c - '1';
      return;
    }
  int &sel = itemSel[secSel];
  if (in.up) sel = (sel + S.n - 1) % S.n;
  if (in.down) sel = (sel + 1) % S.n;
  if (in.enter) openItem(S.items[sel]);
}

// ======================== СПИСОК Wi-Fi ========================
struct Net { String ssid; int rssi; int ch; bool open; bool saved; };
static std::vector<Net> nets;
static int netSel = 0, netTop = 0;
bool wifiScanning = false;

void wifiScanBegin() {
  snifferEnable(false);
  WiFi.scanDelete();
  WiFi.scanNetworks(true, false, false, 120);
  wifiScanning = true;
}
void wifiScanPoll() {
  if (!wifiScanning) return;
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  wifiScanning = false;
  nets.clear();
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (!s.length()) continue;
    bool dup = false;
    for (auto &x : nets)
      if (x.ssid == s) { dup = true; if (WiFi.RSSI(i) > x.rssi) { x.rssi = WiFi.RSSI(i); x.ch = WiFi.channel(i); } }
    if (dup) continue;
    nets.push_back({s, (int)WiFi.RSSI(i), (int)WiFi.channel(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN, findCred(s) >= 0});
  }
  std::sort(nets.begin(), nets.end(), [](const Net &a, const Net &b) {
    if (a.saved != b.saved) return a.saved;
    return a.rssi > b.rssi;
  });
  WiFi.scanDelete();
  for (auto &x : nets) Serial.printf("  net %-24s %4d ch%-2d %s%s\n", x.ssid.c_str(), x.rssi, x.ch, x.open ? "open" : "lock", x.saved ? " SAVED" : "");
  if (netSel >= (int)nets.size()) netSel = 0;
  if (wifiConnected()) snifferEnable(true);
}

void drawWifiList() {
  drawHeader("WIFI NETWORKS");
  const int y0 = HEAD_H + 1, rowH = 18, rows = 6;
  if (wifiScanning && nets.empty()) drawEmpty("Scanning...", true);
  else if (nets.empty()) drawEmpty("No networks. Press R", false);
  listScroll(netSel, netTop, nets.size(), rows);
  String cur = wifiConnected() ? WiFi.SSID() : String();
  for (int r = 0; r < rows && netTop + r < (int)nets.size(); r++) {
    const Net &n = nets[netTop + r];
    int y = y0 + r * rowH;
    bool sel = netTop + r == netSel;
    if (sel) {
      canvas.fillRoundRect(2, y + 1, W - 7, rowH - 2, 4, C_PANEL2);
      canvas.drawRoundRect(2, y + 1, W - 7, rowH - 2, 4, n.saved ? C_SAVED : C_ACCENT);
    }
    drawBars(7, y + 3, n.rssi, rssiColor(n.rssi + 15));
    canvas.setFont(&fonts::Font2);
    canvas.setTextDatum(top_left);
    bool isCur = n.ssid == cur;
    canvas.setTextColor(isCur ? C_ACCENT : n.saved ? C_SAVED : C_TEXT);
    canvas.drawString(fit(n.ssid, 124), 27, y + 2);
    canvas.setFont(&fonts::Font0);
    int rx = 158;
    if (isCur) { canvas.setTextColor(C_ACCENT); canvas.drawString("ON", rx, y + 5); }
    else if (n.saved) {
      canvas.drawCircle(rx + 3, y + 8, 3, C_SAVED);
      canvas.drawFastHLine(rx + 6, y + 8, 6, C_SAVED);
      canvas.drawFastVLine(rx + 10, y + 8, 3, C_SAVED);
      canvas.drawFastVLine(rx + 8, y + 8, 2, C_SAVED);
    } else if (!n.open) {
      canvas.drawRoundRect(rx + 1, y + 3, 7, 7, 3, C_DIM);
      canvas.fillRect(rx, y + 7, 9, 6, C_DIM);
    }
    canvas.setTextColor(C_DIM);
    canvas.setTextDatum(top_right);
    canvas.drawString(String(n.rssi), 206, y + 5);
    canvas.drawString("c" + String(n.ch), 230, y + 5);
    canvas.setTextDatum(top_left);
  }
  drawScrollbar(netTop, rows, nets.size(), y0, rows * rowH);
  if (wifiScanning && !nets.empty()) drawSpinner(W - 70, 6, 5, C_ACCENT);
  drawHint("Enter:connect R:rescan D:forget `:back");
}

static String passBuf;
static bool passShow = true;

void wifiInput(const Input &in) {
  if (in.back) { go(S_MENU); if (!wifiScanning && wifiConnected()) snifferEnable(true); return; }
  if (in.up) netSel--;
  if (in.down) netSel++;
  if (key(in, 'r') && !wifiScanning) wifiScanBegin();
  if (key(in, 'd') && netSel < (int)nets.size() && nets[netSel].saved) {
    forgetCred(nets[netSel].ssid);
    nets[netSel].saved = false;
    toast("Password forgotten");
  }
  if (in.enter && netSel < (int)nets.size()) {
    const Net &n = nets[netSel];
    int ci = findCred(n.ssid);
    if (n.open) { startConnect(n.ssid, ""); go(S_CONNECT); }
    else if (ci >= 0) { startConnect(n.ssid, creds[ci].pass); go(S_CONNECT); }
    else { connSsid = n.ssid; passBuf = ""; go(S_PASS); }
  }
}

// ========================== ПАРОЛЬ ==========================
void drawPassword() {
  drawHeader("ENTER PASSWORD");
  canvas.setFont(&fonts::Font2);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_DIM);
  canvas.drawString("Network:", 8, 20);
  canvas.setTextColor(C_ACCENT);
  canvas.drawString(fit(connSsid, 160), 70, 20);
  canvas.fillRoundRect(6, 42, W - 12, 30, 6, C_PANEL);
  canvas.drawRoundRect(6, 42, W - 12, 30, 6, C_ACCENT);
  String shown;
  if (passShow) shown = passBuf;
  else for (size_t i = 0; i < passBuf.length(); i++) shown += '*';
  while (canvas.textWidth(shown) > W - 34) shown.remove(0, 1);
  canvas.setTextColor(C_TEXT);
  canvas.drawString(shown, 14, 49);
  if ((millis() / 450) % 2) canvas.fillRect(14 + canvas.textWidth(shown) + 1, 48, 2, 17, C_ACCENT);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString(String(passBuf.length()) + " chars", 10, 78);
  canvas.setTextDatum(top_right);
  canvas.drawString(passShow ? "visible" : "hidden", W - 10, 78);
  canvas.setTextDatum(top_center);
  canvas.drawString("Password is saved after connecting", W / 2, 100);
  canvas.setTextDatum(top_left);
  drawHint("Enter:connect Tab:show Del:erase Fn+`:back");
}

void passInput(const Input &in) {
  if (in.fn && in.back) { go(S_WIFI); return; }
  if (in.del && passBuf.length() == 0 && in.text.length() == 0) { go(S_WIFI); return; }
  if (in.tab) { passShow = !passShow; return; }
  if (in.enter) { startConnect(connSsid, passBuf); go(S_CONNECT); return; }
  if (in.del && passBuf.length()) passBuf.remove(passBuf.length() - 1);
  if (!in.fn)
    for (char c : in.text)
      if (c >= 32 && c <= 126 && passBuf.length() < 63) passBuf += c;
}

// ======================== ПІДКЛЮЧЕННЯ ========================
void connectPoll() {
  if (scr != S_CONNECT || connFailed) return;
  uint32_t el = millis() - connStart;
  if (wifiConnected()) {
    rememberCred(connSsid, pendPass);
    onConnected();
    beep(1800, 60);
    toast("Connected: " + WiFi.localIP().toString(), C_GOOD);
    devClear();
    go(S_DEVICES);
    arpStart();
    return;
  }
  uint8_t r = lastDiscReason;
  bool authFail = r == WIFI_REASON_AUTH_FAIL || r == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                  r == WIFI_REASON_HANDSHAKE_TIMEOUT || r == WIFI_REASON_MIC_FAILURE ||
                  r == WIFI_REASON_AUTH_EXPIRE || r == 210 || r == 211;
  if (el > 2500 && authFail) { connFailed = true; connError = "Wrong password?"; }
  else if (el > 6000 && r == WIFI_REASON_NO_AP_FOUND) { connFailed = true; connError = "Network not found"; }
  else if (el > 20000) { connFailed = true; connError = "Timeout"; }
  if (connFailed) {
    Serial.printf("Connect failed: %s (reason %d)\n", connError.c_str(), r);
    WiFi.disconnect();
    beep(300, 150);
  }
}

void drawConnect() {
  drawHeader("CONNECTING");
  canvas.setTextDatum(middle_center);
  if (!connFailed) {
    drawSpinner(W / 2, 54, 24, C_ACCENT);
    drawMenuIcon(0, W / 2, 52, C_ACCENT, C_BG);
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(C_TEXT);
    canvas.drawString(fit(connSsid, 220), W / 2, 94);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_DIM);
    canvas.drawString(String((millis() - connStart) / 1000) + " s", W / 2, 112);
    canvas.setTextDatum(top_left);
    drawHint("`:cancel");
  } else {
    canvas.fillCircle(W / 2, 46, 16, C_BAD);
    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(C_TEXT);
    canvas.drawString("!", W / 2, 47);
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextColor(C_BAD);
    canvas.drawString(connError, W / 2, 80);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_DIM);
    canvas.drawString(fit(connSsid, 160) + "  (code " + String(lastDiscReason) + ")", W / 2, 102);
    canvas.setTextDatum(top_left);
    drawHint("Enter:retype password `:back");
  }
}

void connectInput(const Input &in) {
  if (in.back) {
    if (!connFailed) WiFi.disconnect();
    connFailed = true;
    wifiScanBegin();
    go(S_WIFI);
    return;
  }
  if (connFailed && in.enter) {
    forgetCred(connSsid);
    passBuf = pendPass;
    go(S_PASS);
  }
}

// ========================== ЖУРНАЛ ==========================
static int logTop = 0;
static int logFilter = 0;  // 0 всі, 1 лише тривоги

void drawLog() {
  alertCounter = 0;
  drawHeader(logFilter ? "LOG: ALERTS" : "LOG: ALL EVENTS");
  std::vector<Event> L;
  int n = eventCount();
  for (int i = 0; i < n; i++) {
    Event e;
    if (eventGet(i, e) && (!logFilter || e.sev >= EV_WARN)) L.push_back(e);
  }
  const int rows = 5, rowH = 22, y0 = HEAD_H + 1;
  logTop = constrain(logTop, 0, max(0, (int)L.size() - rows));
  if (L.empty()) drawEmpty("No events yet", false);
  canvas.setFont(&fonts::Font0);
  for (int r = 0; r < rows && logTop + r < (int)L.size(); r++) {
    const Event &e = L[logTop + r];
    int y = y0 + r * rowH;
    uint16_t c = e.sev == EV_ALERT ? C_BAD : e.sev == EV_WARN ? C_WARN : C_ACCENT;
    canvas.fillRect(2, y + 2, 2, rowH - 4, c);
    canvas.setTextDatum(top_left);
    canvas.setTextColor(C_DIM);
    canvas.drawString(timeStr(e.t, e.epoch), 7, y + 2);
    canvas.setTextColor(c);
    canvas.drawString(e.cat, 62, y + 2);
    canvas.setTextColor(C_TEXT);
    String m = e.msg;
    canvas.drawString(m.substring(0, 28), 98, y + 2);
    if (m.length() > 28) canvas.drawString(m.substring(28, 66), 7, y + 12);
  }
  drawScrollbar(logTop, rows, L.size(), y0, rows * rowH);
  drawHint("A:alerts/all C:clear ;.:scroll `:back");
}

void logInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.up) logTop--;
  if (in.down) logTop++;
  if (key(in, 'a')) { logFilter ^= 1; logTop = 0; }
  if (key(in, 'c')) { eventsClear(); toast("Log cleared"); }
}

// ======================= НАЛАШТУВАННЯ =======================
static int setSel = 0, setTop = 0;
static const int PING_RATES[] = {0, 5, 10, 20, 40};
static const int FOLLOW_OPTS[] = {5, 10, 15, 20, 30, 60};

void drawSettings() {
  drawHeader("SETTINGS");
  String lname;
  bool hasL = launcherAvailable(&lname);
  const char *names[] = {"Sound", "Volume", "Brightness", "Ping rate (tracker)", "Environment",
                         "RSSI at 1 m", "Tracker alarm after", "Flip screen", "SD card",
                         "Known devices", "Forget all WiFi", "Exit to Launcher"};
  String vals[] = {
    cfg.sound ? "ON" : "OFF", String(cfg.volume), String(cfg.brightness),
    cfg.pingRate ? String(cfg.pingRate) + "/s" : String("off"),
    String(ENV_NAME[cfg.envIdx]) + " n=" + String(ENV_N[cfg.envIdx], 1),
    String(cfg.rssi1m) + " dBm", String(cfg.followMin) + " min", cfg.flip ? "YES" : "NO",
    sdOk ? sdInfo() : String("none (Enter: retry)"), String(knownCount()) + " (Enter: clear)",
    String(creds.size()) + " saved", hasL ? lname : String("not found"),
  };
  const int n = 12, rowH = 13, rows = 8, y0 = HEAD_H + 2;
  listScroll(setSel, setTop, n, rows);
  for (int r = 0; r < rows && setTop + r < n; r++) {
    int i = setTop + r;
    int y = y0 + r * rowH;
    bool sel = i == setSel;
    if (sel) canvas.fillRoundRect(2, y, W - 6, rowH, 3, C_PANEL2);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(top_left);
    canvas.setTextColor(sel ? C_ACCENT : C_TEXT);
    canvas.drawString(names[i], 8, y + 3);
    canvas.setTextDatum(top_right);
    canvas.setTextColor(sel ? C_KEY : C_DIM);
    bool adj = i <= 7;
    canvas.drawString(sel && adj ? "< " + vals[i] + " >" : vals[i], W - 8, y + 3);
  }
  canvas.setTextDatum(top_left);
  drawScrollbar(setTop, rows, n, y0, rows * rowH);
  drawHint(";.:select ,/:change Enter:do `:back");
}

void settingsInput(const Input &in) {
  if (in.back) { saveSettings(); go(S_MENU); return; }
  if (in.up) setSel = (setSel + 11) % 12;
  if (in.down) setSel = (setSel + 1) % 12;
  int d = in.right ? 1 : in.left ? -1 : 0;
  if (d) {
    switch (setSel) {
      case 0: cfg.sound = !cfg.sound; break;
      case 1: cfg.volume = constrain(cfg.volume + d * 20, 0, 255);
              M5Cardputer.Speaker.setVolume(cfg.volume); beep(1500, 40); break;
      case 2: cfg.brightness = constrain(cfg.brightness + d * 20, 20, 255);
              M5Cardputer.Display.setBrightness(cfg.brightness); break;
      case 3: {
        int idx = 0;
        for (int i = 0; i < 5; i++) if (PING_RATES[i] == cfg.pingRate) idx = i;
        cfg.pingRate = PING_RATES[constrain(idx + d, 0, 4)];
        break;
      }
      case 4: cfg.envIdx = constrain(cfg.envIdx + d, 0, 3); break;
      case 5: cfg.rssi1m = constrain(cfg.rssi1m + d, -80, -20); break;
      case 6: {
        int idx = 0;
        for (int i = 0; i < 6; i++) if (FOLLOW_OPTS[i] == cfg.followMin) idx = i;
        cfg.followMin = FOLLOW_OPTS[constrain(idx + d, 0, 5)];
        break;
      }
      case 7: cfg.flip = !cfg.flip; applyRotation(); break;
    }
  }
  if (in.enter) {
    switch (setSel) {
      case 0: cfg.sound = !cfg.sound; break;
      case 7: cfg.flip = !cfg.flip; applyRotation(); break;
      case 8: toast(sdInit() ? "SD card OK" : "No SD card", sdOk ? C_GOOD : C_BAD); break;
      case 9: clearKnown(); toast("Known devices cleared"); break;
      case 10: creds.clear(); storeCreds(); toast("All passwords erased", C_BAD); break;
      case 11: saveSettings(); exitToLauncher(); break;
    }
  }
}
