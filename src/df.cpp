// Пеленгатор: гіроскоп (BMI270) дає курс, RSSI цілі збирається по секторах 10°.
// Тіло людини екранує сигнал ззаду, тому найсильніший сектор = напрямок на пристрій.
#include "app.h"
#include <WiFiUdp.h>

// лог пеленгатора: Serial + UDP-broadcast на порт 5005 (щоб можна було працювати без кабелю)
static WiFiUDP dfUdp;
static void dfLog(const char *fmt, ...) {
  char b[400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  Serial.print(b);
#ifdef DF_UDP_LOG  // для налаштування: -DDF_UDP_LOG
  if (wifiConnected()) {
    dfUdp.beginPacket(IPAddress(255, 255, 255, 255), 5005);
    dfUdp.write((const uint8_t *)b, strlen(b));
    dfUdp.endPacket();
  }
#endif
}

volatile float heading = 0;  // градуси за годинниковою стрілкою, 0 = курс на старті
bool imuOk = false;
static float bias[3] = {0, 0, 0}, grav[3] = {0, 0, 1};
static uint32_t lastUs = 0;
static bool calibrating = false;
static uint32_t calStart = 0;
static float calSum[3], calSq[3];
static int calN = 0;
static float stillT = 0;
static float lastRate = 0;

void imuInit() {
  imuOk = M5.Imu.isEnabled();
  Serial.printf("IMU: %s (type %d)\n", imuOk ? "ok" : "not found", (int)M5.Imu.getType());
}

static void calibBegin() {
  calibrating = true;
  calStart = millis();
  calN = 0;
  for (int i = 0; i < 3; i++) calSum[i] = calSq[i] = 0;
}

void imuTick() {
  if (!imuOk) return;
  uint32_t us = micros();
  if (us - lastUs < 2500) return;
  M5.Imu.update();
  auto d = M5.Imu.getImuData();
  float dt = lastUs ? (us - lastUs) / 1e6f : 0;
  lastUs = us;
  if (dt > 0.1f) dt = 0.1f;
  float a[3] = {d.accel.x, d.accel.y, d.accel.z};
  float g[3] = {d.gyro.x, d.gyro.y, d.gyro.z};
  for (int i = 0; i < 3; i++) grav[i] += (a[i] - grav[i]) * 0.06f;
  if (calibrating) {
    for (int i = 0; i < 3; i++) { calSum[i] += g[i]; calSq[i] += g[i] * g[i]; }
    calN++;
    if (millis() - calStart > 2500 && calN > 40) {
      // рухали під час калібрування → почати знову
      bool moving = false;
      for (int i = 0; i < 3; i++) {
        float m = calSum[i] / calN, var = calSq[i] / calN - m * m;
        if (var > 4.0f || fabsf(m) > 6.0f) moving = true;
      }
      if (moving) { calibBegin(); return; }
      for (int i = 0; i < 3; i++) bias[i] = calSum[i] / calN;
      calibrating = false;
      dfLog("  df| gyro bias %.2f %.2f %.2f, gravity %.2f %.2f %.2f\n", bias[0], bias[1], bias[2], grav[0],
                    grav[1], grav[2]);
    }
    return;
  }
  float w[3] = {g[0] - bias[0], g[1] - bias[1], g[2] - bias[2]};
  float wm = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
  float am = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
  // нерухомо → повільно підлаштовувати дрейф
  if (wm < 2.0f && fabsf(am - 1.0f) < 0.05f) {
    stillT += dt;
    if (stillT > 0.5f) for (int i = 0; i < 3; i++) bias[i] += (g[i] - bias[i]) * 0.03f;
  } else stillT = 0;
  float gn = sqrtf(grav[0] * grav[0] + grav[1] * grav[1] + grav[2] * grav[2]);
  if (gn < 0.3f) return;
  // швидкість повороту навколо вертикалі (не залежить від того, як тримати пристрій)
  float rate = (w[0] * grav[0] + w[1] * grav[1] + w[2] * grav[2]) / gn;
  if (fabsf(rate) < 0.4f) rate = 0;
  lastRate = rate;
  float h = heading - (cfg.dfInvert ? -1.0f : 1.0f) * rate * dt;
  while (h < 0) h += 360;
  while (h >= 360) h -= 360;
  heading = h;
}

// ------------------------- сектори -------------------------
static const int NB = 36;
static float binV[NB];
static uint16_t binN[NB];
static uint32_t binT[NB];
static portMUX_TYPE dfMux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool dfOn = false;
static volatile float liveFast = NAN;   // швидкий живий RSSI для "ON TARGET" (без затримки Калмана)
static volatile uint32_t liveT = 0;
static Screen dfBack = S_MENU;
static uint32_t dfStart = 0;

static void dfClear() {
  portENTER_CRITICAL(&dfMux);
  memset(binN, 0, sizeof(binN));
  memset(binT, 0, sizeof(binT));
  liveFast = NAN;
  portEXIT_CRITICAL(&dfMux);
}

static volatile int32_t rawSum = 0, rawN = 0;
void dfPush(int8_t r) {
  if (!dfOn) return;
  portENTER_CRITICAL(&dfMux);
  rawSum += r; rawN++;
  portEXIT_CRITICAL(&dfMux);
  if (calibrating) return;
  int b = ((int)(heading / 10.0f)) % NB;
  uint32_t now = millis();
  portENTER_CRITICAL(&dfMux);
  if (binN[b] == 0 || now - binT[b] > 45000) { binV[b] = r; binN[b] = 1; }
  else {
    // новий прохід через сектор (>3 с) — старі дані важать як 8 пакетів, щоб оберти усереднювались
    if (now - binT[b] > 3000 && binN[b] > 8) binN[b] = 8;
    if (binN[b] < 60000) binN[b]++;
    binV[b] += (r - binV[b]) * max(1.0f / binN[b], 0.06f);  // середнє, а не 3 останні пакети
  }
  liveFast = isnan(liveFast) ? r : liveFast + (r - liveFast) * 0.15f;
  liveT = now;
  binT[b] = now;
  portEXIT_CRITICAL(&dfMux);
}

void openDF(Screen back) {
  if (targetType == T_NONE) { toast("Pick a device first", C_BAD); return; }
  if (targetType == T_WIFI && !wifiConnected()) { toast("WiFi not connected", C_BAD); return; }
  dfBack = back;
  go(S_DF);
}
void dfEnter() {
  dfClear();
  heading = 0;
  lastUs = 0;
  calibBegin();
  dfStart = millis();
  dfOn = true;
  dfLog("  df| START target=%s mac=%s type=%d\n", targetName, macStr(targetMac).c_str(), (int)targetType);
}
void dfLeave() { dfOn = false; }

struct DfResult { int covered; float best, bestV, worstV, contrast; bool ok; float sm[NB]; bool has[NB]; };

static void dfAnalyze(DfResult &R) {
  float v[NB];
  uint16_t n[NB];
  uint32_t t[NB];
  portENTER_CRITICAL(&dfMux);
  memcpy(v, binV, sizeof(v));
  memcpy(n, binN, sizeof(n));
  memcpy(t, binT, sizeof(t));
  portEXIT_CRITICAL(&dfMux);
  uint32_t now = millis();
  R.covered = 0;
  for (int i = 0; i < NB; i++) {
    R.has[i] = n[i] >= 2 && now - t[i] < 45000;
    if (R.has[i]) R.covered++;
  }
  const float wts[5] = {1, 2, 3, 2, 1};
  R.bestV = -200;
  R.worstV = 0;
  int bi = -1;
  for (int i = 0; i < NB; i++) {
    float s = 0, ws = 0;
    for (int k = -2; k <= 2; k++) {
      int j = (i + k + NB) % NB;
      if (R.has[j]) { s += v[j] * wts[k + 2]; ws += wts[k + 2]; }
    }
    R.sm[i] = ws >= 3 ? s / ws : NAN;
    if (!isnan(R.sm[i])) {
      if (R.sm[i] > R.bestV) { R.bestV = R.sm[i]; bi = i; }
      if (R.sm[i] < R.worstV) R.worstV = R.sm[i];
    }
  }
  R.ok = bi >= 0 && R.covered >= NB * 6 / 10;
  R.contrast = bi >= 0 ? R.bestV - R.worstV : 0;
  R.best = 0;
  if (bi >= 0) {
    // зважений центр усіх сильних секторів (до 6 дБ від максимуму) — стійкіше до відбиттів
    float sx = 0, sy = 0;
    for (int i = 0; i < NB; i++) {
      if (isnan(R.sm[i]) || R.sm[i] < R.bestV - 4) continue;
      float w = R.sm[i] - (R.bestV - 4) + 0.05f;
      float a = (i * 10.0f + 5.0f) * PI / 180.0f;
      sx += w * cosf(a);
      sy += w * sinf(a);
    }
    R.best = sx || sy ? fmodf(atan2f(sy, sx) * 180.0f / PI + 360.0f, 360.0f) : bi * 10.0f + 5.0f;
  }
}

static float wrap180(float a) {
  while (a > 180) a -= 360;
  while (a < -180) a += 360;
  return a;
}

// ------------------------- екран -------------------------
void drawDF() {
  drawHeader(targetType == T_BLE ? "DIRECTION (BLE)" : "DIRECTION (WiFi)");
  canvas.setFont(&fonts::Font0);
  if (!imuOk) {
    drawEmpty("No gyroscope (IMU) found", false);
    drawHint("`:back");
    return;
  }
  DfResult R;
  dfAnalyze(R);
  float hd = heading;
  const int cx = 60, cy = 73, Rr = 50, R0 = 9;
  // кільця
  canvas.fillCircle(cx, cy, Rr + 2, C_PANEL);
  canvas.drawCircle(cx, cy, Rr + 2, C_LINE);
  canvas.drawCircle(cx, cy, (Rr + R0) / 2, C_PANEL2);
  float lo = R.ok || R.covered ? R.worstV : -95, hi = R.bestV > -150 ? R.bestV : -40;
  if (hi - lo < 6) lo = hi - 6;
  for (int i = 0; i < NB; i++) {
    float a0 = i * 10.0f - hd - 90.0f;  // 0° екрана = вгору = куди дивишся
    if (isnan(R.sm[i])) {
      canvas.fillArc(cx, cy, Rr - 2, Rr, a0 + 1, a0 + 9, C_PANEL2);
      continue;
    }
    float k = constrain((R.sm[i] - lo) / (hi - lo), 0.0f, 1.0f);
    int r1 = R0 + 3 + (int)((Rr - R0 - 3) * k);
    canvas.fillArc(cx, cy, R0, r1, a0 + 0.5f, a0 + 9.5f, rssiColor(-95 + 60 * k));
  }
  // маркер "вперед"
  canvas.fillTriangle(cx, cy - Rr - 4, cx - 4, cy - Rr + 3, cx + 4, cy - Rr + 3, C_TEXT);
  canvas.fillCircle(cx, cy, R0 - 1, C_BG);
  // стрілка на найкращий напрямок
  float rel = wrap180(R.best - hd);
  if (R.ok) {
    float ar = (rel - 90.0f) * PI / 180.0f;
    int tx = cx + cosf(ar) * (Rr - 4), ty = cy + sinf(ar) * (Rr - 4);
    canvas.drawWideLine(cx, cy, tx, ty, 2, C_TEXT);
    float pa = ar + PI / 2;
    int bx = cx + cosf(ar) * (Rr - 14), by = cy + sinf(ar) * (Rr - 14);
    canvas.fillTriangle(tx, ty, bx + cosf(pa) * 6, by + sinf(pa) * 6, bx - cosf(pa) * 6, by - sinf(pa) * 6, C_TEXT);
  }
  canvas.fillCircle(cx, cy, 3, C_ACCENT2);

  extern float trackerRssi();
  float liveR = (millis() - liveT < 1500) ? (float)liveFast : NAN;
  bool onTarget = R.ok && !calibrating && !isnan(liveR) && R.contrast >= 4 && liveR >= R.bestV - 2.5f;
  if (onTarget) {
    canvas.drawCircle(cx, cy, Rr + 3, C_GOOD);
    canvas.drawCircle(cx, cy, Rr + 4, C_GOOD);
  }
  // права панель
  const int px = 122;
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_ACCENT2);
  canvas.drawString(fit(targetName, W - px - 2), px, 16);
  if (calibrating) {
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextColor(C_WARN);
    canvas.drawString("HOLD STILL", px, 34);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_DIM);
    canvas.drawString("calibrating gyro...", px, 56);
    drawSpinner(px + 105, 62, 6, C_WARN);
  } else if (!R.ok) {
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextColor(C_TEXT);
    canvas.drawString("TURN 360", px, 30);
    canvas.drawCircle(px + 86, 32, 2, C_TEXT);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_DIM);
    canvas.drawString("slowly, whole body,", px, 50);
    canvas.drawString("device in front of you", px, 60);
    int pct = R.covered * 100 / NB;
    canvas.drawRoundRect(px, 72, 112, 8, 3, C_LINE);
    canvas.fillRoundRect(px + 1, 73, 110 * pct / 100, 6, 2, C_ACCENT);
  } else {
    bool ahead = fabsf(rel) < 15 || onTarget;
    canvas.setFont(&fonts::FreeSansBold9pt7b);
    canvas.setTextColor(ahead ? C_GOOD : C_TEXT);
    if (onTarget) canvas.drawString("ON TARGET!", px, 30);
    else if (ahead) canvas.drawString("AHEAD - GO!", px, 30);
    else {
      canvas.drawString(rel < 0 ? "TURN LEFT" : "TURN RIGHT", px, 30);
    }
    canvas.setFont(&fonts::Font4);
    canvas.setTextColor(ahead ? C_GOOD : C_ACCENT);
    String deg = onTarget ? String("0") : String((int)fabsf(rel));
    canvas.drawString(deg, px, 48);
    int dw = canvas.textWidth(deg);
    canvas.drawCircle(px + dw + 4, 51, 2, ahead ? C_GOOD : C_ACCENT);
    // упевненість
    canvas.setFont(&fonts::Font0);
    const char *conf = R.contrast >= 8 ? "strong" : R.contrast >= 4 ? "medium" : "weak";
    uint16_t cc = R.contrast >= 8 ? C_GOOD : R.contrast >= 4 ? C_WARN : C_BAD;
    canvas.setTextColor(C_DIM);
    canvas.drawString("confidence", px + 44, 50);
    canvas.setTextColor(cc);
    canvas.drawString(String(conf) + " " + String((int)R.contrast) + "dB", px + 44, 60);
  }
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  float now = liveR;
  String l1 = "now " + (isnan(now) ? String("--") : String((int)lroundf(now))) + "  best " +
              (R.bestV > -150 ? String((int)lroundf(R.bestV)) : String("--"));
  canvas.drawString(l1, px, 86);
  canvas.drawString("hdg " + String((int)hd) + "  sect " + String(R.covered) + "/36", px, 97);
  if (R.ok && R.contrast < 4) {
    canvas.setTextColor(C_WARN);
    canvas.drawString("very close / reflections", px, 108);
  }
  drawHint("Enter:new sweep I:invert T:tracker `:back");
  static uint32_t lastLog = 0;
  if (millis() - lastLog >= 250) {
    lastLog = millis();
    portENTER_CRITICAL(&dfMux);
    int32_t s = rawSum, n = rawN;
    rawSum = 0; rawN = 0;
    portEXIT_CRITICAL(&dfMux);
    dfLog("dfl %lu %.1f %.1f %.1f %d %d\n", (unsigned long)millis(), hd, lastRate, n ? (float)s / n : NAN, (int)n, (int)calibrating);
  }
  static bool dumped = false;
  if (R.ok && !dumped) {
    dumped = true;
    char bb[400];
    int o = snprintf(bb, sizeof(bb), "dfbins best=%.0f", R.best);
    for (int i = 0; i < NB; i++) o += snprintf(bb + o, sizeof(bb) - o, " %.1f", R.sm[i]);
    dfLog("%s\n", bb);
  }
  if (!R.ok) dumped = false;
  static uint32_t lastDbg = 0;
  if (millis() - lastDbg > 2000) {
    lastDbg = millis();
    dfLog("  df| hdg=%.1f rate=%.2f cal=%d covered=%d ok=%d best=%.0f rel=%.0f contrast=%.1f rssi=%.1f grav=%.2f,%.2f,%.2f\n",
                  hd, lastRate, (int)calibrating, R.covered, (int)R.ok, R.best, rel, R.contrast, now, grav[0], grav[1], grav[2]);
  }

  // звук: "захоплення" напрямку
  static uint32_t lastBeep = 0;
  if (cfg.sound && R.ok && !calibrating && (onTarget || fabsf(rel) < 15) && millis() - lastBeep > (onTarget ? 200u : 450u)) {
    lastBeep = millis();
    M5Cardputer.Speaker.tone(onTarget ? 2600 : 1800, 25);
  }
}

void dfInput(const Input &in) {
  if (in.back) { go(dfBack == S_DF ? S_MENU : dfBack); return; }
  if (in.enter) { dfClear(); calibBegin(); toast("New sweep: hold still, then turn"); }
  if (key(in, 'i')) {
    cfg.dfInvert = !cfg.dfInvert;
    saveSettings();
    dfClear();
    toast(cfg.dfInvert ? "Rotation inverted" : "Rotation normal");
  }
  if (key(in, 't')) openTracker();
  if (key(in, 'm')) { cfg.sound = !cfg.sound; saveSettings(); toast(cfg.sound ? "Sound ON" : "Sound OFF"); }
}

float dfHeading() { return heading; }
float dfRate() { return lastRate; }
