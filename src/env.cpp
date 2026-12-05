// Датчики середовища на Grove (порт A: G2 SDA, G1 SCL), автовизначення:
//  SHT3x / SHT4x (0x44/0x45)  — температура, вологість   (ENV II/III/IV)
//  BMP280 / BME280 (0x76/0x77) — тиск (+вологість BME)    (ENV II/IV, BPS)
//  QMP6988 (0x70)              — тиск                     (ENV III)
//  SCD40/41 (0x62)             — CO2                       (CO2 Unit)
//  BH1750 (0x23)               — освітленість              (DLight)
#include "app.h"

#define I2C M5.Ex_I2C  // не статичне посилання: M5 ініціалізується в іншому модулі
static const uint32_t F = 100000;

static bool eStarted = false;
static uint32_t lastScan = 0, lastRead = 0, lastLog = 0;
static std::vector<uint8_t> found;

enum ShtKind : uint8_t { SHT_NONE, SHT3X, SHT4X };
static ShtKind sht = SHT_NONE;
static uint8_t shtAddr = 0, bmpAddr = 0, bmpId = 0;
static bool qmp = false, scd = false, bh = false;

static float tC = NAN, rh = NAN, pHpa = NAN, co2 = NAN, lux = NAN, tAlt = NAN;
static uint32_t readings = 0;

// історія для графіка: раз на 10 с, ~37 хв
static const int HN = 224;
static float (*hist)[HN] = nullptr;  // 3.5 КБ, виділяється при першому відкритті екрана
static int hPos = 0, hN = 0;
static uint8_t gSel = 0;  // 0 темп, 1 волога, 2 тиск, 3 CO2

static bool wr(uint8_t a, const uint8_t *d, size_t n) {
  if (!I2C.start(a, false, F)) { I2C.stop(); return false; }
  bool ok = I2C.write(d, n);
  I2C.stop();
  return ok;
}
static bool wr16(uint8_t a, uint16_t cmd) {
  uint8_t b[2] = {(uint8_t)(cmd >> 8), (uint8_t)cmd};
  return wr(a, b, 2);
}
static bool rd(uint8_t a, uint8_t *d, size_t n) {
  if (!I2C.start(a, true, F)) { I2C.stop(); return false; }
  bool ok = I2C.read(d, n, true);
  I2C.stop();
  return ok;
}
static uint8_t crc8(const uint8_t *d, int n) {  // Sensirion
  uint8_t c = 0xFF;
  for (int i = 0; i < n; i++) {
    c ^= d[i];
    for (int b = 0; b < 8; b++) c = c & 0x80 ? (c << 1) ^ 0x31 : c << 1;
  }
  return c;
}

// ---------- BMP280/BME280 ----------
static uint16_t dT1, dP1;
static int16_t dT2, dT3, dP2, dP3, dP4, dP5, dP6, dP7, dP8, dP9;
static uint8_t dH1, dH3;
static int16_t dH2, dH4, dH5;
static int8_t dH6;
static bool bmpInit(uint8_t a) {
  uint8_t c[26];
  if (!I2C.readRegister(a, 0x88, c, 26, F)) return false;
  auto u = [&](int i) { return (uint16_t)(c[i] | c[i + 1] << 8); };
  dT1 = u(0); dT2 = u(2); dT3 = u(4);
  dP1 = u(6); dP2 = u(8); dP3 = u(10); dP4 = u(12); dP5 = u(14); dP6 = u(16); dP7 = u(18); dP8 = u(20); dP9 = u(22);
  if (bmpId == 0x60) {
    dH1 = c[25];
    uint8_t h[7];
    I2C.readRegister(a, 0xE1, h, 7, F);
    dH2 = h[0] | h[1] << 8;
    dH3 = h[2];
    dH4 = (int16_t)(h[3] << 4 | (h[4] & 0x0F));
    dH5 = (int16_t)(h[5] << 4 | h[4] >> 4);
    dH6 = (int8_t)h[6];
    I2C.writeRegister8(a, 0xF2, 0x01, F);  // вологість x1
  }
  I2C.writeRegister8(a, 0xF5, 0x10, F);  // фільтр x16, standby 0.5 мс
  I2C.writeRegister8(a, 0xF4, 0x57, F);  // T x2, P x16, normal
  return true;
}
static void bmpRead() {
  uint8_t d[8];
  if (!I2C.readRegister(bmpAddr, 0xF7, d, bmpId == 0x60 ? 8 : 6, F)) return;
  int32_t ap = (d[0] << 12) | (d[1] << 4) | (d[2] >> 4), at = (d[3] << 12) | (d[4] << 4) | (d[5] >> 4);
  if (at == 0x80000) return;
  int32_t v1 = ((((at >> 3) - ((int32_t)dT1 << 1))) * dT2) >> 11;
  int32_t v2 = (((((at >> 4) - (int32_t)dT1) * ((at >> 4) - (int32_t)dT1)) >> 12) * dT3) >> 14;
  int32_t tf = v1 + v2;
  float t = ((tf * 5 + 128) >> 8) / 100.0f;
  int64_t p1 = (int64_t)tf - 128000, p2 = p1 * p1 * dP6;
  p2 += (p1 * dP5) << 17;
  p2 += (int64_t)dP4 << 35;
  p1 = ((p1 * p1 * dP3) >> 8) + ((p1 * dP2) << 12);
  p1 = ((((int64_t)1) << 47) + p1) * dP1 >> 33;
  if (p1 != 0) {
    int64_t p = 1048576 - ap;
    p = (((p << 31) - p2) * 3125) / p1;
    int64_t q1 = ((int64_t)dP9 * (p >> 13) * (p >> 13)) >> 25, q2 = ((int64_t)dP8 * p) >> 19;
    p = ((p + q1 + q2) >> 8) + ((int64_t)dP7 << 4);
    pHpa = p / 25600.0f;
  }
  if (isnan(tC) || !sht) tAlt = t;
  if (!sht) tC = t;
  if (bmpId == 0x60 && !sht) {
    int32_t ah = (d[6] << 8) | d[7];
    int32_t x = tf - 76800;
    x = (((((ah << 14) - (((int32_t)dH4) << 20) - (((int32_t)dH5) * x)) + 16384) >> 15) *
         (((((((x * ((int32_t)dH6)) >> 10) * (((x * ((int32_t)dH3)) >> 11) + 32768)) >> 10) + 2097152) * ((int32_t)dH2) + 8192) >> 14));
    x = x - (((((x >> 15) * (x >> 15)) >> 7) * ((int32_t)dH1)) >> 4);
    x = constrain(x, 0, 419430400);
    rh = (x >> 12) / 1024.0f;
  }
}

// ---------- QMP6988 ----------
static double qa0, qa1, qa2, qb00, qbt1, qbt2, qbp1, qb11, qbp2, qb12, qb21, qbp3;
static bool qmpInit() {
  uint8_t b[25];
  for (int i = 0; i < 25; i++)
    if (!I2C.readRegister(0x70, 0xA0 + i, &b[i], 1, F)) return false;
  auto s16 = [&](int i) { return (int16_t)(b[i] << 8 | b[i + 1]); };
  int32_t a0 = (int32_t)((uint32_t)b[18] << 24 | (uint32_t)b[19] << 16 | (uint32_t)(b[24] & 0x0F) << 12) >> 12;
  int32_t b00 = (int32_t)((uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)(b[24] & 0xF0) << 8) >> 12;
  qa0 = a0 / 16.0;
  qb00 = b00 / 16.0;
  qa1 = -6.30E-03 + 4.30E-04 * s16(20) / 32767.0;
  qa2 = -1.9E-11 + 1.2E-10 * s16(22) / 32767.0;
  qbt1 = 1.00E-01 + 9.10E-02 * s16(2) / 32767.0;
  qbt2 = 1.20E-08 + 1.20E-06 * s16(4) / 32767.0;
  qbp1 = 3.30E-02 + 1.90E-02 * s16(6) / 32767.0;
  qb11 = 2.10E-07 + 1.40E-07 * s16(8) / 32767.0;
  qbp2 = -6.30E-10 + 3.50E-10 * s16(10) / 32767.0;
  qb12 = 2.90E-13 + 7.60E-13 * s16(12) / 32767.0;
  qb21 = 2.10E-15 + 1.20E-14 * s16(14) / 32767.0;
  qbp3 = 1.30E-16 + 7.90E-17 * s16(16) / 32767.0;
  I2C.writeRegister8(0x70, 0xF1, 0x03, F);  // IIR x4
  return true;
}
static void qmpRead() {
  uint8_t d[6];
  if (!I2C.readRegister(0x70, 0xF7, d, 6, F)) return;
  double dp = (double)((int32_t)(d[0] << 16 | d[1] << 8 | d[2]) - 8388608);
  double dt = (double)((int32_t)(d[3] << 16 | d[4] << 8 | d[5]) - 8388608);
  double tr = qa0 + qa1 * dt + qa2 * dt * dt;
  double pr = qb00 + qbt1 * tr + qbp1 * dp + qb11 * tr * dp + qbt2 * tr * tr + qbp2 * dp * dp + qb12 * dp * tr * tr +
              qb21 * dp * dp * tr + qbp3 * dp * dp * dp;
  if (pr > 30000 && pr < 120000) pHpa = pr / 100.0;
  tAlt = tr / 256.0;
  if (!sht) tC = tAlt;
  // наступне вимірювання (forced): T x1, P x4
  I2C.writeRegister8(0x70, 0xF4, 0x2D, F);
}

// ---------- SHT ----------
static void shtRead() {
  uint8_t d[6];
  if (sht == SHT4X) {
    uint8_t c = 0xFD;  // висока точність
    if (!wr(shtAddr, &c, 1)) return;
    delay(10);
  } else {
    if (!wr16(shtAddr, 0x2400)) return;  // одноразово, висока точність
    delay(16);
  }
  if (!rd(shtAddr, d, 6) || crc8(d, 2) != d[2] || crc8(d + 3, 2) != d[5]) return;
  uint16_t rt = d[0] << 8 | d[1], rr = d[3] << 8 | d[4];
  tC = -45 + 175.0f * rt / 65535;
  rh = sht == SHT4X ? -6 + 125.0f * rr / 65535 : 100.0f * rr / 65535;
  rh = constrain(rh, 0.0f, 100.0f);
}

// ---------- SCD4x ----------
static void scdRead() {
  uint8_t d[9];
  if (!wr16(0x62, 0xE4B8)) return;  // get_data_ready_status
  delay(1);
  if (!rd(0x62, d, 3) || crc8(d, 2) != d[2] || ((d[0] << 8 | d[1]) & 0x07FF) == 0) return;
  if (!wr16(0x62, 0xEC05)) return;  // read_measurement
  delay(1);
  if (!rd(0x62, d, 9)) return;
  for (int i = 0; i < 9; i += 3) if (crc8(d + i, 2) != d[i + 2]) return;
  co2 = d[0] << 8 | d[1];
  if (!sht) {
    tC = -45 + 175.0f * (d[3] << 8 | d[4]) / 65535;
    rh = 100.0f * (d[6] << 8 | d[7]) / 65535;
  }
}

static const char *devName(uint8_t a) {
  switch (a) {
    case 0x23: return "BH1750 light";
    case 0x44: case 0x45: return sht == SHT4X ? "SHT4x T/RH" : "SHT3x T/RH";
    case 0x62: return "SCD4x CO2";
    case 0x70: return qmp ? "QMP6988 pressure" : "?";
    case 0x76: case 0x77: return bmpId == 0x60 ? "BME280 P/T/RH" : bmpId == 0x58 ? "BMP280 P/T" : bmpId == 0x61 ? "BME688" : "?";
    case 0x58: return "SGP30 gas";
    case 0x29: return "VL53L0X / TCS3472";
    case 0x38: return "AHT20 / FT6336";
    case 0x40: return "INA226 / HDC1080";
    case 0x48: return "ADS1115 / TMP";
    case 0x5A: return "MLX90614 IR temp";
    case 0x68: return "RTC / IMU";
    default: return "?";
  }
}

static void envScan() {
  found.clear();
  sht = SHT_NONE;
  shtAddr = bmpAddr = bmpId = 0;
  qmp = scd = bh = false;
  for (uint8_t a = 0x08; a < 0x78; a++)
    if (I2C.scanID(a, F)) found.push_back(a);
  for (uint8_t a : found) {
    if ((a == 0x44 || a == 0x45) && !sht) {
      shtAddr = a;
      uint8_t c = 0x89, d[6];  // SHT4x: серійний номер
      sht = (wr(a, &c, 1) && (delay(2), rd(a, d, 6)) && crc8(d, 2) == d[2]) ? SHT4X : SHT3X;
    }
    if ((a == 0x76 || a == 0x77) && !bmpAddr) {
      uint8_t id = 0;
      if (I2C.readRegister(a, 0xD0, &id, 1, F) && (id == 0x58 || id == 0x60)) {
        bmpId = id;
        if (bmpInit(a)) bmpAddr = a;
      } else bmpId = id;
    }
    if (a == 0x70) {
      uint8_t id = 0;
      if (I2C.readRegister(0x70, 0xD1, &id, 1, F) && id == 0x5C) qmp = qmpInit();
    }
    if (a == 0x62) scd = wr16(0x62, 0x21B1);  // start_periodic_measurement
    if (a == 0x23) {
      uint8_t c = 0x10;  // безперервно, висока точність
      bh = wr(0x23, &c, 1);
    }
  }
  if (found.size()) {
    String s;
    for (uint8_t a : found) s += String(a, HEX) + "=" + devName(a) + " ";
    logEvent(EV_INFO, "ENV", "Grove: %s", s.c_str());
  }
}

static void envRead() {
  if (sht) shtRead();
  if (bmpAddr) bmpRead();
  if (qmp) qmpRead();
  if (scd) scdRead();
  if (bh) {
    uint8_t d[2];
    if (rd(0x23, d, 2)) lux = (d[0] << 8 | d[1]) / 1.2f;
  }
  readings++;
}

void envTick() {
  uint32_t now = millis();
  if (!eStarted) {
    if (scr != S_ENV) return;
    eStarted = true;
    I2C.begin();
    envScan();
    lastScan = now;
  }
  // без датчиків — перевіряти раз на 3 с, чи не під'єднали
  if (found.empty()) {
    if (scr == S_ENV && now - lastScan > 3000) {
      envScan();
      lastScan = now;
#ifdef HW_DIAG
      Serial.printf("  env| scan took %lu ms\n", (unsigned long)(millis() - now));
#endif
    }
    return;
  }
  if (now - lastRead < 2000) return;
  lastRead = now;
  envRead();
  static uint32_t lastHist = 0;
  if (hist && now - lastHist >= 10000) {
    lastHist = now;
    float v[4] = {tC, rh, pHpa, co2};
    for (int k = 0; k < 4; k++) hist[k][hPos] = v[k];
    hPos = (hPos + 1) % HN;
    if (hN < HN) hN++;
  }
  if (now - lastLog >= 60000) {
    lastLog = now;
    char b[96];
    snprintf(b, sizeof(b), "%.2f,%.1f,%.2f,%.0f,%.0f", tC, rh, pHpa, co2, lux);
    String l = isoTime() + "," + b;
    l.replace("nan", "");
    sdQueue("env.csv", l.c_str(), "datetime,temp_c,rh_pct,pressure_hpa,co2_ppm,lux");
  }
}

static float dewPoint(float t, float h) {
  float g = logf(h / 100) + 17.62f * t / (243.12f + t);
  return 243.12f * g / (17.62f - g);
}

void drawEnv() {
  drawHeader("ENVIRONMENT");
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  if (found.empty()) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_WARN);
    canvas.drawString("No sensor on Grove port A", W / 2, 42);
    canvas.setTextColor(C_DIM);
    canvas.drawString("Plug ENV II/III/IV, CO2, DLight, BPS", W / 2, 60);
    canvas.drawString("or any SHT3x/4x, BMP/BME280, SCD4x.", W / 2, 72);
    canvas.drawString("Scanning every 3 s...", W / 2, 90);
    drawHint("`:back");
    return;
  }
  bool any = !isnan(tC) || !isnan(pHpa) || !isnan(co2) || !isnan(lux);
  if (!any) {
    canvas.setTextColor(C_DIM);
    canvas.drawString("Reading...", 4, 20);
  }
  int y = 16;
  if (!isnan(tC)) {
    canvas.setFont(&fonts::FreeSansBold18pt7b);
    canvas.setTextColor(tC > 30 ? C_WARN : tC < 15 ? C_ACCENT : C_TEXT);
    canvas.drawString(String(tC, 1), 4, y);
    int tx = 4 + canvas.textWidth(String(tC, 1)) + 2;
    canvas.setFont(&fonts::Font2);
    canvas.drawString("\xB0" "C", tx, y + 2);
  }
  if (!isnan(rh)) {
    canvas.setFont(&fonts::FreeSansBold18pt7b);
    canvas.setTextColor(rh < 30 || rh > 65 ? C_WARN : C_ACCENT);
    canvas.setTextDatum(top_right);
    canvas.drawString(String((int)roundf(rh)), 206, y);
    canvas.setFont(&fonts::Font2);
    canvas.setTextDatum(top_left);
    canvas.drawString("%RH", 208, y + 2);
  }
  canvas.setFont(&fonts::Font0);
  y = 48;
  canvas.setTextColor(C_TEXT);
  String l2;
  if (!isnan(pHpa)) l2 += String(pHpa, 1) + " hPa  ";
  if (!isnan(tC) && !isnan(rh)) l2 += "dew " + String(dewPoint(tC, rh), 1) + "\xB0  ";
  if (!isnan(lux)) l2 += String((int)lux) + " lx";
  canvas.drawString(l2, 4, y);
  if (!isnan(co2)) {
    uint16_t c = co2 < 800 ? C_GOOD : co2 < 1200 ? C_ACCENT2 : co2 < 2000 ? C_WARN : C_BAD;
    canvas.setTextColor(c);
    canvas.drawString("CO2 " + String((int)co2) + " ppm  " +
                          (co2 < 800 ? "fresh" : co2 < 1200 ? "ok" : co2 < 2000 ? "open a window" : "stuffy!"),
                      4, y + 11);
  }
  // графік
  static const char *GN[] = {"temp", "humidity", "pressure", "CO2"};
  const int gy = 72, gh = 38;
  float mn = 1e9, mx = -1e9;
  int n = 0;
  if (!hist) return;
  for (int i = 0; i < hN; i++) {
    float v = hist[gSel][(hPos - hN + i + HN) % HN];
    if (isnan(v)) continue;
    mn = min(mn, v); mx = max(mx, v); n++;
  }
  canvas.drawRect(2, gy, 236, gh, C_PANEL2);
  canvas.setTextColor(C_DIM);
  if (n > 1) {
    float span = max(mx - mn, gSel == 2 ? 1.0f : gSel == 3 ? 50.0f : 0.5f);
    int px = -1, py = 0;
    for (int i = 0; i < hN; i++) {
      float v = hist[gSel][(hPos - hN + i + HN) % HN];
      if (isnan(v)) { px = -1; continue; }
      int x = 3 + i * 234 / HN, yy = gy + gh - 2 - (int)((v - mn) / span * (gh - 4));
      if (px >= 0) canvas.drawLine(px, py, x, yy, C_ACCENT);
      px = x; py = yy;
    }
    canvas.drawString(String(mx, gSel >= 2 ? 0 : 1), 5, gy + 2);
    canvas.drawString(String(mn, gSel >= 2 ? 0 : 1), 5, gy + gh - 10);
  }
  canvas.setTextDatum(top_right);
  canvas.drawString(String(GN[gSel]) + ", " + String(hN * 10 / 60) + " min", 236, gy + 2);
  canvas.setTextDatum(top_left);
  String sensors;
  for (uint8_t a : found) {
    const char *nm = devName(a);
    if (*nm != '?') sensors += String(nm).substring(0, String(nm).indexOf(' ')) + " ";
  }
  drawHint(("Tab:graph R:rescan  " + sensors).c_str());
}

void envInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.tab) gSel = (gSel + 1) % 4;
  if (key(in, 'r')) { envScan(); toast(String(found.size()) + " I2C device(s)"); }
}

void envEnter() {
  if (hist) return;
  hist = (float (*)[HN])malloc(sizeof(float) * 4 * HN);
  if (!hist) return;
  for (int k = 0; k < 4; k++)
    for (int i = 0; i < HN; i++) hist[k][i] = NAN;
}

String envStatusLine() {
  if (found.empty()) return "";
  String s;
  if (!isnan(tC)) s += String(tC, 1) + "C ";
  if (!isnan(rh)) s += String((int)rh) + "% ";
  if (!isnan(co2)) s += String((int)co2) + "ppm";
  return s;
}

#ifdef HW_DIAG
void envDiag() {
  Serial.printf("  env| started=%d found=%u sht=%d bmp=%02x/%02x qmp=%d scd=%d bh=%d t=%.2f rh=%.1f p=%.2f co2=%.0f lux=%.0f n=%lu\n",
                eStarted, (unsigned)found.size(), sht, bmpAddr, bmpId, qmp, scd, bh, tC, rh, pHpa, co2, lux,
                (unsigned long)readings);
  for (uint8_t a : found) Serial.printf("    i2c 0x%02x %s\n", a, devName(a));
}
#endif
