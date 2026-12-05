// Інфрачервоний пульт: ІЧ-світлодіод на G44.
// Несуча формується програмно (кожен період — окремий символ RMT, 10 МГц):
// апаратна несуча RMT на цьому ядрі не модулює вихід, і телевізори сигнал не бачили.
// Протоколи й адресація такі самі, як у Flipper Zero, тому працюють файли .ir з SD
// і вбудована база Flipper-IRDB (src/ir_db.h).
#include "app.h"
#include "ir_db.h"
#include <HTTPClient.h>
#include <algorithm>
#include <WiFi.h>
#include <WiFiClientSecure.h>

static const int IR_PIN = 44;

enum Proto : uint8_t {
  P_NEC, P_NECX, P_NEC42, P_NEC42X, P_SAMSUNG, P_SIRC, P_SIRC15, P_SIRC20, P_RC5, P_RC5X, P_RC6, P_KASEIKYO,
  P_RCA, P_PIONEER, P_COUNT, P_RAW = 255
};
static const char *const PROTO_NAME[P_COUNT] = {"NEC",    "NECext", "NEC42", "NEC42ext", "Samsung32",
                                                "SIRC",   "SIRC15", "SIRC20", "RC5",     "RC5X",
                                                "RC6",    "Kaseikyo", "RCA", "Pioneer"};
static const uint8_t PROTO_KHZ[P_COUNT] = {38, 38, 38, 38, 38, 40, 40, 40, 36, 36, 36, 38, 38, 40};

static int protoByName(const char *n) {
  for (int i = 0; i < P_COUNT; i++)
    if (strcasecmp(n, PROTO_NAME[i]) == 0) return i;
  if (strcasecmp(n, "Samsung") == 0) return P_SAMSUNG;
  if (strcasecmp(n, "Sony") == 0 || strcasecmp(n, "SIRC12") == 0) return P_SIRC;
  return -1;
}

// ============================================================
//                         ПЕРЕДАВАЧ
// ============================================================
static std::vector<uint32_t> pul;  // мітка, пауза, мітка, ... (мкс)

static void put(bool isMark, uint32_t us) {
  if (!us) return;
  if (pul.empty()) {
    if (isMark) pul.push_back(us);  // пауза на початку не потрібна
    return;
  }
  bool lastMark = pul.size() & 1;
  if (isMark == lastMark) pul.back() += us;
  else pul.push_back(us);
}
static inline void mark(uint32_t us) { put(true, us); }
static inline void space(uint32_t us) { put(false, us); }
static uint32_t frameLen() {
  uint32_t t = 0;
  for (uint32_t v : pul) t += v;
  return t;
}
static void gapTo(uint32_t start, uint32_t period) {
  uint32_t used = frameLen() - start;
  space(period > used + 4000 ? period - used : 4000);
}

static bool irReady = false;
static uint32_t irFreq = 0;
static float irDuty = 0;
static bool txInit() {
  if (irReady) return true;
  irReady = rmtInit(IR_PIN, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_2, 1000000) ||
            rmtInit(IR_PIN, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 1000000);
  if (!irReady) { Serial.println("IR: rmtInit failed"); return false; }
  rmtSetEOT(IR_PIN, 0);
  irFreq = 0;
  return true;
}

static bool txSend(uint32_t freq, float duty) {
  if (pul.empty() || !txInit()) return false;
  if (freq < 15000 || freq > 80000) freq = 38000;
  duty = constrain(duty, 0.1f, 0.6f);
  if (freq != irFreq || duty != irDuty) {
    // УВАГА: в ядрі Arduino 4 carrier_level інвертований — false модулює рівень HIGH
    // (з true несуча йшла в паузи, а імпульси були без 38 кГц — ТВ нічого не бачили)
    rmtSetCarrier(IR_PIN, true, false, freq, duty);
    irFreq = freq;
    irDuty = duty;
  }
  if (!(pul.size() & 1)) pul.back() = min<uint32_t>(pul.back(), 5000);  // хвостова пауза
  // пари (мітка, пауза) -> символи RMT; довгі інтервали ділимо по 32767 мкс
  std::vector<rmt_data_t> sy;
  sy.reserve(pul.size() / 2 + 8);
  bool half = false;  // заповнена лише перша половина останнього символу
  uint64_t totalUs = 0;
  for (size_t i = 0; i < pul.size(); i++) {
    bool lv = !(i & 1);
    uint32_t us = pul[i];
    totalUs += us;
    while (us) {
      uint32_t d = min<uint32_t>(us, 32767);
      us -= d;
      if (half) {
        sy.back().duration1 = d;
        sy.back().level1 = lv;
        half = false;
      } else {
        rmt_data_t x;
        x.duration0 = d; x.level0 = lv; x.duration1 = 0; x.level1 = 0;
        sy.push_back(x);
        half = true;
      }
    }
  }
  if (half) { sy.back().duration1 = 1; sy.back().level1 = 0; }
  bool ok = rmtWrite(IR_PIN, sy.data(), sy.size(), totalUs / 1000 + 200);
  return ok;
}

// ============================================================
//                       КОДУВАЛЬНИКИ
// ============================================================
static void bitsL(uint64_t v, int n, uint32_t m, uint32_t s0, uint32_t s1) {
  for (int i = 0; i < n; i++) { mark(m); space((v >> i) & 1 ? s1 : s0); }
}
static void bitsLm(uint64_t v, int n, uint32_t m0, uint32_t m1, uint32_t s) {  // SIRC: довжина мітки
  for (int i = 0; i < n; i++) { mark((v >> i) & 1 ? m1 : m0); space(s); }
}
static uint8_t rcToggle = 0;

// a/c — як "address"/"command" у файлах Flipper (little-endian)
static bool encode(uint8_t p, uint32_t a, uint32_t c) {
  pul.clear();
  switch (p) {
    case P_NEC: case P_NECX: case P_NEC42: case P_NEC42X: case P_PIONEER: {
      uint64_t d;
      int nb = 32;
      if (p == P_NEC) d = (a & 0xFF) | ((~a & 0xFFull) << 8) | ((c & 0xFFull) << 16) | ((~c & 0xFFull) << 24);
      else if (p == P_NECX) d = (a & 0xFFFF) | ((uint64_t)(c & 0xFFFF) << 16);
      else if (p == P_NEC42) { d = (a & 0x1FFF) | ((~a & 0x1FFFull) << 13) | ((c & 0xFFull) << 26) | ((~c & 0xFFull) << 34); nb = 42; }
      else if (p == P_NEC42X) { d = (a & 0x3FFFFFF) | ((uint64_t)(c & 0xFFFF) << 26); nb = 42; }
      else { d = (a & 0xFF) | ((~a & 0xFFull) << 8) | ((c & 0xFFull) << 16) | ((~c & 0xFFull) << 24); nb = 33; }
      if (p == P_PIONEER) {
        for (int r = 0; r < 2; r++) {
          uint32_t st = frameLen();
          mark(8500); space(4225);
          bitsL(d, nb, 500, 500, 1500);
          mark(500);
          if (r == 0) gapTo(st, 100000);
        }
      } else {
        mark(9000); space(4500);
        bitsL(d, nb, 560, 560, 1690);
        mark(560);
        gapTo(0, 108000);
        mark(9000); space(2250); mark(560);  // один код повтору, як при короткому натисканні
      }
      break;
    }
    case P_SAMSUNG: {
      uint32_t d = (a & 0xFF) | ((a & 0xFF) << 8) | ((c & 0xFF) << 16) | ((~c & 0xFF) << 24);
      for (int r = 0; r < 2; r++) {
        uint32_t st = frameLen();
        mark(4500); space(4500);
        bitsL(d, 32, 550, 550, 1650);
        mark(550);
        if (r == 0) gapTo(st, 108000);
      }
      break;
    }
    case P_SIRC: case P_SIRC15: case P_SIRC20: {
      int ab = p == P_SIRC ? 5 : p == P_SIRC15 ? 8 : 13;
      uint32_t d = (c & 0x7F) | ((a & ((1u << ab) - 1)) << 7);
      for (int r = 0; r < 3; r++) {
        uint32_t st = frameLen();
        mark(2400); space(600);
        bitsLm(d, 7 + ab, 600, 1200, 600);
        if (r < 2) gapTo(st, 45000);
      }
      break;
    }
    case P_RC5: case P_RC5X: {
      rcToggle ^= 1;
      bool field = p == P_RC5X ? false : !(c & 0x40);
      uint32_t f = (1u << 13) | ((uint32_t)field << 12) | ((uint32_t)rcToggle << 11) | ((a & 0x1F) << 6) | (c & 0x3F);
      for (int r = 0; r < 2; r++) {
        uint32_t st = frameLen();
        for (int i = 13; i >= 0; i--) {
          if ((f >> i) & 1) { space(889); mark(889); }
          else { mark(889); space(889); }
        }
        if (r == 0) gapTo(st, 113778);
      }
      break;
    }
    case P_RC6: {
      rcToggle ^= 1;
      for (int r = 0; r < 2; r++) {
        uint32_t st = frameLen();
        mark(2666); space(889);
        mark(444); space(444);                                   // старт-біт
        for (int i = 0; i < 3; i++) { space(444); mark(444); }  // режим 0
        if (rcToggle) { mark(889); space(889); } else { space(889); mark(889); }
        uint16_t v = ((a & 0xFF) << 8) | (c & 0xFF);
        for (int i = 15; i >= 0; i--) {
          if ((v >> i) & 1) { mark(444); space(444); }
          else { space(444); mark(444); }
        }
        if (r == 0) gapTo(st, 107000);
      }
      break;
    }
    case P_KASEIKYO: {
      uint8_t id = (a >> 24) & 3;
      uint16_t vendor = (a >> 8) & 0xFFFF;
      uint8_t g1 = (a >> 4) & 0xF, g2 = a & 0xF;
      uint8_t b[6];
      b[0] = vendor & 0xFF;
      b[1] = vendor >> 8;
      uint8_t vp = b[0] ^ b[1];
      vp = (vp & 0xF) ^ (vp >> 4);
      b[2] = (vp & 0xF) | (g1 << 4);
      b[3] = (g2 & 0xF) | ((c & 0xF) << 4);
      b[4] = (id << 6) | ((c >> 4) & 0x3F);
      b[5] = b[2] ^ b[3] ^ b[4];
      for (int r = 0; r < 2; r++) {
        uint32_t st = frameLen();
        mark(3456); space(1728);
        for (int k = 0; k < 6; k++) bitsL(b[k], 8, 432, 432, 1296);
        mark(432);
        if (r == 0) gapTo(st, 130000);
      }
      break;
    }
    case P_RCA: {
      uint32_t d = (a & 0xF) | ((c & 0xFF) << 4) | ((~a & 0xF) << 12) | ((~c & 0xFF) << 16);
      for (int r = 0; r < 2; r++) {
        mark(4000); space(4000);
        bitsL(d, 24, 500, 1000, 2000);
        mark(500);
        if (r == 0) space(8000);
      }
      break;
    }
    default: return false;
  }
  return true;
}

static bool sendParsed(uint8_t p, uint32_t a, uint32_t c) {
  if (p >= P_COUNT || !encode(p, a, c)) return false;
  bool ok = txSend(PROTO_KHZ[p] * 1000, 0.33f);
  Serial.printf("  ir| %s a=0x%lX c=0x%lX pulses=%u %s\n", PROTO_NAME[p], (unsigned long)a, (unsigned long)c,
                (unsigned)pul.size(), ok ? "sent" : "FAILED");
  return ok;
}
static bool sendRawPul(uint32_t freq, float duty) {
  bool ok = txSend(freq, duty);
  Serial.printf("  ir| RAW %luHz pulses=%u %s\n", (unsigned long)freq, (unsigned)pul.size(), ok ? "sent" : "FAILED");
  return ok;
}
static bool sendDb(uint16_t ci) {
  if (ci >= sizeof(IRDB_CODES) / sizeof(IRDB_CODES[0])) return false;
  const IrdbCode &c = IRDB_CODES[ci];
  if (c.proto != P_RAW) return sendParsed(c.proto, c.addr, c.cmd);
  pul.clear();
  for (uint16_t i = 0; i < c.cmd; i++) put(!(i & 1), IRDB_RAW[c.addr + i]);
  return sendRawPul(c.khz * 1000, 0.33f);
}
static String codeDesc(uint16_t ci) {
  const IrdbCode &c = IRDB_CODES[ci];
  char b[40];
  if (c.proto == P_RAW) snprintf(b, sizeof(b), "RAW %ukHz %u", c.khz, c.cmd);
  else snprintf(b, sizeof(b), "%s %lX:%X", PROTO_NAME[c.proto], (unsigned long)c.addr, c.cmd);
  return b;
}

// ============================================================
//                    ВБУДОВАНА БАЗА (IRDB)
// ============================================================
enum IrKey : uint8_t {
  K_POWER, K_VOLUP, K_VOLDN, K_MUTE, K_CHUP, K_CHDN, K_INPUT, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_MENU, K_HOME,
  K_BACK, K_EXIT, K_D0, K_D9 = K_D0 + 9, K_INFO, K_GUIDE, K_PLAY, K_PAUSE, K_STOP, K_REW, K_FF, K_NETFLIX,
  K_YOUTUBE, K_SETTINGS, K_RED, K_GREEN, K_YELLOW, K_BLUE, K_SLEEP, K_SUBS, K_COUNT
};
static_assert(K_COUNT == IRDB_KEYS, "keys must match ir_db.h");
#define NA 0xFFFF

static int curSet() { return constrain(cfg.irBrand, 0, IRDB_NSETS - 1); }
static const char *setBrand(int s) { return IRDB_BRANDS[IRDB_SETS[s].brand]; }
// номер набору всередині бренду (1..n) і кількість наборів бренду
static void setPos(int s, int &idx, int &cnt) {
  idx = cnt = 0;
  uint8_t br = IRDB_SETS[s].brand;
  for (int i = 0; i < IRDB_NSETS; i++)
    if (IRDB_SETS[i].brand == br) {
      cnt++;
      if (i == s) idx = cnt;
    }
}
// код клавіші; якщо в наборі нема — з іншого пульта того ж бренду з тим самим POWER
static uint16_t keyCode(int s, int k) {
  uint16_t c = IRDB_SETS[s].key[k];
  if (c != NA) return c;
  for (int i = 0; i < IRDB_NSETS; i++)
    if (IRDB_SETS[i].brand == IRDB_SETS[s].brand && IRDB_SETS[i].key[0] == IRDB_SETS[s].key[0] && IRDB_SETS[i].key[k] != NA)
      return IRDB_SETS[i].key[k];
  return NA;
}

static String irNameBuf;
const char *irBrandName() {
  int s = curSet(), i, n;
  setPos(s, i, n);
  irNameBuf = String(setBrand(s)) + (n > 1 ? " " + String(i) + "/" + String(n) : "");
  return irNameBuf.c_str();
}

static String lastTx;
static uint32_t lastTxMs = 0;
static int flashKey = -1;

static bool sendKey(int s, int k) {
  uint16_t c = keyCode(s, k);
  if (c == NA) { toast(String(IRDB_KEY_NAME[k]) + ": no code for " + setBrand(s), C_WARN); return false; }
  bool ok = sendDb(c);
  lastTx = String(IRDB_KEY_NAME[k]) + " " + codeDesc(c);
  lastTxMs = millis();
  flashKey = k;
  if (!ok) toast("IR send failed", C_BAD);
  return ok;
}

// ============================================================
//                       ЕКРАН: ПУЛЬТ
// ============================================================
static uint8_t rPage = 0;  // 0 пульт, 1 додаткові клавіші, 2 вибір бренду
static int moreSel = 0, brSel = 0, brTop = 0;
static const uint8_t MORE[] = {K_INFO,  K_GUIDE, K_EXIT,    K_SETTINGS, K_PLAY,  K_PAUSE, K_STOP,  K_REW,
                               K_FF,    K_SUBS,  K_NETFLIX, K_YOUTUBE,  K_RED,   K_GREEN, K_YELLOW, K_BLUE,
                               K_SLEEP, K_INPUT, K_HOME,    K_MENU};
static const int NMORE = sizeof(MORE);

static void irButton(int x, int y, int w, int h, const char *label, const char *keyl, int k, uint16_t col) {
  bool fl = flashKey == k && millis() - lastTxMs < 180;
  bool has = k < 0 || keyCode(curSet(), k) != NA;
  canvas.fillRoundRect(x, y, w, h, h / 2, fl ? col : C_PANEL2);
  canvas.drawRoundRect(x, y, w, h, h / 2, fl ? C_TEXT : has ? col : C_LINE);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(fl ? C_BG : has ? C_TEXT : C_DIM);
  canvas.drawString(label, x + w / 2 - (keyl ? 3 : 0), y + h / 2);
  if (keyl) {
    canvas.setTextColor(fl ? C_BG : C_KEY);
    canvas.setTextDatum(middle_right);
    canvas.drawString(keyl, x + w - 4, y + h / 2);
  }
}

static void drawRocker(int x, int y, const char *name, int kUp, int kDn, const char *ku, const char *kd) {
  const int w = 26, h = 66;
  canvas.fillRoundRect(x, y, w, h, 12, C_PANEL2);
  canvas.drawRoundRect(x, y, w, h, 12, C_LINE);
  uint32_t now = millis();
  bool fu = flashKey == kUp && now - lastTxMs < 180, fd = flashKey == kDn && now - lastTxMs < 180;
  if (fu) canvas.fillRoundRect(x + 2, y + 2, w - 4, 24, 10, C_ACCENT);
  if (fd) canvas.fillRoundRect(x + 2, y + h - 26, w - 4, 24, 10, C_ACCENT);
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::Font2);
  canvas.setTextColor(fu ? C_BG : C_TEXT);
  canvas.drawString("+", x + w / 2, y + 12);
  canvas.setTextColor(fd ? C_BG : C_TEXT);
  canvas.drawString("-", x + w / 2, y + h - 13);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString(name, x + w / 2, y + h / 2);
  canvas.setTextColor(C_KEY);
  canvas.drawString(ku, x + w / 2, y - 5);
  canvas.drawString(kd, x + w / 2, y + h + 5);
}

static void drawBrandBar() {
  canvas.fillRoundRect(2, 15, 136, 15, 7, C_PANEL);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(C_ACCENT2);
  canvas.drawString(fit(irBrandName(), 110), 70, 23);
  canvas.setTextColor(C_KEY);
  canvas.setTextDatum(middle_left);
  canvas.drawString("B", 6, 23);
  canvas.setTextDatum(middle_right);
  canvas.drawString("N", 134, 23);
}

static void drawBrandList() {
  drawHeader("CHOOSE BRAND");
  const int rows = 7, y0 = HEAD_H + 2, rowH = 15;
  listScroll(brSel, brTop, IRDB_NBRANDS, rows);
  for (int r = 0; r < rows && brTop + r < IRDB_NBRANDS; r++) {
    int i = brTop + r, y = y0 + r * rowH;
    bool sel = i == brSel;
    if (sel) canvas.fillRoundRect(2, y, 228, rowH - 1, 4, C_PANEL2);
    int n = 0;
    for (int s = 0; s < IRDB_NSETS; s++) n += IRDB_SETS[s].brand == i;
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(middle_left);
    canvas.setTextColor(sel ? C_ACCENT2 : C_TEXT);
    canvas.drawString(IRDB_BRANDS[i], 8, y + rowH / 2);
    canvas.setTextDatum(middle_right);
    canvas.setTextColor(C_DIM);
    canvas.drawString(String(n) + (n == 1 ? " remote" : " remotes"), 224, y + rowH / 2);
  }
  drawScrollbar(brTop, rows, IRDB_NBRANDS, y0, rows * rowH);
  drawHint("Enter:select  a-z:jump  `:back");
}

static void drawMore() {
  drawHeader("TV REMOTE - MORE");
  drawBrandBar();
  const int cols = 4, bw = 57, bh = 17;
  for (int i = 0; i < NMORE; i++) {
    int x = 2 + (i % cols) * (bw + 2), y = 33 + (i / cols) * (bh + 1);
    int k = MORE[i];
    bool sel = i == moreSel;
    bool has = keyCode(curSet(), k) != NA;
    bool fl = flashKey == k && millis() - lastTxMs < 180;
    uint16_t col = k == K_RED ? C_BAD : k == K_GREEN ? C_GOOD : k == K_YELLOW ? C_WARN : k == K_BLUE ? C_ACCENT : C_ACCENT;
    canvas.fillRoundRect(x, y, bw, bh, 5, fl ? col : sel ? C_PANEL2 : C_PANEL);
    if (sel) canvas.drawRoundRect(x, y, bw, bh, 5, col);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(fl ? C_BG : has ? C_TEXT : C_LINE);
    canvas.drawString(IRDB_KEY_NAME[k], x + bw / 2, y + bh / 2);
  }
  drawHint("arrows:select Enter:send Tab:remote B:brand");
}

void drawIR() {
  if (rPage == 2) { drawBrandList(); return; }
  if (rPage == 1) { drawMore(); return; }
  drawHeader("TV REMOTE");
  uint32_t now = millis();
  drawBrandBar();
  // D-pad
  const int cx = 40, cy = 76, r = 30;
  canvas.fillCircle(cx, cy, r, C_PANEL2);
  canvas.drawCircle(cx, cy, r, C_LINE);
  const int dk[4] = {K_UP, K_RIGHT, K_DOWN, K_LEFT};
  for (int i = 0; i < 4; i++) {
    float a = (-90 + i * 90) * PI / 180;
    int ax = cx + cosf(a) * 21, ay = cy + sinf(a) * 21;
    bool fl = flashKey == dk[i] && now - lastTxMs < 180;
    if (fl) canvas.fillArc(cx, cy, 13, r - 1, -90 + i * 90 - 40, -90 + i * 90 + 40, C_ACCENT);
    float pa = a + PI / 2;
    canvas.fillTriangle(ax + cosf(a) * 5, ay + sinf(a) * 5, ax + cosf(pa) * 5, ay + sinf(pa) * 5,
                        ax - cosf(pa) * 5, ay - sinf(pa) * 5, fl ? C_BG : C_TEXT);
  }
  bool fo = flashKey == K_OK && now - lastTxMs < 180;
  canvas.fillCircle(cx, cy, 12, fo ? C_ACCENT : C_PANEL);
  canvas.drawCircle(cx, cy, 12, C_ACCENT);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(fo ? C_BG : C_TEXT);
  canvas.drawString("OK", cx, cy);
  drawRocker(78, 40, "VOL", K_VOLUP, K_VOLDN, "=", "-");
  drawRocker(110, 40, "CH", K_CHUP, K_CHDN, "]", "[");
  // живлення
  bool fp = flashKey == K_POWER && now - lastTxMs < 250;
  canvas.fillCircle(160, 33, 14, fp ? C_TEXT : C_BAD);
  canvas.fillArc(160, 33, 6, 8, -60, 240, fp ? C_BAD : C_TEXT);
  canvas.fillRect(159, 23, 3, 10, fp ? C_BAD : C_TEXT);
  canvas.setTextColor(C_KEY);
  canvas.setTextDatum(middle_left);
  canvas.drawString("P", 177, 40);
  irButton(186, 18, 50, 15, "MUTE", "M", K_MUTE, C_ACCENT);
  irButton(186, 36, 50, 15, "INPUT", "S", K_INPUT, C_ACCENT);
  irButton(144, 56, 44, 15, "HOME", "H", K_HOME, C_ACCENT);
  irButton(192, 56, 44, 15, "MENU", "G", K_MENU, C_ACCENT);
  irButton(144, 74, 44, 15, "BACK", "Del", K_BACK, C_ACCENT);
  irButton(192, 74, 44, 15, "EXIT", "E", K_EXIT, C_ACCENT);
  if (flashKey >= K_D0 && flashKey <= K_D9 && now - lastTxMs < 400) {
    canvas.fillRoundRect(192, 74, 44, 15, 7, C_ACCENT);
    canvas.setTextColor(C_BG);
    canvas.setTextDatum(middle_center);
    canvas.drawString(IRDB_KEY_NAME[flashKey], 214, 82);
  }
  canvas.setTextDatum(top_left);
  canvas.setTextColor(now - lastTxMs < 1500 ? C_GOOD : C_DIM);
  canvas.drawString(lastTx.length() ? fit(lastTx, 94) : String("0-9: digits"), 144, 96);
  if (now - lastTxMs < 400)
    for (int k = 0; k < 3; k++) canvas.fillArc(232, 104, 3 + k * 4, 4 + k * 4, 300, 420, C_BAD);
  drawHint("B:brand N:next remote Tab:more P:power");
}

static int digitKey(const Input &in) {
  for (char c : in.text)
    if (c >= '0' && c <= '9') return K_D0 + (c - '0');
  return -1;
}

static void setRemote(int s) {
  cfg.irBrand = s;
  saveSettings();
}

void irInput(const Input &in) {
  int s = curSet();
  if (rPage == 2) {  // вибір бренду
    if (in.back) { rPage = 0; return; }
    if (in.up) brSel = (brSel + IRDB_NBRANDS - 1) % IRDB_NBRANDS;
    if (in.down) brSel = (brSel + 1) % IRDB_NBRANDS;
    if (in.left) brSel = max(0, brSel - 7);
    if (in.right) brSel = min(IRDB_NBRANDS - 1, brSel + 7);
    for (char ch : in.text) {
      if (!isalpha((unsigned char)ch)) continue;
      for (int i = 1; i <= IRDB_NBRANDS; i++) {
        int j = (brSel + i) % IRDB_NBRANDS;
        if (tolower(IRDB_BRANDS[j][0]) == tolower(ch)) { brSel = j; break; }
      }
    }
    if (in.enter) {
      for (int i = 0; i < IRDB_NSETS; i++)
        if (IRDB_SETS[i].brand == brSel) { setRemote(i); break; }
      rPage = 0;
      toast(irBrandName(), C_GOOD);
    }
    return;
  }
  if (in.back) {
    if (rPage) { rPage = 0; return; }
    go(S_MENU);
    return;
  }
  if (in.tab) { rPage = rPage ? 0 : 1; return; }
  if (key(in, 'b')) { rPage = 2; brSel = IRDB_SETS[s].brand; return; }
  if (key(in, 'n')) {  // наступний пульт цього ж бренду
    uint8_t br = IRDB_SETS[s].brand;
    for (int i = 1; i <= IRDB_NSETS; i++) {
      int j = (s + (in.fn ? IRDB_NSETS - i : i)) % IRDB_NSETS;
      if (IRDB_SETS[j].brand == br) { setRemote(j); break; }
    }
    toast(irBrandName());
    return;
  }
  if (rPage == 1) {
    if (in.left) moreSel = (moreSel + NMORE - 1) % NMORE;
    if (in.right) moreSel = (moreSel + 1) % NMORE;
    if (in.up) moreSel = (moreSel + NMORE - 4) % NMORE;
    if (in.down) moreSel = (moreSel + 4) % NMORE;
    if (in.enter) sendKey(s, MORE[moreSel]);
    if (key(in, 'p')) sendKey(s, K_POWER);
    return;
  }
  int k = -1;
  if (in.up) k = K_UP;
  else if (in.down) k = K_DOWN;
  else if (in.left) k = K_LEFT;
  else if (in.right) k = K_RIGHT;
  else if (in.enter) k = K_OK;
  else if (in.del) k = K_BACK;
  else if (key(in, 'p')) k = K_POWER;
  else if (key(in, '=') || key(in, '+')) k = K_VOLUP;
  else if (key(in, '-') || key(in, '_')) k = K_VOLDN;
  else if (key(in, ']')) k = K_CHUP;
  else if (key(in, '[')) k = K_CHDN;
  else if (key(in, 'm')) k = K_MUTE;
  else if (key(in, 's')) k = K_INPUT;
  else if (key(in, 'h')) k = K_HOME;
  else if (key(in, 'g')) k = K_MENU;
  else if (key(in, 'e')) k = K_EXIT;
  else if (key(in, 'i')) k = K_INFO;
  else k = digitKey(in);
  if (k >= 0) sendKey(s, k);
}

// ============================================================
//                    ЕКРАН: ЗНАЙТИ СВІЙ ТВ
// ============================================================
// перебирає унікальні коди POWER (популярні першими)
static bool findRun = false, findPaused = false;
static int findIdx = 0;
static uint32_t findLast = 0;
static const uint32_t FIND_MS = 1300;

static int setOfPower(int pi) {
  for (int i = 0; i < IRDB_NSETS; i++)
    if (IRDB_SETS[i].key[0] == IRDB_POWER[pi]) return i;
  return 0;
}
static String brandsOfPower(int pi) {
  String out;
  int n = 0;
  int8_t seen[IRDB_NBRANDS] = {0};
  for (int i = 0; i < IRDB_NSETS; i++)
    if (IRDB_SETS[i].key[0] == IRDB_POWER[pi] && !seen[IRDB_SETS[i].brand]) {
      seen[IRDB_SETS[i].brand] = 1;
      if (n < 3) out += (n ? ", " : "") + String(IRDB_BRANDS[IRDB_SETS[i].brand]);
      n++;
    }
  if (n > 3) out += " +" + String(n - 3);
  return out;
}

void irFindEnter() { findRun = false; findPaused = false; findIdx = 0; }

void irFindTick() {
  if (scr != S_IRFIND || !findRun || findPaused) return;
  if (millis() - findLast < FIND_MS) return;
  findLast = millis();
  sendDb(IRDB_POWER[findIdx]);
  lastTxMs = millis();
  findIdx = (findIdx + 1) % IRDB_NPOWER;
}

void drawIRFind() {
  drawHeader("FIND MY TV");
  canvas.setTextDatum(top_center);
  canvas.setFont(&fonts::Font0);
  if (!findRun) {
    canvas.setTextColor(C_TEXT);
    canvas.drawString("Point the Cardputer at your TV", W / 2, 20);
    canvas.drawString("(1-3 m, nothing in between).", W / 2, 31);
    canvas.drawString("Every known POWER code is sent in turn.", W / 2, 45);
    canvas.drawString("When the TV turns off/on, press Enter.", W / 2, 56);
    canvas.setTextColor(C_DIM);
    canvas.drawString(String(IRDB_NPOWER) + " codes, " + String(IRDB_NBRANDS) + " brands, ~" +
                          String(IRDB_NPOWER * FIND_MS / 1000) + " s per round",
                      W / 2, 72);
    canvas.fillRoundRect(70, 90, 100, 20, 10, C_ACCENT);
    canvas.setTextColor(C_BG);
    canvas.setTextDatum(middle_center);
    canvas.setFont(&fonts::Font2);
    canvas.drawString("START", W / 2, 100);
    drawHint("Enter:start `:back");
    return;
  }
  int cur = findPaused ? findIdx : (findIdx + IRDB_NPOWER - 1) % IRDB_NPOWER;
  canvas.setTextColor(findPaused ? C_GOOD : C_DIM);
  canvas.drawString(findPaused ? "Did the TV react to this code?" : "Sending POWER...", W / 2, 18);
  canvas.setFont(&fonts::FreeSansBold9pt7b);
  canvas.setTextColor(findPaused ? C_GOOD : C_ACCENT2);
  canvas.setTextDatum(middle_center);
  canvas.drawString(fit(brandsOfPower(cur), 230), W / 2, 44);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString(codeDesc(IRDB_POWER[cur]) + "   " + String(cur + 1) + "/" + String(IRDB_NPOWER), W / 2, 64);
  int bw = 200 * (cur + 1) / IRDB_NPOWER;
  canvas.fillRect(20, 76, 200, 4, C_PANEL2);
  canvas.fillRect(20, 76, bw, 4, findPaused ? C_GOOD : C_ACCENT);
  if (!findPaused) {
    float p = (millis() - findLast) / (float)FIND_MS;
    canvas.fillRect(20, 84, (int)(200 * min(1.0f, p)), 2, C_LINE);
    if (millis() - lastTxMs < 400)
      for (int k = 0; k < 3; k++) canvas.fillArc(W / 2, 108, 3 + k * 4, 4 + k * 4, 240, 300, C_BAD);
    drawHint("Enter:TV reacted! `:stop");
  } else {
    drawHint("Enter:use it ,/:prev/next P:resend");
  }
}

void irFindInput(const Input &in) {
  if (!findRun) {
    if (in.back) { go(S_MENU); return; }
    if (in.enter) { findRun = true; findPaused = false; findIdx = 0; findLast = 0; }
    return;
  }
  if (!findPaused) {
    if (in.back) { findRun = false; return; }
    if (in.enter) {
      findPaused = true;
      findIdx = (findIdx + IRDB_NPOWER - 1) % IRDB_NPOWER;  // останній відправлений
    }
    return;
  }
  if (in.back) { findPaused = false; findIdx = (findIdx + 1) % IRDB_NPOWER; return; }
  if (in.left || in.right) {
    findIdx = (findIdx + (in.left ? IRDB_NPOWER - 1 : 1)) % IRDB_NPOWER;
    sendDb(IRDB_POWER[findIdx]);
    lastTxMs = millis();
  }
  if (key(in, 'p')) { sendDb(IRDB_POWER[findIdx]); lastTxMs = millis(); }
  if (in.enter) {
    setRemote(setOfPower(findIdx));
    findRun = false;
    logEvent(EV_INFO, "IR", "TV remote set to %s (%s)", irBrandName(), codeDesc(IRDB_POWER[findIdx]).c_str());
    toast(String("Remote: ") + irBrandName(), C_GOOD, 2500);
    go(S_IR);
  }
}

// ============================================================
//                 ФАЙЛИ .ir (Flipper / Bruce) З SD
// ============================================================
static const char *const IR_DIRS[] = {"/DeviceAnalyzer/ir", "/infrared", "/Infrared", "/IR", "/ir", "/BruceIR", "/irdb"};

struct Rd {  // буферизоване читання відкритого sdRead-файлу
  uint8_t b[512];
  int n = 0, i = 0;
  uint32_t base = 0;
  void reset(uint32_t p) { base = p; n = i = 0; }
  int get() {
    if (i >= n) {
      base += n;
      n = sdReadBuf(b, sizeof(b));
      i = 0;
      if (n <= 0) { n = 0; return -1; }
    }
    return b[i++];
  }
  uint32_t pos() const { return base + i; }
};
static Rd rd;

struct IrSig {
  char name[28];
  bool raw;
  int8_t proto;
  uint32_t addr, cmd, freq;
  float duty;
  uint32_t pos;  // зсув рядка "name:"
};

static uint32_t hexLE(const char *s) {  // "07 00 00 00" -> 0x07
  uint32_t v = 0;
  int sh = 0;
  while (*s && sh < 32) {
    while (*s == ' ') s++;
    if (!isxdigit((unsigned char)*s)) break;
    v |= (uint32_t)strtoul(s, (char **)&s, 16) << sh;
    sh += 8;
  }
  return v;
}

// читає наступний сигнал; wantData — заповнити pul сирими даними
// повертає false в кінці файлу
static bool pendName = false;
static char pendBuf[28];
static uint32_t pendPos = 0;
static bool nextSig(IrSig &s, bool wantData) {
  char line[96];
  bool have = false;
  memset(&s, 0, sizeof(s));
  s.proto = -1;
  s.freq = 38000;
  s.duty = 0.33f;
  if (wantData) pul.clear();
  if (pendName) {
    strlcpy(s.name, pendBuf, sizeof(s.name));
    s.pos = pendPos;
    pendName = false;
    have = true;
  }
  while (true) {
    uint32_t lp = rd.pos();
    // ключ до двокрапки
    int c, n = 0;
    while ((c = rd.get()) >= 0 && c != ':' && c != '\n' && n < 20) line[n++] = tolower(c);
    if (c < 0) return have;
    line[n] = 0;
    if (c == '\n') continue;
    if (c != ':') {  // занадто довгий ключ — пропустити рядок
      while ((c = rd.get()) >= 0 && c != '\n') {}
      continue;
    }
    const char *k = line;
    while (*k == ' ') k++;
    if (strcmp(k, "data") == 0 && have && s.raw) {
      // числа просто з потоку (рядок може мати тисячі значень)
      uint32_t v = 0;
      bool inNum = false;
      while ((c = rd.get()) >= 0 && c != '\n') {
        if (c >= '0' && c <= '9') { v = v * 10 + (c - '0'); inNum = true; }
        else if (inNum) {
          if (wantData) put(!(pul.size() & 1), v);  // парний індекс — мітка
          v = 0;
          inNum = false;
        }
      }
      if (inNum && wantData) put(!(pul.size() & 1), v);
      continue;
    }
    // значення
    int m = 0;
    char val[64];
    while ((c = rd.get()) >= 0 && c != '\n') {
      if (c == '\r') continue;
      if (m < 63 && !(m == 0 && c == ' ')) val[m++] = c;
    }
    val[m] = 0;
    if (strcmp(k, "name") == 0) {
      if (have) {  // початок наступного сигналу
        strlcpy(pendBuf, val, sizeof(pendBuf));
        pendPos = lp;
        pendName = true;
        return true;
      }
      strlcpy(s.name, val, sizeof(s.name));
      s.pos = lp;
      have = true;
    } else if (!have) continue;
    else if (strcmp(k, "type") == 0) s.raw = strncasecmp(val, "raw", 3) == 0;
    else if (strcmp(k, "protocol") == 0) s.proto = protoByName(val);
    else if (strcmp(k, "address") == 0) s.addr = hexLE(val);
    else if (strcmp(k, "command") == 0) s.cmd = hexLE(val);
    else if (strcmp(k, "frequency") == 0) s.freq = atoi(val);
    else if (strcmp(k, "duty_cycle") == 0) s.duty = atof(val);
    if (c < 0) return have;
  }
}
static void rdOpen(const String &path) {
  sdReadOpen(path);
  rd.reset(0);
  pendName = false;
}
static void rdSeek(uint32_t p) {
  sdReadSeek(p);
  rd.reset(p);
  pendName = false;
}
// нормалізоване ім'я сигналу -> клавіша (для універсального режиму)
static int sigKey(const char *name) {
  char n[28];
  int j = 0;
  for (int i = 0; name[i] && j < 27; i++) n[j++] = (name[i] == ' ' || name[i] == '-') ? '_' : tolower(name[i]);
  n[j] = 0;
  if (!strcmp(n, "power") || !strcmp(n, "pwr") || !strcmp(n, "power_on_off") || !strcmp(n, "off") || !strcmp(n, "power_off")) return K_POWER;
  if (!strcmp(n, "vol_up") || !strcmp(n, "volume_up") || !strcmp(n, "vol+")) return K_VOLUP;
  if (!strcmp(n, "vol_dn") || !strcmp(n, "vol_down") || !strcmp(n, "volume_down") || !strcmp(n, "vol-")) return K_VOLDN;
  if (!strcmp(n, "mute")) return K_MUTE;
  if (!strcmp(n, "ch_next") || !strcmp(n, "ch_up") || !strcmp(n, "ch+") || !strcmp(n, "channel_up")) return K_CHUP;
  if (!strcmp(n, "ch_prev") || !strcmp(n, "ch_down") || !strcmp(n, "ch-") || !strcmp(n, "channel_down")) return K_CHDN;
  if (!strcmp(n, "source") || !strcmp(n, "input")) return K_INPUT;
  return -1;
}
static bool sendSig(const IrSig &s) {
  if (s.raw) return pul.size() > 1 && sendRawPul(s.freq, s.duty);
  if (s.proto < 0) return false;
  return sendParsed(s.proto, s.addr, s.cmd);
}

// ---- завантаження універсальної бази Flipper (на SD, по WiFi) ----
static bool downloadLib(String &msg) {
  if (!sdOk) { msg = "No SD card"; return false; }
  if (WiFi.status() != WL_CONNECTED) { msg = "Connect to WiFi first"; return false; }
  const char *files[] = {"tv", "audio", "projector", "ac"};
  int got = 0;
  // TLS потребує ~40 КБ: на час завантаження вимикаємо сніфер і ARP
  snifferEnable(false);
  arpStop();
  delay(300);
  // екранний буфер (65 КБ) звільняємо, прогрес малюємо прямо на дисплей
  canvas.deleteSprite();
  auto &D = M5Cardputer.Display;
  D.fillScreen(C_BG);
  D.setFont(&fonts::Font2);
  D.setTextDatum(middle_center);
  D.setTextColor(C_ACCENT2, C_BG);
  D.drawString("DOWNLOAD IR LIBRARY", W / 2, 20);
  D.setTextColor(C_DIM, C_BG);
  D.setFont(&fonts::Font0);
  D.drawString("Flipper Zero universal remotes -> SD", W / 2, 38);
  int row = 0;
  for (auto f : files) {
    D.setFont(&fonts::Font2);
    D.setTextDatum(middle_left);
    D.setTextColor(C_TEXT, C_BG);
    D.drawString(String(f) + ".ir", 40, 60 + row * 16);
    WiFiClientSecure cl;
    cl.setInsecure();
    HTTPClient http;
    String url = String("https://raw.githubusercontent.com/flipperdevices/flipperzero-firmware/dev/applications/main/"
                        "infrared/resources/infrared/assets/") + f + ".ir";
    if (!http.begin(cl, url)) continue;
    int code = http.GET();
    if (code == 200) {
      String path = String(APP_DIR) + "/ir/universal/" + f + ".ir";
      if (sdStreamOpen(path)) {
        WiFiClient *st = http.getStreamPtr();
        int left = http.getSize();
        uint8_t buf[1024];
        uint32_t t0 = millis();
        while (http.connected() && (left > 0 || left == -1) && millis() - t0 < 60000) {
          int a = st->available();
          if (!a) { delay(5); continue; }
          int r = st->readBytes(buf, min(a, (int)sizeof(buf)));
          if (r <= 0) break;
          sdStreamWrite(buf, r);
          if (left > 0) left -= r;
        }
        sdStreamClose();
        if (left <= 0) got++;
        else code = -2;
      }
    }
    char eb[100] = "";
    if (code < 0) cl.lastError(eb, sizeof(eb));
    Serial.printf("IR lib %s: HTTP %d heap=%u %s\n", f, code, (unsigned)ESP.getFreeHeap(), eb);
    http.end();
    D.setTextDatum(middle_right);
    D.setTextColor(code == 200 ? C_GOOD : C_BAD, C_BG);
    D.drawString(code == 200 ? "OK" : "fail " + String(code), 200, 60 + row * 16);
    row++;
  }
  canvas.createSprite(W, H);
  if (WiFi.status() == WL_CONNECTED) snifferEnable(true);
  msg = String(got) + "/4 files saved to ir/universal";
  logEvent(EV_INFO, "IR", "Downloaded Flipper IR library: %d/4 files", got);
  return got > 0;
}

// ---- екран файлів ----
static std::vector<String> irFiles;
struct SigMeta {
  char name[24];
  int8_t proto;
  bool raw;
  uint8_t khz;
  uint32_t pos;
};
static std::vector<SigMeta> sigs;
static int fSel = 0, fTop = 0, sSel = 0, sTop = 0;
static int8_t fMode = 0;  // 0 файли, 1 сигнали
static String fCur;

static void scanIrFiles() {
  irFiles.clear();
  if (!sdOk) sdInit();
  for (auto d : IR_DIRS) sdListFiles(d, ".ir", irFiles);
  std::sort(irFiles.begin(), irFiles.end(), [](const String &a, const String &b) { return a.compareTo(b) < 0; });
}
void irFilesEnter() {
  fMode = 0;
  scanIrFiles();
  fSel = constrain(fSel, 0, max(0, (int)irFiles.size() - 1));
}
static void openIrFile(const String &p) {
  sigs.clear();
  rdOpen(p);
  IrSig s;
  sigs.reserve(64);
  while (sigs.size() < 500 && nextSig(s, false)) {
    SigMeta m;
    strlcpy(m.name, s.name, sizeof(m.name));
    m.proto = s.proto;
    m.raw = s.raw;
    m.khz = s.freq / 1000;
    m.pos = s.pos;
    sigs.push_back(m);
  }
  sdReadClose();
  fCur = p;
  fMode = 1;
  sSel = sTop = 0;
  Serial.printf("IR file %s: %u signals\n", p.c_str(), (unsigned)sigs.size());
}
static bool sendSigAt(int i) {
  if (i < 0 || i >= (int)sigs.size()) return false;
  rdOpen(fCur);
  rdSeek(sigs[i].pos);
  IrSig s;
  bool ok = nextSig(s, true) && sendSig(s);
  sdReadClose();
  lastTx = String(s.name) + " " + (s.raw ? "RAW" : s.proto >= 0 ? PROTO_NAME[s.proto] : "?");
  lastTxMs = millis();
  if (!ok) toast("Cannot send: " + String(s.proto < 0 && !s.raw ? "unknown protocol" : "error"), C_BAD);
  return ok;
}

// ============================================================
//         ЕКРАН: УНІВЕРСАЛЬНИЙ (усі коди для однієї клавіші)
// ============================================================
static const uint8_t UNI_KEYS[] = {K_POWER, K_MUTE, K_VOLUP, K_VOLDN, K_CHUP, K_CHDN, K_INPUT};
static const char *const UNI_NAME[] = {"POWER", "MUTE", "VOL +", "VOL -", "CH +", "CH -", "INPUT"};
static int uSel = 0;
static bool uRun = false;
static std::vector<uint16_t> uList;  // коди з вбудованої бази
static int uPos = 0, uTotal = 0, uSent = 0;
static uint32_t uLast = 0;
static String uSdFile, uNow;
static bool uSdPhase = false, uSdOpen = false;
static String uFilterName;

static String findUniversalTv() {
  String p = String(APP_DIR) + "/ir/universal/tv.ir";
  if (sdExists(p)) return p;
  std::vector<String> all;
  for (auto d : IR_DIRS) sdListFiles(d, ".ir", all);
  for (auto &f : all) {
    String l = f;
    l.toLowerCase();
    if (l.endsWith("/tv.ir")) return f;
  }
  return "";
}

static void uniStart(int k, const String &sdFile, const String &onlyName) {
  uList.clear();
  uFilterName = onlyName;
  if (onlyName.length() == 0) {
    if (k == K_POWER) for (int i = 0; i < IRDB_NPOWER; i++) uList.push_back(IRDB_POWER[i]);
    else
      for (int s = 0; s < IRDB_NSETS; s++) {
        uint16_t c = IRDB_SETS[s].key[k];
        if (c != NA && std::find(uList.begin(), uList.end(), c) == uList.end()) uList.push_back(c);
      }
  }
  uSdFile = sdFile;
  uTotal = uList.size();
  uPos = uSent = 0;
  uSdPhase = uList.empty();
  uSdOpen = false;
  uRun = true;
  uLast = 0;
}
static void uniStop() {
  uRun = false;
  if (uSdOpen) { sdReadClose(); uSdOpen = false; }
}

void irUniEnter() {
  uniStop();
  uSdFile = "";
}

void irUniTick() {
  if (!uRun || (scr != S_IRUNI && scr != S_IRFILES)) return;
  if (millis() - uLast < 280) return;
  uLast = millis();
  int k = UNI_KEYS[uSel];
  if (!uSdPhase) {
    if (uPos < (int)uList.size()) {
      sendDb(uList[uPos]);
      uNow = codeDesc(uList[uPos]);
      uPos++;
      uSent++;
      lastTxMs = millis();
      return;
    }
    uSdPhase = true;
  }
  if (!uSdFile.length()) { uniStop(); toast("Done: " + String(uSent) + " codes sent", C_GOOD); return; }
  if (!uSdOpen) { rdOpen(uSdFile); uSdOpen = true; }
  IrSig s;
  while (nextSig(s, true)) {
    bool match = uFilterName.length() ? uFilterName.equalsIgnoreCase(s.name) : sigKey(s.name) == k;
    if (!match) continue;
    // файл лишається відкритим: наступний тік продовжить з цього місця
    sendSig(s);
    uNow = String(s.name) + " " + (s.raw ? "RAW" : s.proto >= 0 ? PROTO_NAME[s.proto] : "?");
    uSent++;
    lastTxMs = millis();
    return;
  }
  uniStop();
  toast("Done: " + String(uSent) + " codes sent", C_GOOD);
}

void drawIRUni() {
  drawHeader("UNIVERSAL REMOTE");
  if (!uRun) {
    canvas.setFont(&fonts::Font0);
    for (int i = 0; i < (int)sizeof(UNI_KEYS); i++) {
      int x = 4 + (i % 4) * 59, y = 18 + (i / 4) * 22;
      bool sel = i == uSel;
      canvas.fillRoundRect(x, y, 55, 19, 6, sel ? (i == 0 ? C_BAD : C_ACCENT) : C_PANEL2);
      canvas.setTextDatum(middle_center);
      canvas.setTextColor(sel ? C_BG : C_TEXT);
      canvas.drawString(UNI_NAME[i], x + 27, y + 10);
    }
    canvas.setTextDatum(top_left);
    canvas.setTextColor(C_DIM);
    static int cacheSel = -1, n = 0;
    if (cacheSel != uSel) {
      cacheSel = uSel;
      if (UNI_KEYS[uSel] == K_POWER) n = IRDB_NPOWER;
      else {
        std::vector<uint16_t> t;
        for (int s = 0; s < IRDB_NSETS; s++) {
          uint16_t c = IRDB_SETS[s].key[UNI_KEYS[uSel]];
          if (c != NA && std::find(t.begin(), t.end(), c) == t.end()) t.push_back(c);
        }
        n = t.size();
      }
    }
    canvas.drawString("Sends every known code for this key:", 4, 66);
    canvas.setTextColor(C_TEXT);
    canvas.drawString(String(n) + " built-in codes" + (uSdFile.length() ? " + SD " + uSdFile.substring(uSdFile.lastIndexOf('/') + 1) : ""), 4, 78);
    canvas.setTextColor(C_DIM);
    if (!uSdFile.length()) canvas.drawString("More: put Flipper tv.ir on SD (SD files: U)", 4, 92);
    else canvas.drawString("Works on most TVs, ~3-4 codes per second", 4, 92);
    drawHint("arrows:key Enter:start `:back");
    return;
  }
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextColor(C_ACCENT2);
  canvas.drawString(uFilterName.length() ? fit(uFilterName, 200) : String(UNI_NAME[uSel]), W / 2, 34);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_TEXT);
  canvas.drawString(fit(uNow, 230), W / 2, 58);
  canvas.setTextColor(C_DIM);
  canvas.drawString(uSdPhase ? String("SD: ") + uSdFile.substring(uSdFile.lastIndexOf('/') + 1) + "  sent " + String(uSent)
                             : String(uPos) + " / " + String(uTotal) + " built-in",
                    W / 2, 72);
  int bw = uSdPhase ? 200 : (uTotal ? 200 * uPos / uTotal : 0);
  canvas.fillRect(20, 84, 200, 4, C_PANEL2);
  canvas.fillRect(20, 84, bw, 4, C_ACCENT);
  if (millis() - lastTxMs < 200)
    for (int k = 0; k < 3; k++) canvas.fillArc(W / 2, 112, 3 + k * 4, 4 + k * 4, 240, 300, C_BAD);
  drawHint("Enter/`:stop (device reacted)");
}

void irUniInput(const Input &in) {
  if (uRun) {
    if (in.enter || in.back) {
      uniStop();
      toast("Stopped at: " + uNow, C_GOOD, 3000);
      logEvent(EV_INFO, "IR", "Universal %s stopped at %s", UNI_NAME[uSel], uNow.c_str());
    }
    return;
  }
  if (in.back) { go(S_MENU); return; }
  const int n = sizeof(UNI_KEYS);
  if (in.left) uSel = (uSel + n - 1) % n;
  if (in.right) uSel = (uSel + 1) % n;
  if (in.up) uSel = (uSel + n - 4) % n;
  if (in.down) uSel = min(n - 1, uSel + 4);
  if (!uSdFile.length() && sdOk) uSdFile = findUniversalTv();
  if (in.enter) uniStart(UNI_KEYS[uSel], uSdFile, "");
}

void drawIRFiles() {
  if (uRun) { drawIRUni(); return; }
  if (fMode == 0) {
    drawHeader("SD .IR FILES");
    if (!sdOk || irFiles.empty()) {
      canvas.setFont(&fonts::Font0);
      canvas.setTextDatum(top_left);
      canvas.setTextColor(sdOk ? C_TEXT : C_BAD);
      canvas.drawString(sdOk ? "No .ir files found." : "No SD card.", 4, 20);
      canvas.setTextColor(C_DIM);
      canvas.drawString("Copy Flipper/Bruce .ir remotes to", 4, 36);
      canvas.setTextColor(C_TEXT);
      canvas.drawString("/DeviceAnalyzer/ir/  or  /infrared/", 4, 48);
      canvas.setTextColor(C_DIM);
      canvas.drawString("e.g. github.com/Lucaslhm/Flipper-IRDB", 4, 62);
      canvas.drawString("or press U to download the Flipper", 4, 80);
      canvas.drawString("universal library (TV, audio, AC) via WiFi.", 4, 92);
      drawHint("U:download R:rescan `:back");
      return;
    }
    const int rows = 7, y0 = HEAD_H + 2, rowH = 15;
    int n = irFiles.size();
    listScroll(fSel, fTop, n, rows);
    for (int r = 0; r < rows && fTop + r < n; r++) {
      int i = fTop + r, y = y0 + r * rowH;
      bool sel = i == fSel;
      if (sel) canvas.fillRoundRect(2, y, 228, rowH - 1, 4, C_PANEL2);
      String p = irFiles[i];
      int sl = p.lastIndexOf('/');
      String nm = p.substring(sl + 1), dir = p.substring(0, sl);
      dir = dir.substring(dir.lastIndexOf('/') + 1);
      canvas.setFont(&fonts::Font0);
      canvas.setTextDatum(middle_left);
      canvas.setTextColor(sel ? C_ACCENT2 : C_TEXT);
      canvas.drawString(fit(nm, 150), 8, y + rowH / 2);
      canvas.setTextDatum(middle_right);
      canvas.setTextColor(C_DIM);
      canvas.drawString(fit(dir, 70), 224, y + rowH / 2);
    }
    drawScrollbar(fTop, rows, n, y0, rows * rowH);
    drawHint("Enter:open U:download R:rescan `:back");
    return;
  }
  String nm = fCur.substring(fCur.lastIndexOf('/') + 1);
  drawHeader(fit(nm, 180).c_str());
  const int rows = 6, y0 = HEAD_H + 2, rowH = 15;
  int n = sigs.size();
  if (!n) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_DIM);
    canvas.drawString("No signals in this file", W / 2, 60);
  }
  listScroll(sSel, sTop, n, rows);
  for (int r = 0; r < rows && sTop + r < n; r++) {
    int i = sTop + r, y = y0 + r * rowH;
    bool sel = i == sSel;
    bool fl = sel && millis() - lastTxMs < 200;
    if (sel) canvas.fillRoundRect(2, y, 228, rowH - 1, 4, fl ? C_ACCENT : C_PANEL2);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(middle_left);
    canvas.setTextColor(fl ? C_BG : sel ? C_ACCENT2 : C_TEXT);
    canvas.drawString(fit(sigs[i].name, 140), 8, y + rowH / 2);
    canvas.setTextDatum(middle_right);
    canvas.setTextColor(fl ? C_BG : C_DIM);
    const SigMeta &s = sigs[i];
    String d = s.raw ? String("RAW ") + String(s.khz) + "k" : s.proto >= 0 ? String(PROTO_NAME[s.proto]) : String("??");
    canvas.drawString(d, 224, y + rowH / 2);
  }
  drawScrollbar(sTop, rows, max(1, n), y0, rows * rowH);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(millis() - lastTxMs < 1500 ? C_GOOD : C_DIM);
  canvas.drawString(lastTx.length() ? fit("TX " + lastTx, 230) : String(n) + " signals" + (n >= 500 ? " (first 500)" : ""), 4, HINT_Y - 11);
  drawHint("Enter:send Tab:send all with this name");
}

void irFilesInput(const Input &in) {
  if (uRun) {
    if (in.enter || in.back) { uniStop(); toast("Stopped at: " + uNow, C_GOOD, 3000); }
    return;
  }
  if (fMode == 1) {
    int n = sigs.size();
    if (in.back) { fMode = 0; sigs.clear(); sigs.shrink_to_fit(); return; }
    if (!n) return;
    if (in.up) sSel = (sSel + n - 1) % n;
    if (in.down) sSel = (sSel + 1) % n;
    if (in.left) sSel = max(0, sSel - 6);
    if (in.right) sSel = min(n - 1, sSel + 6);
    if (in.enter) sendSigAt(sSel);
    if (in.tab) {
      // універсальний режим за ім'ям (напр. усі "Power" у tv.ir)
      uniStart(K_POWER, fCur, sigs[sSel].name);
    }
    return;
  }
  if (in.back) { go(S_MENU); return; }
  if (key(in, 'r')) { scanIrFiles(); toast(String(irFiles.size()) + " files"); return; }
  if (key(in, 'u')) {
    String msg;
    bool ok = downloadLib(msg);
    toast(msg, ok ? C_GOOD : C_BAD, 3000);
    scanIrFiles();
    return;
  }
  int n = irFiles.size();
  if (!n) return;
  if (in.up) fSel = (fSel + n - 1) % n;
  if (in.down) fSel = (fSel + 1) % n;
  if (in.left) fSel = max(0, fSel - 7);
  if (in.right) fSel = min(n - 1, fSel + 7);
  if (in.enter) openIrFile(irFiles[fSel]);
}

// ============================================================
//                  ЕКРАН: СВІЙ КОД / ПОШУК КОДУ
// ============================================================
static uint8_t cProto = P_NEC;
static uint32_t cAddr = 0, cCmd = 0;
static int cField = 0;  // 0 протокол, 1 адреса, 2 команда
static bool scanRun = false;
static uint32_t scanLast = 0;
static String hexIn;

static uint32_t addrMax(uint8_t p) {
  switch (p) {
    case P_NEC: case P_SAMSUNG: case P_RC6: case P_SIRC15: case P_PIONEER: return 0xFF;
    case P_NECX: return 0xFFFF;
    case P_NEC42: case P_SIRC20: return 0x1FFF;
    case P_NEC42X: return 0x3FFFFFF;
    case P_SIRC: case P_RC5: case P_RC5X: return 0x1F;
    case P_RCA: return 0xF;
    case P_KASEIKYO: return 0x3FFFFFF;
    default: return 0xFF;
  }
}
static uint32_t cmdMax(uint8_t p) {
  switch (p) {
    case P_SIRC: case P_SIRC15: case P_SIRC20: case P_RC5: return 0x7F;
    case P_RC5X: return 0x3F;
    case P_NECX: case P_NEC42X: return 0xFFFF;
    case P_KASEIKYO: return 0x3FF;
    default: return 0xFF;
  }
}
// NECext: при скануванні старший байт = інверсія молодшого (як у більшості пультів)
static uint32_t scanCmd(uint32_t c) {
  if (cProto == P_NECX || cProto == P_NEC42X) return (c & 0xFF) | ((~c & 0xFF) << 8);
  return c;
}

void irCustomTick() {
  if (scr != S_IRCUSTOM || !scanRun) return;
  if (millis() - scanLast < 700) return;
  scanLast = millis();
  sendParsed(cProto, cAddr, scanCmd(cCmd));
  lastTxMs = millis();
  uint32_t mx = (cProto == P_NECX || cProto == P_NEC42X) ? 0xFF : cmdMax(cProto);
  if ((cCmd & 0xFF) >= mx) { scanRun = false; toast("Scan finished", C_WARN); }
  else cCmd = (cCmd & 0xFF) + 1;
}

void drawIRCustom() {
  drawHeader("IR CODE / SCAN");
  const char *labels[3] = {"Protocol", "Address", "Command"};
  char vals[3][16];
  snprintf(vals[0], 16, "%s", PROTO_NAME[cProto]);
  snprintf(vals[1], 16, "0x%02lX", (unsigned long)cAddr);
  snprintf(vals[2], 16, "0x%02lX", (unsigned long)(scanRun ? scanCmd(cCmd) : cCmd));
  for (int i = 0; i < 3; i++) {
    int y = 17 + i * 21;
    bool sel = cField == i;
    canvas.fillRoundRect(2, y, 150, 19, 5, sel ? C_PANEL2 : C_PANEL);
    if (sel) canvas.drawRoundRect(2, y, 150, 19, 5, C_ACCENT);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(middle_left);
    canvas.setTextColor(C_DIM);
    canvas.drawString(labels[i], 8, y + 10);
    canvas.setFont(&fonts::Font2);
    canvas.setTextDatum(middle_right);
    canvas.setTextColor(sel ? C_ACCENT2 : C_TEXT);
    String v = vals[i];
    if (sel && i > 0 && hexIn.length()) v = "0x" + hexIn + "_";
    canvas.drawString(v, 146, y + 10);
  }
  bool tx = millis() - lastTxMs < 300;
  canvas.fillCircle(194, 42, 24, scanRun ? C_WARN : tx ? C_TEXT : C_BAD);
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::Font2);
  canvas.setTextColor(tx ? C_BAD : C_BG);
  canvas.drawString(scanRun ? "SCAN" : "SEND", 194, 42);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString(String(PROTO_KHZ[cProto]) + " kHz", 194, 74);
  canvas.setTextDatum(top_left);
  if (scanRun) {
    canvas.setTextColor(C_WARN);
    canvas.drawString("Scanning commands... watch the device,", 4, 84);
    canvas.drawString("press Enter when it reacts.", 4, 94);
    uint32_t mx = (cProto == P_NECX || cProto == P_NEC42X) ? 0xFF : cmdMax(cProto);
    canvas.fillRect(4, 106, 232 * (cCmd & 0xFF) / (mx + 1), 3, C_WARN);
  } else {
    canvas.setTextColor(C_DIM);
    canvas.drawString("Same address/command as Flipper .ir", 4, 84);
    canvas.drawString("files. Type hex, ,/ to step value.", 4, 94);
    canvas.drawString("Tab scans all commands for this addr.", 4, 104);
  }
  drawHint(scanRun ? "Enter:stop here `:stop" : ";.:field ,/:value Enter:send Tab:scan");
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c = tolower(c);
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

void irCustomInput(const Input &in) {
  if (scanRun) {
    if (in.enter || in.back) {
      scanRun = false;
      if ((cCmd & 0xFF) > 0) cCmd--;  // останній відправлений
      cCmd = scanCmd(cCmd);
      toast("Stopped at cmd 0x" + String(cCmd, HEX) + " - Enter resends", C_GOOD, 2500);
    }
    return;
  }
  if (in.back) { go(S_MENU); return; }
  if (in.up) { cField = (cField + 2) % 3; hexIn = ""; }
  if (in.down) { cField = (cField + 1) % 3; hexIn = ""; }
  int dir = in.left ? -1 : in.right ? 1 : 0;
  if (dir) {
    hexIn = "";
    if (cField == 0) {
      cProto = (cProto + P_COUNT + dir) % P_COUNT;
      cAddr = min(cAddr, addrMax(cProto));
      cCmd = min(cCmd, cmdMax(cProto));
    } else if (cField == 1) cAddr = (uint32_t)constrain((int64_t)cAddr + dir, 0, (int64_t)addrMax(cProto));
    else cCmd = (uint32_t)constrain((int64_t)cCmd + dir, 0, (int64_t)cmdMax(cProto));
  }
  if (cField > 0) {
    for (char c : in.text) {
      int v = hexVal(c);
      if (v < 0) continue;
      hexIn += (char)toupper(c);
      uint32_t val = strtoul(hexIn.c_str(), nullptr, 16);
      uint32_t mx = cField == 1 ? addrMax(cProto) : cmdMax(cProto);
      if (val > mx || hexIn.length() > 8) { hexIn = String((char)toupper(c)); val = v; }
      if (cField == 1) cAddr = val;
      else cCmd = val;
    }
    if (in.del && hexIn.length()) {
      hexIn.remove(hexIn.length() - 1);
      uint32_t val = hexIn.length() ? strtoul(hexIn.c_str(), nullptr, 16) : 0;
      if (cField == 1) cAddr = val;
      else cCmd = val;
    }
  }
  if (in.enter) {
    hexIn = "";
    sendParsed(cProto, cAddr, cCmd);
    lastTxMs = millis();
  }
  if (in.tab) {
    hexIn = "";
    cCmd &= 0xFF;
    scanRun = true;
    scanLast = 0;
    toast("Scanning from 0x" + String(cCmd, HEX));
  }
}

// ---------------- самоперевірка (лише -DHW_DIAG) ----------------
// вимірює реальну частоту несучої на G44 (той самий пін читається як вхід)
#ifdef HW_DIAG
struct DiagCtx { volatile uint32_t e, eMark; volatile int64_t f, l; volatile bool d; };
static DiagCtx dctx;
static void diagTask(void *) {
  int last = gpio_get_level((gpio_num_t)IR_PIN);
  int64_t t0 = 0;
  uint32_t ms0 = millis();
  while (millis() - ms0 < 150) {
    int v = gpio_get_level((gpio_num_t)IR_PIN);
    if (v != last) {
      last = v;
      int64_t t = esp_timer_get_time();
      if (!dctx.f) { dctx.f = t; t0 = t; }
      dctx.e++;
      if (t - t0 < 19500) dctx.eMark++;
      dctx.l = t;
    }
  }
  dctx.d = true;
  vTaskDelete(nullptr);
}
static void measure(const char *name, void (*fire)()) {
  gpio_input_enable((gpio_num_t)IR_PIN);
  memset((void *)&dctx, 0, sizeof(dctx));
  xTaskCreatePinnedToCore(diagTask, "irt", 4096, nullptr, 5, nullptr, 0);
  delay(10);
  fire();
  while (!dctx.d) delay(5);
  float dur = (dctx.l - dctx.f) / 1e6f;
  Serial.printf("IR selftest %-22s edges=%lu inMark=%lu span=%.2fms\n", name, (unsigned long)dctx.e,
                (unsigned long)dctx.eMark, dur * 1000);
}
void irSelfTest() {
  measure("38k NEC-like 20ms", [] { pul.clear(); mark(20000); space(1000); txSend(38000, 0.33f); });
  float f = dctx.l > dctx.f ? dctx.eMark / 2.0f / ((dctx.l - dctx.f) / 1e6f) : 0;
  Serial.printf("IR selftest carrier ~%.0f Hz (want 38000), pulses in mark=%lu\n", f, (unsigned long)dctx.eMark / 2);
}
#endif
