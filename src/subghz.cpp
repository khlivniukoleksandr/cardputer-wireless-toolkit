// Sub-GHz сканер на SX1262: спектр 863-870 / 433 МГц, водоспад, журнал активності
#include "lora_radio.h"

static const int SB = 118;  // смужок по 2 px
// буфери сканера (~6 КБ) - лише поки відкритий екран: купа потрібна BLE
struct ScanBuf {
  int8_t cur[SB], hold[SB];
  float floorDb[SB];
  uint32_t lastHit[SB];
  uint8_t wfall[SB * 40];
};
static ScanBuf *sbuf = nullptr;
static uint8_t band = 0;  // 0: 863-870, 1: 433.05-434.79
static const float BF0[2] = {863.0f, 433.05f}, BF1[2] = {870.0f, 434.79f};
static int cursor = SB / 2;
static uint32_t sweeps = 0, bursts = 0, sweepMs = 0;
struct Burst { float mhz; int8_t dbm; uint32_t t; };
static Burst blog[5];
static int blogN = 0;

static uint32_t scanDelayUs = 950;
static float binMhz(int i) { return BF0[band] + (BF1[band] - BF0[band]) * (i + 0.5f) / SB; }
static const char *bandLabel(float f) {
  if (f >= 433.05f && f <= 434.79f) return "ISM 433: remotes, weather stations";
  if (f < 865.0f) return "wireless audio / mics";
  if (f < 868.0f) return "RFID, SRD";
  if (f < 868.6f) return "LoRaWAN, sensors, alarms";
  if (f < 868.7f) return "SRD";
  if (f < 869.2f) return "wM-Bus meters, alarms";
  if (f < 869.4f) return "SRD";
  if (f < 869.65f) return "Meshtastic / high power";
  return "SRD, voice";
}
static void scanReset() {
  if (!sbuf) return;
  for (int i = 0; i < SB; i++) { sbuf->cur[i] = sbuf->hold[i] = -128; sbuf->floorDb[i] = 0; sbuf->lastHit[i] = 0; }
  memset(sbuf->wfall, 0, sizeof(sbuf->wfall));
  sweeps = bursts = 0;
  blogN = 0;
}

void subghzEnter() {
  if (!loraOk) return;
  if (!sbuf) sbuf = (ScanBuf *)calloc(1, sizeof(ScanBuf));
  if (!sbuf) { toast("Low memory", C_BAD); return; }
  rmode = RM_SCAN;
  radio->standby();
  radio->setBandwidth(125.0);
  radio->startReceive();  // один раз налаштувати RX (IRQ, параметри пакета)
  radio->setFrequency(band ? 434.0f : 868.0f);  // калібрування образу під діапазон
  scanReset();
}
void subghzLeave() {
  free(sbuf);
  sbuf = nullptr;
  if (!loraOk) return;
  loraMeshConfig();
}

void subghzTick() {
  if (scr != S_SUBGHZ || rmode != RM_SCAN || !sbuf) return;
  static int pos = 0;
  static uint32_t sweepStart = 0;
  uint32_t t0 = millis();
  if (pos == 0) sweepStart = t0;
  int endPos = min(SB, pos + 24);  // ~25 мс за раз, щоб не гальмувати UI
  for (int i = pos; i < endPos; i++) {
    // XOSC-standby: TCXO не вимикається, RX стартує за ~100 мкс
    radio->standby(RADIOLIB_SX126X_STANDBY_XOSC);
    radio->setFrequency(binMhz(i), true);
    radio->rxRaw();
    // RSSI стає дійсним через ~0.8 мс після SetRx (до того 0xFF = -127.5)
    delayMicroseconds(scanDelayUs);
    float r = radio->getRSSI(false);
    int8_t v = (int8_t)constrain((int)r, -127, 0);
    sbuf->cur[i] = v;
    if (v > sbuf->hold[i]) sbuf->hold[i] = v;
    // фон біна: швидко вниз, повільно вгору
    if (sbuf->floorDb[i] == 0) sbuf->floorDb[i] = v;
    else sbuf->floorDb[i] += (v - sbuf->floorDb[i]) * (v < sbuf->floorDb[i] ? 0.3f : 0.01f);
    if (sweeps > 10 && v > sbuf->floorDb[i] + 15 && v > -105 && t0 - sbuf->lastHit[i] > 3000) {
      // сусідні біни - та сама передача
      bool near = false;
      for (int k = max(0, i - 3); k <= min(SB - 1, i + 3); k++) if (k != i && t0 - sbuf->lastHit[k] < 500) near = true;
      sbuf->lastHit[i] = t0;
      if (!near) {
        bursts++;
        blog[blogN % 5] = {binMhz(i), v, t0};
        blogN++;
        char b[64];
        snprintf(b, sizeof(b), "%.3f,%d,%.0f,%s", binMhz(i), v, sbuf->floorDb[i], bandLabel(binMhz(i)));
        sdQueue("subghz.csv", (isoTime() + "," + b).c_str(), "datetime,mhz,rssi_dbm,floor_dbm,band");
      }
    }
  }
  pos = endPos;
  if (pos < SB) return;
  pos = 0;
  memmove(sbuf->wfall + SB, sbuf->wfall, SB * 39);
  for (int i = 0; i < SB; i++) sbuf->wfall[i] = constrain((sbuf->cur[i] - sbuf->floorDb[i]) * 8, 0, 255);
  sweeps++;
  sweepMs = millis() - sweepStart;
}

void drawSubghz() {
  drawHeader(band ? "SUB-GHZ 433" : "SUB-GHZ 868");
  canvas.setFont(&fonts::Font0);
  if (!loraOk || !sbuf) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_BAD);
    canvas.drawString("SX1262 not found", W / 2, 60);
    drawHint("`:back");
    return;
  }
  // спектр: -125..-40 дБм
  const int sy = 16, sh = 44;
  auto yOf = [&](int db) { return sy + sh - constrain((db + 125) * sh / 85, 0, sh); };
  canvas.drawRect(0, sy - 1, W, sh + 2, C_PANEL);
  for (int i = 0; i < SB; i++) {
    int y = yOf(sbuf->cur[i]);
    uint16_t c = sbuf->cur[i] > sbuf->floorDb[i] + 15 ? C_WARN : C_ACCENT;
    canvas.fillRect(2 + i * 2, y, 2, sy + sh - y, c);
    canvas.drawPixel(2 + i * 2, yOf(sbuf->hold[i]), C_ACCENT2);
    canvas.drawPixel(3 + i * 2, yOf(sbuf->hold[i]), C_ACCENT2);
  }
  canvas.drawFastVLine(2 + cursor * 2, sy, sh, C_TEXT);
  // водоспад
  const int wy = sy + sh + 2;
  for (int r = 0; r < 26; r++)
    for (int i = 0; i < SB; i++) {
      uint8_t v = sbuf->wfall[r * SB + i];
      if (v) canvas.fillRect(2 + i * 2, wy + r, 2, 1, lerp565(C_BG, v > 160 ? C_WARN : C_ACCENT, v / 255.0f));
    }
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_TEXT);
  float f = binMhz(cursor);
  canvas.drawString(String(f, 3) + " MHz " + String(sbuf->cur[cursor]) + " dBm (max " + String(sbuf->hold[cursor]) + ")", 2, 96);
  canvas.setTextColor(C_DIM);
  if (blogN && millis() - blog[(blogN - 1) % 5].t < 15000) {
    Burst &b = blog[(blogN - 1) % 5];
    canvas.setTextColor(C_WARN);
    canvas.drawString("burst " + String(b.mhz, 3) + " " + String(b.dbm) + "dBm  " + fit(bandLabel(b.mhz), 90), 2, 106);
  } else canvas.drawString(fit(bandLabel(f), 150) + "  bursts " + String(bursts), 2, 106);
  drawHint("</>:cursor B:band R:reset  log: subghz.csv");
}

void subghzInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.left) cursor = max(0, cursor - (in.fn ? 10 : 1));
  if (in.right) cursor = min(SB - 1, cursor + (in.fn ? 10 : 1));
  if (key(in, 'b')) { band ^= 1; subghzEnter(); }
  if (key(in, 'r')) scanReset();
}

#ifdef HW_DIAG
void subghzDiag() {
  if (!sbuf) return;
  int mx = 0;
  for (int i = 0; i < SB; i++) if (sbuf->cur[i] > sbuf->cur[mx]) mx = i;
  float fl = 0;
  for (int i = 0; i < SB; i++) fl += sbuf->floorDb[i];
  Serial.printf("  scan| n=%lu sweep=%lums floor=%.1f max=%.3f/%d bursts=%lu\n", (unsigned long)sweeps, (unsigned long)sweepMs,
                fl / SB, binMhz(mx), sbuf->cur[mx], (unsigned long)bursts);
}
#endif
