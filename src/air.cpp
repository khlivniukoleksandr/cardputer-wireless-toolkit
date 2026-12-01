// AIR MONITOR: стрибки по каналах 1–13, аналізатор каналів, список мереж,
// детектори deauth-флуду, beacon-спаму, Evil Twin; запис .pcap на SD.
#include "app.h"
#include <SD.h>

bool airActive = false;

struct AP {
  uint8_t bssid[6];
  char ssid[33];
  uint8_t ch;
  int8_t rssi;
  uint8_t enc;  // 0 open, 1 WEP, 2 WPA, 3 WPA2/3
  uint32_t first, last;
  uint16_t beacons;
  uint8_t flags;  // 1 twin, 2 hidden, 4 random BSSID
};
constexpr int MAX_AP = 64;
static AP aps[MAX_AP];
static volatile int apCount = 0;
static portMUX_TYPE apMux = portMUX_INITIALIZER_UNLOCKED;

struct ChStat {
  volatile uint32_t frames, deauth;
  float fps;           // кадрів/с при останньому відвідуванні
  uint32_t deauthTot;
};
static ChStat chs[14];
static volatile uint8_t curCh = 1;
static bool hopping = true;
static uint32_t dwellStart = 0;
static const uint32_t DWELL = 300;
static volatile uint32_t deauthTotal = 0;
static uint8_t deauthLastTarget[6];
static uint32_t newApTimes[64];
static volatile int newApPos = 0;
static int view = 0;  // 0 канали, 1 мережі, 2 атаки
static int apSel = 0, apTop = 0;
static uint16_t deauthHist[60];
static int dhPos = 0;
static bool wasConnected = false;

struct TwinMsg { char ssid[33]; uint8_t kind; };
static TwinMsg twinQ[4];
static volatile int twinN = 0;

static void parseBeacon(const uint8_t *f, int len, int8_t rssi, uint8_t rxch) {
  if (len < 36) return;
  const uint8_t *b = f + 16;  // BSSID = addr3
  uint16_t cap = f[34] | (f[35] << 8);
  char ssid[33] = "";
  uint8_t ch = rxch, enc = (cap & 0x10) ? 1 : 0;
  int o = 36;
  while (o + 2 <= len) {
    uint8_t id = f[o], l = f[o + 1];
    if (o + 2 + l > len) break;
    const uint8_t *v = f + o + 2;
    if (id == 0 && l <= 32) {
      memcpy(ssid, v, l);
      ssid[l] = 0;
      for (int k = 0; k < l; k++) if ((uint8_t)ssid[k] < 32) ssid[k] = '?';
    } else if (id == 3 && l == 1) ch = v[0];
    else if (id == 48) enc = 3;
    else if (id == 221 && l >= 4 && v[0] == 0x00 && v[1] == 0x50 && v[2] == 0xF2 && v[3] == 1 && enc < 2) enc = 2;
    o += 2 + l;
  }
  uint32_t now = millis();
  portENTER_CRITICAL(&apMux);
  int i = -1;
  for (int k = 0; k < apCount; k++)
    if (memcmp(aps[k].bssid, b, 6) == 0) { i = k; break; }
  bool isNew = false;
  if (i < 0) {
    if (apCount < MAX_AP) i = apCount++;
    else {  // витіснити найстаріший
      uint32_t old = UINT32_MAX;
      for (int k = 0; k < apCount; k++) if (aps[k].last < old) { old = aps[k].last; i = k; }
    }
    memset(&aps[i], 0, sizeof(AP));
    memcpy(aps[i].bssid, b, 6);
    aps[i].first = now;
    aps[i].rssi = rssi;
    isNew = true;
  }
  AP &a = aps[i];
  strlcpy(a.ssid, ssid, sizeof(a.ssid));
  a.ch = ch;
  a.enc = enc;
  a.rssi = (int8_t)((a.rssi * 3 + rssi) / 4);
  a.last = now;
  a.beacons++;
  a.flags = (a.flags & 1) | (ssid[0] ? 0 : 2) | ((b[0] & 0x02) ? 4 : 0);
  if (isNew) {
    newApTimes[newApPos % 64] = now;
    newApPos = newApPos + 1;
    // Evil Twin: та сама назва, інше шифрування
    if (ssid[0]) {
      for (int k = 0; k < apCount; k++) {
        if (k == i || strcmp(aps[k].ssid, ssid) != 0) continue;
        if (aps[k].enc != enc) {
          aps[k].flags |= 1;
          a.flags |= 1;
          if (twinN < 4) { strlcpy(twinQ[twinN].ssid, ssid, 33); twinQ[twinN].kind = 1; twinN = twinN + 1; }
          break;
        }
      }
    }
  }
  portEXIT_CRITICAL(&apMux);
}

static void airCb(void *buf, wifi_promiscuous_pkt_type_t type) {
  const wifi_promiscuous_pkt_t *p = (const wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = p->payload;
  int len = p->rx_ctrl.sig_len;
  if (len < 24) return;
  uint8_t ch = p->rx_ctrl.channel;
  if (ch >= 1 && ch <= 13) chs[ch].frames = chs[ch].frames + 1;
  if (pcapActive) pcapPush(f, len > 4 ? len - 4 : len, p->rx_ctrl.rssi);
  if (type != WIFI_PKT_MGMT) return;
  uint8_t sub = (f[0] >> 4) & 0xF;
  if (sub == 8 || sub == 5) parseBeacon(f, len - 4, p->rx_ctrl.rssi, ch);
  else if (sub == 12 || sub == 10) {
    if (ch >= 1 && ch <= 13) chs[ch].deauth = chs[ch].deauth + 1;
    deauthTotal = deauthTotal + 1;
    memcpy(deauthLastTarget, f + 16, 6);
  }
}

static void setChannel(uint8_t c) {
  curCh = c;
  esp_wifi_set_channel(c, WIFI_SECOND_CHAN_NONE);
  chs[c].frames = 0;
  dwellStart = millis();
}

int airApCount() { return apCount; }

void airStart() {
  if (airActive) return;
  wasConnected = wifiConnected();
  arpStop();
  pingStop(pTrack);
  snifferEnable(false);
  WiFi.setAutoReconnect(false);
  WiFi.disconnect();
  delay(100);
  portENTER_CRITICAL(&apMux);
  apCount = 0;
  portEXIT_CRITICAL(&apMux);
  memset(chs, 0, sizeof(chs));
  memset(deauthHist, 0, sizeof(deauthHist));
  newApPos = 0;
  memset(newApTimes, 0, sizeof(newApTimes));
  wifi_promiscuous_filter_t flt = {};
  flt.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA;
  esp_wifi_set_promiscuous_filter(&flt);
  esp_wifi_set_promiscuous_rx_cb(&airCb);
  esp_wifi_set_promiscuous(true);
  airActive = true;
  hopping = true;
  setChannel(1);
  logEvent(EV_INFO, "AIR", "Air monitor started");
}

void airStop() {
  if (!airActive) return;
  if (pcapActive) pcapStop();
  esp_wifi_set_promiscuous(false);
  airActive = false;
  WiFi.setAutoReconnect(true);
  if (wasConnected && !creds.empty()) {
    int ci = findCred(connSsid);
    if (ci < 0) ci = 0;
    connSsid = creds[ci].ssid;
    pendPass = creds[ci].pass;
    WiFi.begin(creds[ci].ssid.c_str(), creds[ci].pass.c_str());
  }
}

void airTick() {
  if (!airActive) return;
  uint32_t now = millis();
  // стрибки каналів
  if (now - dwellStart >= DWELL) {
    uint8_t c = curCh;
    chs[c].fps = chs[c].frames * 1000.0f / max<uint32_t>(1, now - dwellStart);
    if (hopping) setChannel(c % 13 + 1);
    else { chs[c].frames = 0; dwellStart = now; }
  }
  static uint32_t lastDbg = 0;
  if (now - lastDbg > 5000) {
    lastDbg = now;
    Serial.printf("  air| ch%d aps=%d deauth=%lu pcap=%d frames=%lu drops=%lu | fps:", curCh, (int)apCount,
                  (unsigned long)deauthTotal, (int)pcapActive, (unsigned long)pcapFrames, (unsigned long)pcapDrops);
    for (int c = 1; c <= 13; c++) Serial.printf(" %d", (int)chs[c].fps);
    Serial.println();
  }
  // щосекундні детектори
  static uint32_t lastSec = 0, lastDeauth = 0, lastDeauthAlert = 0, lastSpamAlert = 0;
  if (now - lastSec >= 1000) {
    lastSec = now;
    uint32_t dt = deauthTotal;
    uint32_t rate = dt - lastDeauth;
    lastDeauth = dt;
    deauthHist[dhPos] = rate;
    dhPos = (dhPos + 1) % 60;
    for (int c = 1; c <= 13; c++) { chs[c].deauthTot += chs[c].deauth; chs[c].deauth = 0; }
    // при стрибках бачимо ~1/13 часу — нормуємо
    float eff = hopping ? rate * 13.0f / 3.0f : rate;
    if (eff >= 15 && now - lastDeauthAlert > 30000) {
      lastDeauthAlert = now;
      logEvent(EV_ALERT, "DEAUTH", "Deauth flood ~%d/s, target %s", (int)eff, macStr(deauthLastTarget).c_str());
    }
    int fresh = 0;
    for (int k = 0; k < 64; k++) if (newApTimes[k] && now - newApTimes[k] < 10000) fresh++;
    if (fresh >= 30 && now - dwellStart > 0 && now - lastSpamAlert > 60000 && newApPos > 60) {
      lastSpamAlert = now;
      logEvent(EV_ALERT, "SPAM", "Beacon spam: %d new fake APs in 10s", fresh);
    }
    while (twinN > 0) {
      TwinMsg m;
      portENTER_CRITICAL(&apMux);
      m = twinQ[twinN - 1];
      twinN = twinN - 1;
      portEXIT_CRITICAL(&apMux);
      logEvent(EV_ALERT, "TWIN", "Evil twin? \"%s\" open+secured copies", m.ssid);
    }
  }
}

// ============================================================
//                          PCAP
// ============================================================
volatile bool pcapActive = false;
volatile uint32_t pcapFrames = 0, pcapDrops = 0;
String pcapFile;
static uint8_t *pcRing = nullptr;
static const uint32_t PC_SIZE = 24 * 1024;
static volatile uint32_t pcHead = 0, pcTail = 0;  // байтові лічильники
static portMUX_TYPE pcMux = portMUX_INITIALIZER_UNLOCKED;
static File pcF;
static volatile bool pcStop = false;
static TaskHandle_t pcTask = nullptr;

void pcapPush(const uint8_t *data, uint16_t len, int8_t) {
  if (!pcRing) return;
  uint16_t cap = min<uint16_t>(len, 512);
  uint32_t need = 16 + cap;
  uint64_t us = esp_timer_get_time();
  bool ep;
  uint32_t base = nowStamp(ep);
  uint32_t hdr[4] = {ep ? base : (uint32_t)(us / 1000000), (uint32_t)(us % 1000000), cap, len};
  portENTER_CRITICAL(&pcMux);
  if (PC_SIZE - (pcHead - pcTail) < need) { pcapDrops = pcapDrops + 1; portEXIT_CRITICAL(&pcMux); return; }
  const uint8_t *srcs[2] = {(const uint8_t *)hdr, data};
  uint32_t lens[2] = {16, cap};
  for (int s = 0; s < 2; s++) {
    for (uint32_t k = 0; k < lens[s]; k++) pcRing[(pcHead + k) % PC_SIZE] = srcs[s][k];
    pcHead = pcHead + lens[s];
  }
  pcapFrames = pcapFrames + 1;
  portEXIT_CRITICAL(&pcMux);
}

static void pcWriter(void *) {
  static uint8_t chunk[2048];
  uint32_t lastFlush = millis();
  while (true) {
    uint32_t n;
    portENTER_CRITICAL(&pcMux);
    n = min<uint32_t>(pcHead - pcTail, sizeof(chunk));
    for (uint32_t k = 0; k < n; k++) chunk[k] = pcRing[(pcTail + k) % PC_SIZE];
    pcTail = pcTail + n;
    portEXIT_CRITICAL(&pcMux);
    if (n) pcF.write(chunk, n);
    if (millis() - lastFlush > 1000) { pcF.flush(); lastFlush = millis(); }
    if (!n) {
      if (pcStop) break;
      delay(30);
    }
  }
  pcF.flush();
  pcF.close();
  pcTask = nullptr;
  vTaskDelete(nullptr);
}

bool pcapStart(const char *tag) {
  if (pcapActive) return true;
  if (!sdOk && !sdInit()) { toast("No SD card", C_BAD); return false; }
  pcRing = (uint8_t *)malloc(PC_SIZE);
  if (!pcRing) { toast("No memory", C_BAD); return false; }
  pcapFile = sdNextName(tag, "pcap");
  pcF = SD.open(pcapFile, FILE_WRITE);
  if (!pcF) { free(pcRing); pcRing = nullptr; toast("SD write error", C_BAD); return false; }
  uint32_t gh[6] = {0xa1b2c3d4, 0x00040002, 0, 0, 512, 105};  // LINKTYPE_IEEE802_11
  pcF.write((uint8_t *)gh, 24);
  pcHead = pcTail = 0;
  pcapFrames = pcapDrops = 0;
  pcStop = false;
  pcapActive = true;
  xTaskCreatePinnedToCore(pcWriter, "pcap", 4096, nullptr, 1, &pcTask, 1);
  logEvent(EV_INFO, "PCAP", "Capture -> %s", pcapFile.c_str());
  return true;
}
void pcapStop() {
  if (!pcapActive) return;
  pcapActive = false;
  pcStop = true;
  for (int i = 0; i < 200 && pcTask; i++) delay(10);
  free(pcRing);
  pcRing = nullptr;
  logEvent(EV_INFO, "PCAP", "Saved %lu frames (%lu dropped)", (unsigned long)pcapFrames, (unsigned long)pcapDrops);
}

// ============================================================
//                        ЕКРАНИ AIR
// ============================================================
static AP apView[MAX_AP];
static int apViewN = 0;
static void apSnapshot() {
  portENTER_CRITICAL(&apMux);
  apViewN = apCount;
  memcpy(apView, aps, sizeof(AP) * apViewN);
  portEXIT_CRITICAL(&apMux);
  std::sort(apView, apView + apViewN, [](const AP &a, const AP &b) { return a.rssi > b.rssi; });
}

static int bestChannel(int apsPer[14]) {
  int best = 1;
  float bestScore = 1e9;
  for (int c : {1, 6, 11}) {
    float s = 0;
    for (int k = 0; k < apViewN; k++) {
      int d = abs(apView[k].ch - c);
      if (d <= 4) s += (apView[k].rssi + 100) * (5 - d) / 5.0f;
    }
    s += chs[c].fps * 0.5f;
    if (s < bestScore) { bestScore = s; best = c; }
  }
  return best;
}

static void drawChannels() {
  int apsPer[14] = {0};
  for (int k = 0; k < apViewN; k++) if (apView[k].ch >= 1 && apView[k].ch <= 13) apsPer[apView[k].ch]++;
  int maxA = 1;
  float maxF = 1;
  for (int c = 1; c <= 13; c++) { maxA = max(maxA, apsPer[c]); maxF = max(maxF, chs[c].fps); }
  int best = bestChannel(apsPer);
  const int x0 = 6, y0 = 26, gh = 70, bw = 17;
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString("APs", 4, 15);
  canvas.setTextColor(C_ACCENT2);
  canvas.drawString("traffic", 30, 15);
  for (int c = 1; c <= 13; c++) {
    int x = x0 + (c - 1) * bw;
    int ha = gh * apsPer[c] / maxA;
    int hf = (int)(gh * chs[c].fps / maxF);
    if (c == curCh) canvas.fillRect(x - 1, y0, bw - 1, gh + 1, C_PANEL);
    canvas.fillRect(x, y0 + gh - ha, 7, ha, c == best ? C_GOOD : C_ACCENT);
    canvas.fillRect(x + 8, y0 + gh - hf, 6, hf, C_ACCENT2);
    if (chs[c].deauthTot) canvas.fillCircle(x + 7, y0 + 3, 2, C_BAD);
    canvas.setTextDatum(top_center);
    canvas.setTextColor(c == curCh ? C_TEXT : C_DIM);
    canvas.drawString(String(c), x + 7, y0 + gh + 2);
    if (apsPer[c]) { canvas.setTextColor(C_TEXT); canvas.drawString(String(apsPer[c]), x + 4, y0 + gh - ha - 9 < y0 ? y0 : y0 + gh - ha - 9); }
  }
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_GOOD);
  canvas.drawString("Best: ch" + String(best), 4, 108);
  canvas.setTextColor(C_DIM);
  canvas.drawString(String(apViewN) + " APs " + (hopping ? "hop" : "lock ch" + String(curCh)), 90, 108);
  if (pcapActive) {
    canvas.setTextColor(C_BAD);
    canvas.drawString("REC " + String(pcapFrames), 180, 108);
  }
}

static void drawNetworks() {
  const int y0 = HEAD_H + 1, rowH = 18, rows = 6;
  listScroll(apSel, apTop, apViewN, rows);
  if (!apViewN) drawEmpty("Listening...", true);
  for (int r = 0; r < rows && apTop + r < apViewN; r++) {
    const AP &a = apView[apTop + r];
    int y = y0 + r * rowH;
    bool sel = apTop + r == apSel;
    if (sel) canvas.fillRoundRect(2, y + 1, W - 7, rowH - 2, 4, C_PANEL2);
    drawBars(6, y + 3, a.rssi, rssiColor(a.rssi + 15));
    canvas.setFont(&fonts::Font2);
    canvas.setTextDatum(top_left);
    uint16_t col = (a.flags & 1) ? C_BAD : a.enc == 0 ? C_WARN : C_TEXT;
    canvas.setTextColor(col);
    canvas.drawString(fit(a.ssid[0] ? String(a.ssid) : String("<hidden>"), 110), 26, y + 2);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor((a.flags & 1) ? C_BAD : C_DIM);
    const char *encs[] = {"OPEN", "WEP", "WPA", "WPA2"};
    canvas.drawString((a.flags & 1) ? "TWIN!" : encs[a.enc], 140, y + 5);
    canvas.setTextColor(C_DIM);
    canvas.setTextDatum(top_right);
    canvas.drawString(String(a.rssi), 200, y + 5);
    canvas.drawString("c" + String(a.ch), 230, y + 5);
    canvas.setTextDatum(top_left);
  }
  drawScrollbar(apTop, rows, apViewN, y0, rows * rowH);
}

static void drawAttacks() {
  uint32_t now = millis();
  int fresh = 0;
  for (int k = 0; k < 64; k++) if (newApTimes[k] && now - newApTimes[k] < 10000) fresh++;
  int twins = 0, open = 0, rnd = 0;
  for (int k = 0; k < apViewN; k++) {
    if (apView[k].flags & 1) twins++;
    if (apView[k].enc == 0) open++;
    if (apView[k].flags & 4) rnd++;
  }
  uint32_t lastD = deauthHist[(dhPos + 59) % 60];
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  struct Row { const char *n; String v; bool bad; };
  Row rows[] = {
    {"Deauth/disassoc", String(lastD) + "/s  total " + String(deauthTotal), lastD >= 3},
    {"New APs (10s)", String(fresh) + (fresh >= 30 ? "  BEACON SPAM!" : ""), fresh >= 30},
    {"Evil twins", String(twins / 2 + (twins % 2)), twins > 0},
    {"Open networks", String(open), false},
    {"Random BSSIDs", String(rnd), rnd > 10},
  };
  for (int i = 0; i < 5; i++) {
    int y = 16 + i * 12;
    canvas.setTextColor(C_DIM);
    canvas.drawString(rows[i].n, 6, y);
    canvas.setTextColor(rows[i].bad ? C_BAD : C_GOOD);
    canvas.drawString(rows[i].v, 110, y);
  }
  canvas.setTextColor(C_DIM);
  canvas.drawString("deauth/s, 60s", 6, 78);
  canvas.drawRoundRect(2, 87, W - 4, 34, 3, C_PANEL2);
  drawSpark(4, 89, W - 8, 30, deauthHist, 60, dhPos, C_BAD, 0);
}

void drawAir() {
  apSnapshot();
  const char *titles[] = {"AIR: CHANNELS", "AIR: NETWORKS", "AIR: ATTACKS"};
  drawHeader(titles[view]);
  if (view == 0) drawChannels();
  else if (view == 1) drawNetworks();
  else drawAttacks();
  drawHint(hopping ? "Tab:view H:lock P:pcap `:back" : "Tab:view H:hop ,/:ch P:pcap `:back");
}

void airInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.tab) view = (view + 1) % 3;
  if (view == 1) { if (in.up) apSel--; if (in.down) apSel++; }
  if (key(in, 'h')) { hopping = !hopping; toast(hopping ? "Channel hopping" : "Locked on ch" + String(curCh)); }
  if (!hopping && (in.left || in.right)) setChannel(in.right ? curCh % 13 + 1 : (curCh + 11) % 13 + 1);
  if (view == 0 && hopping && (in.left || in.right)) { hopping = false; setChannel(curCh); }
  if (key(in, 'p')) {
    if (pcapActive) { pcapStop(); toast("Saved " + pcapFile.substring(pcapFile.lastIndexOf('/') + 1), C_GOOD); }
    else if (pcapStart("air")) toast("Recording to SD...", C_BAD);
  }
}
