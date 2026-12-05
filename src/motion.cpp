// РУХ: акселерометр/гіроскоп BMI270.
//  LEVEL     — будівельний рівень (бульбашка на столі, кут нахилу на ребрі)
//  VIBRATION — рівень вібрації (mg RMS), пік, основна частота (FFT, 400 Гц)
//  GUARD     — сторож: якщо Cardputer зрушать — сирена, запис у журнал; зняти PIN-кодом
#include "app.h"

static uint8_t mMode = 0;
static float ax = 0, ay = 0, az = 1;  // згладжена гравітація (g)
static float zeroP = 0, zeroR = 0;
static uint32_t lastImu = 0;
static uint8_t bmiAddr = 0;

static void accRate(bool fast) {
  // ACC_CONF (0x40): 0xA8 = 100 Гц (типово), 0xAA = 400 Гц
  if (!bmiAddr) {
    for (uint8_t a : {0x68, 0x69})
      if (M5.In_I2C.readRegister8(a, 0x00, 400000) == 0x24) { bmiAddr = a; break; }
  }
  if (bmiAddr) M5.In_I2C.writeRegister8(bmiAddr, 0x40, fast ? 0xAA : 0xA8, 400000);
}

// ---------------- вібрація ----------------
static const int VN = 128;
static float vRms = 0, vPeak = 0, vHz = 0, vMax = 0, vRate = 0;
static float vHist[118];
static int vHistPos = 0;
static uint32_t lastCap = 0;

static void captureVibration() {
  float *mag = (float *)malloc(sizeof(float) * VN * 3);
  if (!mag) return;
  float *re = mag + VN, *im = mag + 2 * VN;
  struct AutoFree { float *p; ~AutoFree() { free(p); } } fr{mag};
  int n = 0;
  uint32_t t0 = micros();
  float prev[3] = {NAN, NAN, NAN};
  while (n < VN && micros() - t0 < 600000) {
    if (!M5.Imu.update()) { delayMicroseconds(200); continue; }
    auto d = M5.Imu.getImuData();
    if (d.accel.x == prev[0] && d.accel.y == prev[1] && d.accel.z == prev[2]) continue;
    prev[0] = d.accel.x; prev[1] = d.accel.y; prev[2] = d.accel.z;
    mag[n++] = sqrtf(d.accel.x * d.accel.x + d.accel.y * d.accel.y + d.accel.z * d.accel.z);
  }
  if (n < 32) return;
  float dur = (micros() - t0) / 1e6f;
  vRate = n / dur;
  float mean = 0;
  for (int i = 0; i < n; i++) mean += mag[i];
  mean /= n;
  float s = 0, pk = 0;
  for (int i = 0; i < n; i++) {
    float v = (mag[i] - mean) * 1000;  // mg
    s += v * v;
    pk = max(pk, fabsf(v));
  }
  vRms = sqrtf(s / n);
  vPeak = pk;
  vMax = max(vMax, vRms);
  // основна частота
  int m = 1;
  while (m * 2 <= n) m *= 2;
  for (int i = 0; i < m; i++) {
    float w = 0.5f - 0.5f * cosf(2 * PI * i / (m - 1));
    re[i] = (mag[i] - mean) * w;
    im[i] = 0;
  }
  fftRun(re, im, m);
  float best = 0;
  int bb = 0;
  for (int b = 2; b < m / 2; b++) {
    float p = re[b] * re[b] + im[b] * im[b];
    if (p > best) { best = p; bb = b; }
  }
  vHz = vRms > 3 ? bb * vRate / m : 0;
  vHist[vHistPos] = vRms;
  vHistPos = (vHistPos + 1) % 118;
}

// ---------------- сторож ----------------
enum GState : uint8_t { G_IDLE, G_PIN, G_ARMING, G_ARMED, G_ALARM };
static GState gs = G_IDLE;
static String pin, pinIn;
static uint32_t gT = 0, lastSiren = 0;
static float gBase[3];
static float gyroBase[3];
static int gHits = 0;
static uint32_t gTriggers = 0;
static float gLevel = 0;  // поточне відхилення для індикатора

bool motionGuardActive() { return gs == G_ARMED || gs == G_ALARM || gs == G_ARMING; }

static void guardTickImu(const m5::IMU_Class::imu_data_t &d) {
  uint32_t now = millis();
  if (gs == G_ARMING && now - gT > 10000) {
    gs = G_ARMED;
    gBase[0] = d.accel.x; gBase[1] = d.accel.y; gBase[2] = d.accel.z;
    gyroBase[0] = d.gyro.x; gyroBase[1] = d.gyro.y; gyroBase[2] = d.gyro.z;
    gHits = 0;
    logEvent(EV_INFO, "MOVE", "Motion guard armed");
    beep(2200, 120);
    return;
  }
  if (gs != G_ARMED) return;
  float da = fabsf(d.accel.x - gBase[0]) + fabsf(d.accel.y - gBase[1]) + fabsf(d.accel.z - gBase[2]);
  float dg = fabsf(d.gyro.x - gyroBase[0]) + fabsf(d.gyro.y - gyroBase[1]) + fabsf(d.gyro.z - gyroBase[2]);
  gLevel = max(da / 0.06f, dg / 12.0f);
  if (gLevel > 1) gHits++;
  else gHits = max(0, gHits - 1);
  // повільне підлаштування під дрейф
  for (int i = 0; i < 3; i++) gBase[i] += ((&d.accel.x)[i] - gBase[i]) * 0.002f;
  if (gHits >= 3) {
    gs = G_ALARM;
    gT = now;
    gTriggers++;
    logEvent(EV_ALERT, "MOVE", "Cardputer was moved! (accel %.2fg, gyro %.0f dps)", da, dg);
    sdAppend("motion.csv", isoTime() + ",ALARM," + String(da, 3) + "," + String(dg, 1), "datetime,event,accel_g,gyro_dps");
    nowBroadcastAlert("Motion guard: device moved!");
  }
}

void motionEnter() {
  vMax = 0;
  for (auto &v : vHist) v = 0;
  accRate(mMode == 1);
}
void motionLeave() {
  accRate(false);
  if (gs != G_ALARM) gs = G_IDLE;
}

void motionTick() {
  if (scr != S_MOTION) return;
  uint32_t now = millis();
  if (gs == G_ALARM) {
    // сирена незалежно від налаштування звуку
    if (now - lastSiren > 400) {
      lastSiren = now;
      M5Cardputer.Speaker.tone((now / 400) % 2 ? 3200 : 2200, 380);
    }
  }
  if (mMode == 1 && gs == G_IDLE) {
    if (now - lastCap > 350) {
      captureVibration();
      lastCap = millis();
    }
    return;
  }
  if (now - lastImu < 10) return;
  lastImu = now;
  M5.Imu.update();
  auto d = M5.Imu.getImuData();
  ax += (d.accel.x - ax) * 0.15f;
  ay += (d.accel.y - ay) * 0.15f;
  az += (d.accel.z - az) * 0.15f;
  guardTickImu(d);
}

// ---------------- малювання ----------------
static void drawLevel() {
  // pitch/roll відносно екрана: X — праворуч, Y — від користувача
  float pitch = atan2f(ay, sqrtf(ax * ax + az * az)) * 180 / PI - zeroP;
  float roll = atan2f(-ax, sqrtf(ay * ay + az * az)) * 180 / PI - zeroR;
  bool flat = fabsf(az) > 0.6f;
  canvas.setFont(&fonts::Font0);
  if (flat) {
    const int cx = 60, cy = 70, R = 46;
    canvas.drawCircle(cx, cy, R, C_LINE);
    canvas.drawCircle(cx, cy, R / 3, C_LINE);
    canvas.drawFastHLine(cx - R, cy, 2 * R, C_PANEL2);
    canvas.drawFastVLine(cx, cy - R, 2 * R, C_PANEL2);
    float k = R / 15.0f;  // 15° = край
    int bx = cx + constrain(roll * -k, -R + 6, R - 6), by = cy + constrain(pitch * k, -R + 6, R - 6);
    bool ok = fabsf(pitch) < 0.5f && fabsf(roll) < 0.5f;
    canvas.fillCircle(bx, by, 7, ok ? C_GOOD : C_ACCENT2);
    canvas.drawCircle(bx, by, 7, C_TEXT);
    canvas.setTextDatum(middle_left);
    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(ok ? C_GOOD : C_TEXT);
    canvas.drawString(String(fabsf(roll), 1) + "\xB0", 124, 44);
    canvas.drawString(String(fabsf(pitch), 1) + "\xB0", 124, 84);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_DIM);
    canvas.drawString(roll > 0.05f ? "left side low" : roll < -0.05f ? "right side low" : "left-right", 124, 62);
    canvas.drawString(pitch > 0.05f ? "far side low" : pitch < -0.05f ? "near side low" : "front-back", 124, 102);
    if (ok) {
      canvas.setTextColor(C_GOOD);
      canvas.drawString("LEVEL", 200, 24);
    }
  } else {
    // на ребрі: кут довгої сторони
    float ang = atan2f(ax, -ay) * 180 / PI;  // 0 = стоїть рівно на нижньому ребрі
    canvas.setTextDatum(middle_center);
    const int cx = W / 2, cy = 72;
    float a = ang * PI / 180;
    int dx = cosf(a) * 90, dy = sinf(a) * 90;
    canvas.drawFastHLine(cx - 100, cy, 200, C_PANEL2);
    bool ok = fabsf(ang) < 0.5f;
    canvas.drawWideLine(cx - dx, cy - dy, cx + dx, cy + dy, 3, ok ? C_GOOD : C_ACCENT2);
    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(ok ? C_GOOD : C_TEXT);
    canvas.drawString(String(fabsf(ang), 1) + "\xB0", cx, 100);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_DIM);
    canvas.drawString("standing on edge", cx, 24);
  }
  drawHint("Tab:mode  Z:zero here  X:clear zero");
}

static void drawVibration() {
  canvas.setFont(&fonts::FreeSansBold18pt7b);
  canvas.setTextDatum(middle_left);
  uint16_t col = vRms > 150 ? C_BAD : vRms > 40 ? C_WARN : vRms > 8 ? C_ACCENT2 : C_GOOD;
  canvas.setTextColor(col);
  canvas.drawString(String((int)vRms), 6, 34);
  canvas.setFont(&fonts::Font2);
  canvas.setTextColor(C_DIM);
  canvas.drawString("mg", 6 + canvas.textWidth("0000") + 26, 40);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_TEXT);
  canvas.drawString("peak " + String((int)vPeak) + " mg", 130, 20);
  canvas.drawString("max  " + String((int)vMax) + " mg", 130, 31);
  canvas.drawString(vHz > 0 ? "freq " + String(vHz, 1) + " Hz" : String("freq -"), 130, 42);
  const char *what = vRms < 3 ? "still" : vRms < 8 ? "faint" : vRms < 40 ? "noticeable" : vRms < 150 ? "strong" : "very strong";
  canvas.setTextColor(col);
  canvas.drawString(what, 130, 53);
  const int gy = 64, gh = 52;
  canvas.drawRect(2, gy, 236, gh, C_PANEL2);
  float top = max(20.0f, vMax * 1.1f);
  for (int i = 0; i < 118; i++) {
    float v = vHist[(vHistPos + i) % 118];
    int h = constrain((int)(v / top * (gh - 2)), 0, gh - 2);
    canvas.fillRect(3 + i * 2, gy + gh - 1 - h, 2, h, v > 40 ? C_WARN : C_ACCENT);
  }
  canvas.setTextColor(C_DIM);
  canvas.setTextDatum(top_right);
  canvas.drawString(String((int)vRate) + " Hz sampling", 236, gy + 2);
  drawHint("Tab:mode  R:reset max  put it on the machine");
}

static void drawMGuard() {
  canvas.setTextDatum(middle_center);
  uint32_t now = millis();
  if (gs == G_IDLE) {
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_TEXT);
    canvas.drawString("Leave the Cardputer on your bag, laptop", W / 2, 26);
    canvas.drawString("or door. If anyone moves it - siren,", W / 2, 38);
    canvas.drawString("event log, ESP-NOW alert to other units.", W / 2, 50);
    canvas.setTextColor(C_DIM);
    if (gTriggers) canvas.drawString("triggered " + String(gTriggers) + " time(s) this session", W / 2, 66);
    canvas.fillRoundRect(70, 80, 100, 22, 11, C_BAD);
    canvas.setTextColor(C_BG);
    canvas.setFont(&fonts::Font2);
    canvas.drawString("ARM", W / 2, 91);
    drawHint("Enter:arm  Tab:mode");
  } else if (gs == G_PIN) {
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(C_TEXT);
    canvas.drawString("Choose a PIN to disarm (4+ digits)", W / 2, 34);
    canvas.setFont(&fonts::FreeSansBold18pt7b);
    canvas.setTextColor(C_ACCENT2);
    String m;
    for (size_t i = 0; i < pinIn.length(); i++) m += "*";
    canvas.drawString(m + ((now / 400) % 2 ? "_" : " "), W / 2, 72);
    drawHint("digits, Enter:arm  `:cancel");
  } else if (gs == G_ARMING) {
    int left = 10 - (now - gT) / 1000;
    canvas.setFont(&fonts::FreeSansBold18pt7b);
    canvas.setTextColor(C_WARN);
    canvas.drawString(String(max(0, left)), W / 2, 56);
    canvas.setFont(&fonts::Font2);
    canvas.drawString("Put it down. Arming...", W / 2, 92);
    drawHint("type PIN + Enter to cancel");
  } else if (gs == G_ARMED) {
    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(C_GOOD);
    canvas.drawString("ARMED", W / 2, 34);
    int bw = constrain((int)(gLevel * 100), 0, 200);
    canvas.fillRect(20, 58, 200, 6, C_PANEL2);
    canvas.fillRect(20, 58, bw, 6, gLevel > 1 ? C_BAD : C_ACCENT);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_DIM);
    canvas.drawString("movement", W / 2, 72);
    canvas.drawString("PIN: " + String(pinIn.length() ? String(pinIn.length()) + " digits" : String("-")), W / 2, 92);
    drawHint("type PIN + Enter to disarm");
  } else {
    bool fl = (now / 250) % 2;
    canvas.fillRect(0, HEAD_H, W, H - HEAD_H - 12, fl ? C_BAD : C_BG);
    canvas.setFont(&fonts::FreeSansBold18pt7b);
    canvas.setTextColor(fl ? C_TEXT : C_BAD);
    canvas.drawString("MOVED!", W / 2, 54);
    canvas.setFont(&fonts::Font2);
    canvas.drawString("enter PIN to stop", W / 2, 92);
    String m;
    for (size_t i = 0; i < pinIn.length(); i++) m += "*";
    canvas.drawString(m, W / 2, 108);
    drawHint("type PIN + Enter");
  }
}

void drawMotion() {
  static const char *MN[] = {"LEVEL", "VIBRATION", "MOTION GUARD"};
  drawHeader(MN[mMode]);
  if (!M5.Imu.isEnabled()) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_BAD);
    canvas.drawString("IMU not found", W / 2, 60);
    return;
  }
  if (mMode == 0) drawLevel();
  else if (mMode == 1) drawVibration();
  else drawMGuard();
}

void motionInput(const Input &in) {
  // сторож: ввід PIN
  if (mMode == 2 && gs != G_IDLE) {
    for (char c : in.text) if (isdigit((unsigned char)c) && pinIn.length() < 8) pinIn += c;
    if (in.del && pinIn.length()) pinIn.remove(pinIn.length() - 1);
    if (gs == G_PIN) {
      if (in.back) { gs = G_IDLE; pinIn = ""; return; }
      if (in.enter && pinIn.length() >= 4) {
        pin = pinIn;
        pinIn = "";
        gs = G_ARMING;
        gT = millis();
      }
      return;
    }
    if (in.enter) {
      if (pinIn == pin) {
        if (gs == G_ALARM) logEvent(EV_INFO, "MOVE", "Alarm stopped with PIN");
        gs = G_IDLE;
        M5Cardputer.Speaker.stop();
        toast("Disarmed", C_GOOD);
      } else if (pinIn.length()) {
        toast("Wrong PIN", C_BAD);
        if (gs == G_ARMED) logEvent(EV_WARN, "MOVE", "Wrong PIN entered");
      }
      pinIn = "";
    }
    return;  // під час охорони інші клавіші не працюють
  }
  if (in.back) { go(S_MENU); return; }
  if (in.tab) {
    mMode = (mMode + 1) % 3;
    accRate(mMode == 1);
    return;
  }
  if (mMode == 0) {
    if (key(in, 'z')) {
      zeroP = atan2f(ay, sqrtf(ax * ax + az * az)) * 180 / PI;
      zeroR = atan2f(-ax, sqrtf(ay * ay + az * az)) * 180 / PI;
      toast("Zero set");
    }
    if (key(in, 'x')) { zeroP = zeroR = 0; toast("Zero cleared"); }
  } else if (mMode == 1) {
    if (key(in, 'r')) { vMax = 0; for (auto &v : vHist) v = 0; }
  } else if (in.enter) {
    gs = G_PIN;
    pinIn = "";
  }
}

#ifdef HW_DIAG
void motionDiag() {
  float pitch = atan2f(ay, sqrtf(ax * ax + az * az)) * 180 / PI, roll = atan2f(-ax, sqrtf(ay * ay + az * az)) * 180 / PI;
  Serial.printf("  mot| mode=%d pitch=%.2f roll=%.2f vib=%.1fmg pk=%.1f hz=%.1f rate=%.0f guard=%d lvl=%.2f\n", mMode, pitch,
                roll, vRms, vPeak, vHz, vRate, (int)gs, gLevel);
}
#endif
