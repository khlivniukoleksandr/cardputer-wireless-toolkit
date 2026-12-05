// ЗВУК: мікрофон ES8311 (48 кГц) — шумомір, спектр з водоспадом,
// детектор ультразвукових маячків 17–23 кГц (трекінг рекламою/застосунками).
// Мікрофон і динамік ділять I2S, тож на цьому екрані динамік вимкнено.
#include "app.h"

static const int N = 1024;
static const uint32_t SR = 48000;
static const float BIN_HZ = (float)SR / N;  // 46.9 Гц

// ---------------- FFT (radix-2, на місці) ----------------
void fftRun(float *re, float *im, int n) {
  for (int i = 1, j = 0; i < n; i++) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
  }
  for (int len = 2; len <= n; len <<= 1) {
    float ang = -2 * PI / len, wr = cosf(ang), wi = sinf(ang);
    for (int i = 0; i < n; i += len) {
      float cr = 1, ci = 0;
      for (int k = 0; k < len / 2; k++) {
        int a = i + k, b = a + len / 2;
        float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
        re[b] = re[a] - tr; im[b] = im[a] - ti;
        re[a] += tr; im[a] += ti;
        float nr = cr * wr - ci * wi;
        ci = cr * wi + ci * wr;
        cr = nr;
      }
    }
  }
}

static int16_t *rec[2] = {nullptr, nullptr};
static float *re = nullptr, *im = nullptr, *mag = nullptr;  // mag: дБ по бінах (N/2)
static float *win = nullptr;
static uint8_t *wf = nullptr;  // водоспад
static const int WF_W = 236, WF_H = 44;
static int cur = 0;
static bool on = false;
static uint8_t mode = 0;  // 0 шумомір, 1 спектр, 2 ультразвук

// шумомір
static float dbNow = -90, dbAvg = -90, dbMax = -90, dbPeakHold = -90;
static uint32_t peakT = 0;
static float hist[120];
static int histPos = 0;
static uint32_t lastHist = 0;
static int calOff = 0;  // дБ SPL ≈ дБFS + 94 + calOff (типова чутливість MEMS -26 дБFS @94 дБ SPL → +120)

// спектр
static float peakHz = 0, peakDb = -120;

// ультразвук
struct UsHit { float hz; float snr; uint32_t first, last; uint16_t frames; bool logged; };
static UsHit hits[6];
static int nHits = 0;
static float usFloor = -120, usBestHz = 0, usBestSnr = 0;
static float *base = nullptr;  // повільний фон кожного біна: постійний свист БЖ — не маячок
static uint32_t usStart = 0;
static int nConst = 0;
static uint32_t usDetections = 0;

void soundEnter() {
  if (on) return;
  rec[0] = (int16_t *)malloc(N * 2);
  rec[1] = (int16_t *)malloc(N * 2);
  re = (float *)malloc(N * 4);
  im = (float *)malloc(N * 4);
  mag = (float *)malloc(N / 2 * 4);
  win = (float *)malloc(N * 4);
  wf = (uint8_t *)calloc(WF_W * WF_H, 1);
  base = (float *)malloc(N / 2 * 4);
  if (base) for (int i = 0; i < N / 2; i++) base[i] = -200;
  usStart = millis();
  if (!base || !rec[0] || !rec[1] || !re || !im || !mag || !win || !wf) {
    toast("Not enough memory", C_BAD);
    return;
  }
  for (int i = 0; i < N; i++) win[i] = 0.5f - 0.5f * cosf(2 * PI * i / (N - 1));
  M5.Speaker.end();
  auto mc = M5.Mic.config();
  mc.sample_rate = SR;
  mc.over_sampling = 1;  // без усереднення: інакше гасяться високі частоти
  mc.noise_filter_level = 0;
  mc.magnification = 16;
  mc.dma_buf_count = 4;
  mc.dma_buf_len = 256;
  M5.Mic.config(mc);
  bool ok = M5.Mic.begin();
  Serial.printf("Mic: %s\n", ok ? "ok" : "FAILED");
  cur = 0;
  M5.Mic.record(rec[cur], N, SR);
  on = true;
  dbMax = -90;
  nHits = 0;
  for (auto &h : hist) h = -90;
}

void soundLeave() {
  if (!on) return;
  while (M5.Mic.isRecording()) delay(1);
  M5.Mic.end();
  M5.Speaker.begin();
  M5.Speaker.setVolume(cfg.volume);
  on = false;
  for (auto p : {(void *)rec[0], (void *)rec[1], (void *)re, (void *)im, (void *)mag, (void *)win, (void *)wf, (void *)base}) free(p);
  base = nullptr;
  rec[0] = rec[1] = nullptr;
  re = im = mag = win = nullptr;
  wf = nullptr;
}

static void ultrasonic(uint32_t now) {
  // смуга 17–23.5 кГц: шукаємо вузькі піки над медіанним шумом
  int b0 = 17000 / BIN_HZ, b1 = min(N / 2 - 2, (int)(23500 / BIN_HZ));
  float tmp[160];  // на стеку: не тримати 640 Б статично
  int n = 0;
  for (int b = b0; b <= b1 && n < 160; b++) tmp[n++] = mag[b];
  std::sort(tmp, tmp + n);
  float med = tmp[n / 2];
  usFloor = usFloor < -119 ? med : usFloor * 0.9f + med * 0.1f;
  usBestSnr = 0;
  bool learning = now - usStart < 3000;
  nConst = 0;
  for (int b = b0; b <= b1; b++) {
    // фон: швидко вчиться перші 3 с, далі дуже повільно (~30 с)
    float a = learning ? 0.3f : 0.003f;
    base[b] = base[b] < -150 ? mag[b] : base[b] + (mag[b] - base[b]) * a;
    if (base[b] - usFloor > 14) nConst++;
  }
  if (learning) return;
  for (int b = b0 + 1; b < b1; b++) {
    float snr = mag[b] - usFloor;
    float rise = mag[b] - max(base[b], usFloor);  // наскільки вище звичного фону цього біна
    if (rise > usBestSnr) { usBestSnr = rise; usBestHz = b * BIN_HZ; }
    // новий вузький пік: над шумом, над власним фоном, вищий за сусідів
    if (snr < 14 || rise < 12 || mag[b] < mag[b - 1] || mag[b] < mag[b + 1]) continue;
    if (mag[b] - mag[max(b0, b - 3)] < 8 && mag[b] - mag[min(b1, b + 3)] < 8) continue;
    float hz = b * BIN_HZ;
    int k = -1;
    for (int i = 0; i < nHits; i++)
      if (fabsf(hits[i].hz - hz) < BIN_HZ * 2) { k = i; break; }
    if (k < 0) {
      if (nHits < 6) k = nHits++;
      else {
        k = 0;
        for (int i = 1; i < 6; i++) if (hits[i].last < hits[k].last) k = i;
      }
      hits[k] = {hz, snr, now, now, 0, false};
    }
    UsHit &h = hits[k];
    if (now - h.last > 250) { h.first = now; h.frames = 0; }  // перерва — рахуємо заново
    h.hz = h.hz * 0.8f + hz * 0.2f;
    h.snr = max(h.snr * 0.9f, snr);
    h.last = now;
    h.frames++;
    // підтверджено: >0.4 с сумарно
    // маячок тримає одну частоту безперервно: >=70% кадрів за >=0.5 с
    float expect = (now - h.first) / (1000.0f * N / SR);
    if (!h.logged && h.frames > 20 && now - h.first > 500 && h.frames >= expect * 0.7f) {
      h.logged = true;
      usDetections++;
      logEvent(EV_WARN, "ULTRA", "Ultrasonic signal %.2f kHz, +%.0f dB (tracking beacon?)", h.hz / 1000, h.snr);
      sdAppend("ultrasound.csv", isoTime() + "," + String(h.hz, 0) + "," + String(h.snr, 1),
               "datetime,freq_hz,snr_db");
    }
  }
  // забути старі
  for (int i = 0; i < nHits; i++)
    if (now - hits[i].last > 5000) { hits[i] = hits[--nHits]; i--; }
}

void soundTick() {
  if (!on || M5.Mic.isRecording()) return;
  int done = cur;
  cur ^= 1;
  M5.Mic.record(rec[cur], N, SR);
  const int16_t *s = rec[done];
  // рівень
  double sum = 0, mean = 0;
  for (int i = 0; i < N; i++) mean += s[i];
  mean /= N;
  for (int i = 0; i < N; i++) { double v = s[i] - mean; sum += v * v; }
  float rms = sqrt(sum / N) / 32768.0;
  dbNow = 20 * log10f(max(rms, 1e-6f));
  dbAvg = dbAvg * 0.9f + dbNow * 0.1f;
  dbMax = max(dbMax, dbNow);
  uint32_t now = millis();
  if (dbNow > dbPeakHold || now - peakT > 1500) { dbPeakHold = dbNow; peakT = now; }
  if (now - lastHist > 250) {
    lastHist = now;
    hist[histPos] = dbAvg;
    histPos = (histPos + 1) % 120;
  }
  // спектр
  for (int i = 0; i < N; i++) { re[i] = (s[i] - mean) / 32768.0f * win[i]; im[i] = 0; }
  fftRun(re, im, N);
  peakDb = -200;
  for (int b = 0; b < N / 2; b++) {
    float p = re[b] * re[b] + im[b] * im[b];
    mag[b] = 10 * log10f(p * 4.0f / (N * N * 0.25f) + 1e-14f);
    if (b > 1 && mag[b] > peakDb) { peakDb = mag[b]; peakHz = b * BIN_HZ; }
  }
  ultrasonic(now);
#ifdef HW_DIAG
  static uint32_t dl = 0;
  if (now - dl > 1000) {
    dl = now;
    float hp = -200, hh = 0;  // пік вище 12 кГц
    for (int b = 12000 / BIN_HZ; b < N / 2; b++) if (mag[b] > hp) { hp = mag[b]; hh = b * BIN_HZ; }
    Serial.printf("  snd| db=%.1f peak=%.0fHz/%.0fdB hiPeak=%.0fHz/%.0fdB floor=%.1f rise=%.0fHz+%.1f const=%d det=%lu\n", dbNow,
                  peakHz, peakDb, hh, hp, usFloor, usBestHz, usBestSnr, nConst, (unsigned long)usDetections);
  }
#endif
  // водоспад: зсув вниз, новий рядок зверху
  memmove(wf + WF_W, wf, WF_W * (WF_H - 1));
  float lo = mode == 2 ? 17000 : 0, hi = mode == 2 ? 23500 : 24000;
  for (int x = 0; x < WF_W; x++) {
    float hz = lo + (hi - lo) * x / WF_W;
    if (mode == 1) hz = 40 * powf(24000.0f / 40, (float)x / WF_W);  // лог-шкала
    int b = constrain((int)(hz / BIN_HZ), 1, N / 2 - 1);
    float v = mode == 2 ? (mag[b] - usFloor) * 8 : (mag[b] + 110) * 2.6f;
    wf[x] = (uint8_t)constrain((int)v, 0, 255);
  }
}

static uint16_t heat(uint8_t v) {
  // чорний → синій → блакитний → жовтий → червоний
  float t = v / 255.0f;
  uint8_t r, g, b;
  if (t < 0.25f) { r = 0; g = 0; b = t * 4 * 200; }
  else if (t < 0.5f) { r = 0; g = (t - 0.25f) * 4 * 255; b = 200; }
  else if (t < 0.75f) { r = (t - 0.5f) * 4 * 255; g = 255; b = 200 * (1 - (t - 0.5f) * 4); }
  else { r = 255; g = 255 * (1 - (t - 0.75f) * 4); b = 0; }
  return canvas.color565(r, g, b);
}
static void drawWaterfall(int y0) {
  for (int y = 0; y < WF_H; y++)
    for (int x = 0; x < WF_W; x++) {
      uint8_t v = wf[y * WF_W + x];
      if (v > 20) canvas.drawPixel(2 + x, y0 + y, heat(v));
    }
}
static String hzStr(float hz) { return hz >= 1000 ? String(hz / 1000, hz >= 10000 ? 1 : 2) + "k" : String((int)hz); }

void drawSound() {
  static const char *MN[] = {"SOUND LEVEL", "SPECTRUM", "ULTRASONIC SCAN"};
  drawHeader(MN[mode]);
  if (!on) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_BAD);
    canvas.drawString("Microphone not available", W / 2, 60);
    drawHint("`:back");
    return;
  }
  canvas.setFont(&fonts::Font0);
  if (mode == 0) {
    float spl = dbAvg + 120 + calOff;
    canvas.setTextDatum(middle_left);
    canvas.setFont(&fonts::FreeSansBold18pt7b);
    uint16_t col = spl > 85 ? C_BAD : spl > 70 ? C_WARN : C_GOOD;
    canvas.setTextColor(col);
    canvas.drawString(String((int)spl), 6, 34);
    canvas.setFont(&fonts::Font2);
    canvas.setTextColor(C_DIM);
    canvas.drawString("dB", 70, 38);
    canvas.setFont(&fonts::Font0);
    canvas.setTextColor(C_TEXT);
    canvas.drawString("max " + String((int)(dbMax + 120 + calOff)), 100, 24);
    canvas.drawString("peak " + String((int)(dbPeakHold + 120 + calOff)), 100, 36);
    canvas.drawString("tone " + hzStr(peakHz) + "Hz", 100, 48);
    const char *what = spl < 35 ? "very quiet" : spl < 50 ? "quiet room" : spl < 65 ? "conversation" : spl < 80 ? "loud" : spl < 95 ? "very loud" : "harmful!";
    canvas.setTextColor(col);
    canvas.drawString(what, 175, 36);
    // смуга рівня
    int bw = constrain((int)((spl - 20) / 90 * 232), 0, 232);
    canvas.fillRect(4, 56, 232, 6, C_PANEL2);
    canvas.fillRect(4, 56, bw, 6, col);
    // історія 30 с
    const int gy = 68, gh = 48;
    canvas.drawRect(2, gy, 236, gh, C_PANEL2);
    for (int i = 1; i < 120; i++) {
      float a = hist[(histPos + i - 1) % 120] + 120 + calOff, b = hist[(histPos + i) % 120] + 120 + calOff;
      int y1 = gy + gh - 1 - constrain((int)((a - 20) / 90 * gh), 0, gh - 1);
      int y2 = gy + gh - 1 - constrain((int)((b - 20) / 90 * gh), 0, gh - 1);
      canvas.drawLine(2 + (i - 1) * 2, y1, 2 + i * 2, y2, C_ACCENT);
    }
    canvas.setTextColor(C_DIM);
    canvas.setTextDatum(top_right);
    canvas.drawString("30s  cal " + String(calOff >= 0 ? "+" : "") + String(calOff), 236, gy + 2);
    drawHint("Tab:mode ,/:calibrate R:reset max");
    return;
  }
  // спектр/ультразвук: стовпчики + водоспад
  const int sy = 16, sh = 50;
  float lo = mode == 2 ? 17000 : 40, hi = mode == 2 ? 23500 : 24000;
  canvas.drawRect(1, sy - 1, 238, sh + 2, C_PANEL2);
  for (int x = 0; x < WF_W; x += 2) {
    float hz = mode == 1 ? 40 * powf(24000.0f / 40, (float)x / WF_W) : lo + (hi - lo) * x / WF_W;
    int b = constrain((int)(hz / BIN_HZ), 1, N / 2 - 1);
    float v = mode == 2 ? (mag[b] - usFloor) / 40 : (mag[b] + 110) / 90;
    int h = constrain((int)(v * sh), 0, sh);
    uint16_t c = mode == 2 && mag[b] - usFloor > 14 ? C_BAD : C_ACCENT;
    canvas.fillRect(2 + x, sy + sh - h, 2, h, c);
  }
  drawWaterfall(sy + sh + 3);
  canvas.setTextDatum(top_left);
  int ty = sy + sh + WF_H + 5;
  if (mode == 1) {
    canvas.setTextColor(C_DIM);
    canvas.drawString("100", 2 + (int)(log(100 / 40.0) / log(600.0) * WF_W), sy);
    canvas.drawString("1k", 2 + (int)(log(1000 / 40.0) / log(600.0) * WF_W), sy);
    canvas.drawString("10k", 2 + (int)(log(10000 / 40.0) / log(600.0) * WF_W), sy);
    canvas.setTextColor(C_TEXT);
    canvas.drawString("Peak " + hzStr(peakHz) + "Hz  " + String((int)peakDb) + " dB", 4, ty);
    drawHint("Tab:mode  `:back");
  } else {
    canvas.setTextColor(C_DIM);
    for (int k = 18; k <= 23; k++) canvas.drawString(String(k) + "k", 2 + (int)((k * 1000 - lo) / (hi - lo) * WF_W), sy);
    // найсильніша підтверджена знахідка
    int best = -1;
    for (int i = 0; i < nHits; i++)
      if (hits[i].logged && (best < 0 || hits[i].snr > hits[best].snr)) best = i;
    if (best >= 0) {
      bool fl = (millis() / 300) % 2;
      canvas.setTextColor(fl ? C_BAD : C_WARN);
      canvas.drawString("BEACON " + String(hits[best].hz / 1000, 2) + " kHz  +" + String((int)hits[best].snr) + " dB", 4, ty);
    } else {
      canvas.setTextColor(millis() - usStart < 3000 ? C_WARN : C_GOOD);
      canvas.drawString(millis() - usStart < 3000 ? String("Learning background...")
                                                  : "No beacons" + (nConst ? "  (" + String(nConst) + " constant bg tones)" : String("")),
                        4, ty);
    }
    drawHint(usDetections ? ("Tab:mode R:relearn  found: " + String(usDetections)).c_str() : "Tab:mode R:relearn  hold near TV/phone");
  }
}

void soundInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.tab) { mode = (mode + 1) % 3; memset(wf, 0, WF_W * WF_H); return; }
  if (mode == 2 && key(in, 'r')) { usStart = millis(); for (int i = 0; i < N / 2; i++) base[i] = -200; nHits = 0; toast("Re-learning background"); }
  if (mode == 0) {
    if (in.left) calOff--;
    if (in.right) calOff++;
    if (key(in, 'r')) dbMax = -90;
  }
}

