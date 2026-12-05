// BLE: сканер, трекер, детектор BLE-спаму (Flipper/AppleJuice тощо),
// детектор стеження (AirTag/SmartTag/Tile/Find My Device), датчики (pvvx/ATC/BTHome/MiBeacon).
#include "app.h"
#include <BLE.h>

bool bleScanning = false;
static bool bleInited = false;

enum BleKind : uint8_t {
  BK_OTHER, BK_APPLE, BK_FINDMY, BK_APPLE_PP, BK_APPLE_NA, BK_SAMSUNG, BK_SMARTTAG, BK_TILE,
  BK_GFMDN, BK_FASTPAIR, BK_SWIFT, BK_SENSOR, BK_IBEACON, BK_EDDY, BK__N
};
static const char *KIND_NAME[] = {"", "Apple", "Find My/AirTag", "AirPods/Apple", "Apple action", "Samsung",
                                  "SmartTag", "Tile", "Google FindMy", "Fast Pair", "MS SwiftPair",
                                  "Sensor", "iBeacon", "Eddystone"};
static bool isTrackerKind(uint8_t k) { return k == BK_FINDMY || k == BK_SMARTTAG || k == BK_TILE || k == BK_GFMDN; }
static int spamSlot(uint8_t k) {
  switch (k) {
    case BK_APPLE_PP: case BK_APPLE_NA: return 0;
    case BK_FASTPAIR: return 1;
    case BK_SAMSUNG: return 2;
    case BK_SWIFT: return 3;
    default: return -1;
  }
}
static const char *SPAM_NAME[] = {"Apple popups", "Android FastPair", "Samsung", "Windows SwiftPair"};

struct BleDev {
  uint8_t addr[6];
  int8_t rssi;
  float rssiF;
  uint32_t first, last, cnt;
  char name[20];
  uint8_t kind;
  uint16_t company;
  // датчик
  bool sensor;
  int16_t temp10;  // 0.1 °C
  int16_t hum10;   // 0.1 %
  int16_t batt;    // %, -1 нема
  uint32_t sensT;
  // трекер
  uint32_t trackFirst;
  bool followAlerted;
};
constexpr int MAX_BLE = 64;
static BleDev bdev[MAX_BLE];
static volatile int bleN = 0;
static portMUX_TYPE bleMux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t spamTimes[4][32];
static volatile uint8_t spamPos[4] = {0};
static volatile uint32_t advTotal = 0;
static uint32_t spamLastAlert[4] = {0};
static int spamNow[4] = {0};

static int bleFindLocked(const uint8_t *a) {
  for (int i = 0; i < bleN; i++)
    if (memcmp(bdev[i].addr, a, 6) == 0) return i;
  return -1;
}

// ------- розбір датчиків -------
static void parseSensor(BleDev &d, uint16_t uuid, const uint8_t *v, int l) {
  if (uuid == 0x181A && l == 13) {  // ATC1441
    d.temp10 = (int16_t)((v[6] << 8) | v[7]);
    d.hum10 = v[8] * 10;
    d.batt = v[9];
    d.sensor = true;
  } else if (uuid == 0x181A && l >= 15) {  // pvvx
    d.temp10 = (int16_t)(v[6] | (v[7] << 8)) / 10;
    d.hum10 = (uint16_t)(v[8] | (v[9] << 8)) / 10;
    d.batt = v[12];
    d.sensor = true;
  } else if (uuid == 0xFCD2 && l >= 2 && !(v[0] & 1)) {  // BTHome v2 без шифрування
    int o = 1;
    while (o < l) {
      uint8_t id = v[o++];
      int n;
      switch (id) {
        case 0x00: n = 1; break;
        case 0x01: n = 1; if (o < l) d.batt = v[o]; break;
        case 0x02: n = 2; if (o + 1 < l) d.temp10 = (int16_t)(v[o] | (v[o + 1] << 8)) / 10; d.sensor = true; break;
        case 0x03: n = 2; if (o + 1 < l) d.hum10 = (uint16_t)(v[o] | (v[o + 1] << 8)) / 10; break;
        case 0x2E: n = 1; if (o < l) d.hum10 = v[o] * 10; break;
        case 0x45: n = 2; if (o + 1 < l) d.temp10 = (int16_t)(v[o] | (v[o + 1] << 8)); d.sensor = true; break;
        case 0x04: case 0x0A: case 0x4B: n = 3; break;
        case 0x05: case 0x3E: case 0x4C: case 0x4D: case 0x4E: n = 4; break;
        case 0x06: case 0x07: case 0x08: case 0x09: case 0x0B: case 0x0C: case 0x0D: case 0x0E:
        case 0x12: case 0x13: case 0x14: case 0x3D: case 0x3F: case 0x40: case 0x41: case 0x43:
        case 0x44: case 0x46: case 0x47: case 0x48: case 0x49: case 0x4A: case 0x51: case 0x52: n = 2; break;
        default:
          if ((id >= 0x0F && id <= 0x11) || (id >= 0x15 && id <= 0x2D) || id == 0x2F || id == 0x3A) n = 1;
          else return;
      }
      o += n;
    }
  } else if (uuid == 0xFE95 && l >= 5) {  // Xiaomi MiBeacon (лише нешифрований)
    uint16_t fc = v[0] | (v[1] << 8);
    if (fc & 0x08) return;
    int o = 5;
    if (fc & 0x10) o += 6;
    if (fc & 0x20) o += 1;
    if (!(fc & 0x40) || o + 3 > l) return;
    uint16_t t = v[o] | (v[o + 1] << 8);
    uint8_t ol = v[o + 2];
    const uint8_t *x = v + o + 3;
    if (o + 3 + ol > l) return;
    if (t == 0x1004 && ol == 2) { d.temp10 = (int16_t)(x[0] | (x[1] << 8)); d.sensor = true; }
    else if (t == 0x1006 && ol == 2) d.hum10 = x[0] | (x[1] << 8);
    else if (t == 0x100A && ol == 1) d.batt = x[0];
    else if (t == 0x100D && ol == 4) {
      d.temp10 = (int16_t)(x[0] | (x[1] << 8));
      d.hum10 = x[2] | (x[3] << 8);
      d.sensor = true;
    }
  }
}

static void onAdv(const BLEAdvertisedDevice &dev) {
  uint8_t a[6];
  dev.getAddress().toEspBdAddr(a);
  int8_t rssi = dev.getRSSI();
  const uint8_t *p = dev.getPayload();
  size_t len = dev.getPayloadLength();
  uint32_t now = millis();
  advTotal = advTotal + 1;

  uint8_t kind = BK_OTHER;
  uint16_t company = 0;
  char name[20] = "";
  struct SD_ { uint16_t uuid; const uint8_t *v; int l; } sdat[3];
  int sdn = 0;
  for (size_t o = 0; p && o + 1 < len;) {
    uint8_t l = p[o];
    if (!l || o + 1 + l > len) break;
    uint8_t t = p[o + 1];
    const uint8_t *v = p + o + 2;
    int vl = l - 1;
    if ((t == 0x08 || t == 0x09) && vl > 0) {
      int n = min(vl, 19);
      memcpy(name, v, n);
      name[n] = 0;
    } else if (t == 0xFF && vl >= 2) {
      company = v[0] | (v[1] << 8);
      if (company == 0x004C && vl >= 3) {
        uint8_t at = v[2];
        if (at == 0x12) kind = BK_FINDMY;
        else if (at == 0x07) kind = BK_APPLE_PP;
        else if (at == 0x0F) kind = BK_APPLE_NA;
        else if (at == 0x02) kind = BK_IBEACON;
        else if (kind == BK_OTHER) kind = BK_APPLE;
      } else if (company == 0x0075 && kind == BK_OTHER) kind = BK_SAMSUNG;
      else if (company == 0x0006 && vl >= 5 && v[2] == 0x03 && v[3] == 0x00 && v[4] == 0x80) kind = BK_SWIFT;
    } else if (t == 0x16 && vl >= 2) {
      uint16_t uuid = v[0] | (v[1] << 8);
      if (uuid == 0xFE2C) kind = BK_FASTPAIR;
      else if (uuid == 0xFD5A) kind = BK_SMARTTAG;
      else if (uuid == 0xFEED || uuid == 0xFEEC) kind = BK_TILE;
      else if (uuid == 0xFEAA) kind = (vl >= 3 && (v[2] == 0x40 || v[2] == 0x41)) ? BK_GFMDN : BK_EDDY;
      else if ((uuid == 0x181A || uuid == 0xFCD2 || uuid == 0xFE95) && sdn < 3) sdat[sdn++] = {uuid, v + 2, vl - 2};
    } else if ((t == 0x02 || t == 0x03) && vl >= 2) {
      for (int k = 0; k + 1 < vl; k += 2) {
        uint16_t uuid = v[k] | (v[k + 1] << 8);
        if (uuid == 0xFEED && kind == BK_OTHER) kind = BK_TILE;
        if (uuid == 0xFD5A && kind == BK_OTHER) kind = BK_SMARTTAG;
      }
    }
    o += 1 + l;
  }

  portENTER_CRITICAL(&bleMux);
  int i = bleFindLocked(a);
  bool isNew = i < 0;
  if (isNew) {
    if (bleN < MAX_BLE) i = bleN++;
    else {
      uint32_t old = UINT32_MAX;
      for (int k = 0; k < bleN; k++) if (bdev[k].last < old && !bdev[k].sensor) { old = bdev[k].last; i = k; }
      if (i < 0) i = 0;
    }
    memset(&bdev[i], 0, sizeof(BleDev));
    memcpy(bdev[i].addr, a, 6);
    bdev[i].first = now;
    bdev[i].rssiF = rssi;
    bdev[i].batt = -1;
    int s = spamSlot(kind);
    if (s >= 0) { spamTimes[s][spamPos[s] % 32] = now; spamPos[s] = spamPos[s] + 1; }
  }
  BleDev &d = bdev[i];
  if (isTrackerKind(kind) && (!d.trackFirst || now - d.last > 120000)) d.trackFirst = now;
  d.rssi = rssi;
  d.rssiF = d.rssiF * 0.7f + rssi * 0.3f;
  d.last = now;
  d.cnt++;
  if (name[0]) strlcpy(d.name, name, sizeof(d.name));
  if (kind != BK_OTHER || !d.kind) d.kind = kind;
  if (company) d.company = company;
  for (int k = 0; k < sdn; k++) { parseSensor(d, sdat[k].uuid, sdat[k].v, sdat[k].l); d.sensT = now; }
  if (d.sensor) d.kind = BK_SENSOR;
  portEXIT_CRITICAL(&bleMux);

  if (targetType == T_BLE && memcmp(a, targetMac, 6) == 0) pushSample(rssi);
}

int bleCount() { return bleN; }
uint32_t bleAdv() { return advTotal; }

void bleStart() {
  if (bleScanning) return;
  if (!bleInited) {
    esp_log_level_set("NimBLE", ESP_LOG_NONE);
    Serial.printf("BLE start: heap=%u largest=%u internal=%u\n", (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    BTStatus st = BLE.begin("");
    if (!st) { toast("BLE init failed", C_BAD); Serial.printf("BLE init failed: %s\n", st.toString()); return; }
    bleInited = true;
  }
  BLEScan s = BLE.getScan();
  if (!s) { toast("BLE scan unavailable", C_BAD); return; }
  s.onResult(onAdv);
  s.setActiveScan(true);
  s.setInterval(100);
  s.setWindow(90);
  s.setFilterDuplicates(false);
  if (s.start(0, false)) bleScanning = true;
  else toast("BLE scan failed", C_BAD);
}
void bleStop() {
  if (!bleScanning) return;
  BLEScan s = BLE.getScan();
  s.stop();
  s.clearResults();
  s.resetCallbacks();
  bleScanning = false;
  BLE.end(false);  // звільнити пам'ять для Wi-Fi
  bleInited = false;
}

void bleTick() {
  if (!bleScanning) return;
  uint32_t now = millis();
  static uint32_t lastClr = 0;
  if (now - lastClr > 4000) {  // не даємо бібліотеці накопичувати результати
    lastClr = now;
    BLE.getScan().clearResults();
  }
  // BLE-спам: багато нових випадкових адрес одного типу за 5 с
  for (int s = 0; s < 4; s++) {
    int c = 0;
    for (int k = 0; k < 32; k++) if (spamTimes[s][k] && now - spamTimes[s][k] < 5000) c++;
    spamNow[s] = c;
    if (c >= 12 && now - spamLastAlert[s] > 30000) {
      spamLastAlert[s] = now;
      logEvent(EV_ALERT, "BLESP", "BLE spam: %s (%d fake devices/5s)", SPAM_NAME[s], c);
    }
  }
  // трекер іде за вами
  struct F { uint8_t a[6]; uint8_t kind; uint32_t mins; };
  F f[4];
  int fn = 0;
  portENTER_CRITICAL(&bleMux);
  for (int i = 0; i < bleN && fn < 4; i++) {
    BleDev &d = bdev[i];
    if (!isTrackerKind(d.kind) || d.followAlerted || !d.trackFirst) continue;
    if (now - d.last < 60000 && now - d.trackFirst > (uint32_t)cfg.followMin * 60000) {
      d.followAlerted = true;
      memcpy(f[fn].a, d.addr, 6);
      f[fn].kind = d.kind;
      f[fn].mins = (now - d.trackFirst) / 60000;
      fn++;
    }
  }
  portEXIT_CRITICAL(&bleMux);
  for (int k = 0; k < fn; k++)
    logEvent(EV_ALERT, "TRACK", "%s %s near you %lu min - following?", KIND_NAME[f[k].kind],
             macStr(f[k].a).c_str(), (unsigned long)f[k].mins);
}

// ============================================================
//                          ЕКРАНИ
// ============================================================
static BleDev bview[MAX_BLE];
static int bviewN = 0;
static int bSel = 0, bTop = 0, bFilter = 0;  // 0 всі, 1 трекери, 2 з іменем
static int gSel = 0, gTop = 0;

static void bleSnapshot(int filter) {
  uint32_t now = millis();
  bviewN = 0;
  portENTER_CRITICAL(&bleMux);
  for (int i = 0; i < bleN; i++) {
    const BleDev &d = bdev[i];
    if (now - d.last > 60000) continue;
    if (filter == 1 && !isTrackerKind(d.kind)) continue;
    if (filter == 2 && !d.name[0]) continue;
    if (filter == 3 && !d.sensor) continue;
    bview[bviewN++] = d;
  }
  portEXIT_CRITICAL(&bleMux);
  std::sort(bview, bview + bviewN, [](const BleDev &a, const BleDev &b) { return a.rssiF > b.rssiF; });
}

static String bleLabel(const BleDev &d) {
  if (d.name[0]) return d.name;
  if (d.kind) return KIND_NAME[d.kind];
  return "BLE device";
}

static bool exportBle() {
  if (!sdOk && !sdInit()) return false;
  bleSnapshot(0);
  String fn = sdNextName("ble", "csv");
  String out = "addr,name,kind,company,rssi,seen_s\r\n";
  char b[160];
  for (int i = 0; i < bviewN; i++) {
    snprintf(b, sizeof(b), "%s,\"%s\",%s,%04X,%d,%lu\r\n", macStr(bview[i].addr).c_str(), bview[i].name,
             KIND_NAME[bview[i].kind], bview[i].company, (int)bview[i].rssiF,
             (unsigned long)((millis() - bview[i].first) / 1000));
    out += b;
  }
  if (!sdWriteText(fn, out)) return false;
  toast("Saved " + fn.substring(fn.lastIndexOf('/') + 1), C_GOOD);
  return true;
}

void drawBle() {
  bleSnapshot(bFilter);
  const char *fl[] = {"all", "trackers", "named", "sensors"};
  char t[40];
  snprintf(t, sizeof(t), "BLE  %d  [%s]", bviewN, fl[bFilter]);
  drawHeader(t);
  const int y0 = HEAD_H + 1, rowH = 22, rows = 5;
  listScroll(bSel, bTop, bviewN, rows);
  if (!bleScanning) drawEmpty("BLE not running", false);
  else if (!bviewN) drawEmpty("Scanning BLE...", true);
  for (int r = 0; r < rows && bTop + r < bviewN; r++) {
    const BleDev &d = bview[bTop + r];
    int y = y0 + r * rowH;
    bool sel = bTop + r == bSel;
    if (sel) {
      canvas.fillRoundRect(2, y + 1, W - 7, rowH - 2, 4, C_PANEL2);
      canvas.drawRoundRect(2, y + 1, W - 7, rowH - 2, 4, C_ACCENT);
    }
    canvas.setTextDatum(top_left);
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(isTrackerKind(d.kind) ? C_ACCENT2 : d.name[0] ? C_TEXT : C_DIM);
    canvas.drawString(fit(bleLabel(d), 120), 8, y + 3);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_DIM);
    canvas.drawString(macStr(d.addr), 130, y + 12);
    if (d.kind && d.name[0]) { canvas.setTextColor(C_ACCENT); canvas.drawString(fit(KIND_NAME[d.kind], 80), 130, y + 3); }
    int rv = (int)lroundf(d.rssiF);
    drawBars(216, y + 5, rv, rssiColor(rv));
    canvas.setTextColor(rssiColor(rv));
    canvas.setTextDatum(top_right);
    canvas.drawString(String(rv), 214, y + 3);
    canvas.setTextDatum(top_left);
  }
  drawScrollbar(bTop, rows, bviewN, y0, rows * rowH);
  drawHint("Enter:track F:filter E:save `:back");
}

void bleInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.up) bSel--;
  if (in.down) bSel++;
  if (key(in, 'f')) { bFilter = (bFilter + 1) % 4; bSel = bTop = 0; }
  if (key(in, 'e') && !exportBle()) toast("No SD card", C_BAD);
  if (in.enter && bSel < bviewN) {
    selectBleTarget(bview[bSel].addr, bleLabel(bview[bSel]).c_str());
    openTracker();
  }
}

void drawBleGuard() {
  drawHeader("BLE GUARD");
  bleSnapshot(1);
  uint32_t now = millis();
  // панель спаму
  int worst = -1, wv = 0;
  for (int s = 0; s < 4; s++) if (spamNow[s] > wv) { wv = spamNow[s]; worst = s; }
  bool spam = wv >= 12;
  canvas.fillRoundRect(3, 15, W - 6, 30, 5, spam ? 0x6000 : C_PANEL);
  canvas.drawRoundRect(3, 15, W - 6, 30, 5, spam ? C_BAD : C_GOOD);
  canvas.setTextDatum(top_left);
  canvas.setFont(&fonts::FreeSansBold9pt7b);
  canvas.setTextColor(spam ? C_BAD : C_GOOD);
  canvas.drawString(spam ? "BLE SPAM!" : "No BLE spam", 10, 19);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString(spam ? String(SPAM_NAME[worst]) + " " + wv + "/5s" : String((int)advTotal) + " adv packets", 126, 20);
  canvas.drawString(String("Ap") + spamNow[0] + " FP" + spamNow[1] + " Sa" + spamNow[2] + " MS" + spamNow[3], 126, 31);
  // трекери
  canvas.setTextColor(C_ACCENT);
  canvas.drawString("Trackers nearby: " + String(bviewN) + "   alert after " + String(cfg.followMin) + " min", 4, 49);
  const int y0 = 59, rowH = 16, rows = 4;
  listScroll(gSel, gTop, bviewN, rows);
  if (!bviewN) {
    canvas.setTextColor(C_DIM);
    canvas.drawString("No AirTag / SmartTag / Tile around", 30, 80);
  }
  for (int r = 0; r < rows && gTop + r < bviewN; r++) {
    const BleDev &d = bview[gTop + r];
    int y = y0 + r * rowH;
    bool sel = gTop + r == gSel;
    if (sel) canvas.fillRoundRect(2, y, W - 7, rowH - 1, 3, C_PANEL2);
    uint32_t mins = d.trackFirst ? (now - d.trackFirst) / 60000 : 0;
    bool follow = mins >= (uint32_t)cfg.followMin;
    canvas.setTextColor(follow ? C_BAD : C_ACCENT2);
    canvas.drawString(fit(KIND_NAME[d.kind], 80), 6, y + 4);
    canvas.setTextColor(C_DIM);
    canvas.drawString(macStr(d.addr), 88, y + 4);
    canvas.setTextColor(follow ? C_BAD : C_TEXT);
    canvas.setTextDatum(top_right);
    canvas.drawString(String(mins) + "m " + String((int)d.rssiF), W - 6, y + 4);
    canvas.setTextDatum(top_left);
  }
  drawHint("Enter:track ;.:select `:back");
}

void bleGuardInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.up) gSel--;
  if (in.down) gSel++;
  if (in.enter && gSel < bviewN) {
    selectBleTarget(bview[gSel].addr, KIND_NAME[bview[gSel].kind]);
    openTracker();
  }
}

void drawSensors() {
  drawHeader("BLE SENSORS");
  bleSnapshot(3);
  if (!bviewN) {
    drawEmpty("Waiting for sensors...", true);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(top_center);
    canvas.setTextColor(C_DIM);
    canvas.drawString("pvvx / ATC / BTHome / MiBeacon", W / 2, 104);
    canvas.setTextDatum(top_left);
  }
  uint32_t now = millis();
  for (int i = 0; i < bviewN && i < 6; i++) {
    const BleDev &d = bview[i];
    int x = 3 + (i % 2) * 118, y = 15 + (i / 2) * 36;
    canvas.fillRoundRect(x, y, 115, 34, 5, C_PANEL);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(top_left);
    canvas.setTextColor(C_DIM);
    canvas.drawString(fit(d.name[0] ? String(d.name) : macStr(d.addr).substring(9), 70), x + 4, y + 3);
    if (d.batt >= 0) { canvas.setTextDatum(top_right); canvas.drawString(String(d.batt) + "%", x + 111, y + 3); }
    canvas.setTextDatum(top_left);
    canvas.setFont(&fonts::Font4);
    canvas.setTextColor(C_ACCENT2);
    canvas.drawString(String(d.temp10 / 10.0f, 1), x + 4, y + 11);
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(C_ACCENT);
    canvas.drawString(String(d.hum10 / 10) + "%", x + 70, y + 15);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_LINE);
    canvas.drawString(String((now - d.sensT) / 1000) + "s", x + 96, y + 25);
  }
  drawHint("`:back  (custom pvvx/ATC firmware)");
}

void sensorsInput(const Input &in) {
  if (in.back) go(S_MENU);
}
