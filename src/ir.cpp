// Інфрачервоний пульт: передавач на G44, модуляція через RMT.
// Протоколи: NEC / NEC-ext, Samsung32, Sony SIRC 12/15/20, Philips RC5 / RC6, Panasonic (Kaseikyo).
#include "app.h"

static const int IR_PIN = 44;
enum Proto : uint8_t { P_NEC, P_NECX, P_SAMSUNG, P_SONY12, P_SONY15, P_SONY20, P_RC5, P_RC6, P_KASEIKYO, P_COUNT };
static const char *PROTO_NAME[P_COUNT] = {"NEC", "NEC-ext", "Samsung", "Sony12", "Sony15", "Sony20", "RC5", "RC6", "Panasonic"};
static const uint32_t PROTO_KHZ[P_COUNT] = {38000, 38000, 38000, 40000, 40000, 40000, 36000, 36000, 37000};

// ------------------------- передавач -------------------------
static bool irReady = false;
static uint32_t irFreq = 0;
static rmt_data_t sym[200];
static int symN = 0;
static bool lvl = false;
static uint32_t acc = 0;  // накопичення однакових рівнів (для Manchester)

static void flushPart(bool level, uint32_t us) {
  // одна половинка символу: (level, us); пакуємо по дві
  while (us > 0) {
    uint32_t d = min<uint32_t>(us, 32000);
    us -= d;
    if (symN > 0 && sym[symN - 1].duration1 == 0) {
      sym[symN - 1].duration1 = d;
      sym[symN - 1].level1 = level;
    } else if (symN < 200) {
      sym[symN].duration0 = d;
      sym[symN].level0 = level;
      sym[symN].duration1 = 0;
      sym[symN].level1 = 0;
      symN++;
    }
  }
}
static void put(bool level, uint32_t us) {
  if (acc && level == lvl) { acc += us; return; }
  if (acc) flushPart(lvl, acc);
  lvl = level;
  acc = us;
}
static void mark(uint32_t us) { put(true, us); }
static void space(uint32_t us) { put(false, us); }
static void begin() { symN = 0; acc = 0; lvl = false; }
static bool txSend(uint32_t freq) {
  if (acc) { flushPart(lvl, acc); acc = 0; }
  if (symN && sym[symN - 1].duration1 == 0) { sym[symN - 1].duration1 = 1; sym[symN - 1].level1 = 0; }
  if (!irReady) {
    irReady = rmtInit(IR_PIN, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 1000000);
    rmtSetEOT(IR_PIN, 0);
    irFreq = 0;
    if (!irReady) { Serial.println("IR: rmtInit failed"); return false; }
  }
  if (freq != irFreq) { rmtSetCarrier(IR_PIN, true, true, freq, 0.33f); irFreq = freq; }
  bool ok = rmtWrite(IR_PIN, sym, symN, 300);
  return ok;
}

static void bitsLSB(uint32_t v, int n, uint16_t hm, uint16_t z, uint16_t o) {
  for (int i = 0; i < n; i++) { mark(hm); space((v >> i) & 1 ? o : z); }
}

static uint8_t rc5Toggle = 0, rc6Toggle = 0;

// повертає true, якщо щось відправлено
static bool irSend(uint8_t proto, uint16_t addr, uint16_t cmd) {
  begin();
  switch (proto) {
    case P_NEC:
    case P_NECX:
    case P_SAMSUNG: {
      if (proto == P_SAMSUNG) { mark(4500); space(4500); }
      else { mark(9000); space(4500); }
      uint8_t a0 = addr & 0xFF;
      uint8_t a1 = proto == P_NEC ? (uint8_t)~a0 : proto == P_SAMSUNG ? a0 : (uint8_t)(addr >> 8);
      bitsLSB(a0, 8, 560, 560, 1690);
      bitsLSB(a1, 8, 560, 560, 1690);
      bitsLSB(cmd & 0xFF, 8, 560, 560, 1690);
      bitsLSB((uint8_t)~cmd, 8, 560, 560, 1690);
      mark(560);
      space(30000);
      break;
    }
    case P_SONY12:
    case P_SONY15:
    case P_SONY20: {
      int ab = proto == P_SONY12 ? 5 : proto == P_SONY15 ? 8 : 13;
      for (int rep = 0; rep < 3; rep++) {
        int len = 2400 + 600;
        mark(2400);
        space(600);
        for (int i = 0; i < 7; i++) { int m = (cmd >> i) & 1 ? 1200 : 600; mark(m); space(600); len += m + 600; }
        for (int i = 0; i < ab; i++) { int m = (addr >> i) & 1 ? 1200 : 600; mark(m); space(600); len += m + 600; }
        space(45000 - len);
      }
      break;
    }
    case P_RC5: {
      rc5Toggle ^= 1;
      uint16_t f = ((cmd & 0x40) ? 0 : 1);
      uint32_t frame = (1u << 13) | (f << 12) | (rc5Toggle << 11) | ((addr & 0x1F) << 6) | (cmd & 0x3F);
      for (int i = 13; i >= 0; i--) {
        if ((frame >> i) & 1) { space(889); mark(889); }
        else { mark(889); space(889); }
      }
      space(30000);
      break;
    }
    case P_RC6: {
      rc6Toggle ^= 1;
      mark(2666);
      space(889);
      mark(444); space(444);                                   // старт-біт 1
      for (int i = 0; i < 3; i++) { space(444); mark(444); }  // режим 000
      if (rc6Toggle) { mark(889); space(889); } else { space(889); mark(889); }
      uint16_t v = ((addr & 0xFF) << 8) | (cmd & 0xFF);
      for (int i = 15; i >= 0; i--) {
        if ((v >> i) & 1) { mark(444); space(444); }
        else { space(444); mark(444); }
      }
      space(30000);
      break;
    }
    case P_KASEIKYO: {
      // Panasonic: виробник 0x2002, пристрій = addr, далі cmd і контрольна сума
      uint8_t b[6] = {0x02, 0x20, (uint8_t)(addr & 0xFF), (uint8_t)(addr >> 8), (uint8_t)cmd, 0};
      b[5] = b[2] ^ b[3] ^ b[4];
      mark(3456);
      space(1728);
      for (int k = 0; k < 6; k++) bitsLSB(b[k], 8, 432, 432, 1296);
      mark(432);
      space(30000);
      break;
    }
    default: return false;
  }
  bool ok = txSend(PROTO_KHZ[proto]);
  Serial.printf("  ir| %s addr=0x%X cmd=0x%X symbols=%d %s\n", PROTO_NAME[proto], addr, cmd, symN, ok ? "sent" : "FAILED");
  return ok;
}

// ------------------------- бази пультів -------------------------
enum IrKey : uint8_t {
  K_POWER, K_VOLUP, K_VOLDN, K_MUTE, K_CHUP, K_CHDN, K_INPUT, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_MENU, K_HOME,
  K_BACK, K_D0, K_D1, K_D2, K_D3, K_D4, K_D5, K_D6, K_D7, K_D8, K_D9, K_COUNT
};
static const char *KEY_NAME[K_COUNT] = {"POWER", "VOL+", "VOL-", "MUTE", "CH+", "CH-", "INPUT", "UP", "DOWN",
                                        "LEFT", "RIGHT", "OK", "MENU", "HOME", "BACK", "0", "1", "2", "3", "4",
                                        "5", "6", "7", "8", "9"};
#define NA 0xFFFF
struct Brand { const char *name; uint8_t proto; uint16_t addr; uint16_t code[K_COUNT]; };
static const Brand BRANDS[] = {
  {"Samsung", P_SAMSUNG, 0x07,
   {0x02, 0x07, 0x0B, 0x0F, 0x12, 0x10, 0x01, 0x60, 0x61, 0x65, 0x62, 0x68, 0x1A, 0x79, 0x58,
    0x11, 0x04, 0x05, 0x06, 0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E}},
  {"LG", P_NEC, 0x04,
   {0x08, 0x02, 0x03, 0x09, 0x00, 0x01, 0x0B, 0x40, 0x41, 0x07, 0x06, 0x44, 0x43, 0x7C, 0x28,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19}},
  {"Sony", P_SONY12, 0x01,
   {21, 18, 19, 20, 16, 17, 37, 116, 117, 52, 51, 101, 96, 96, 35,
    9, 0, 1, 2, 3, 4, 5, 6, 7, 8}},
  {"Philips RC6", P_RC6, 0x00,
   {0x0C, 0x10, 0x11, 0x0D, 0x4C, 0x4D, 0x38, 0x58, 0x59, 0x5A, 0x5B, 0x5C, 0x54, 0x54, 0x0A,
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9}},
  {"Philips RC5", P_RC5, 0x00,
   {0x0C, 0x10, 0x11, 0x0D, 0x20, 0x21, 0x38, 0x50, 0x51, 0x55, 0x56, 0x57, 0x52, 0x52, 0x0A,
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9}},
  {"Panasonic", P_KASEIKYO, 0x0080,
   {0x3D, 0x20, 0x21, 0x32, 0x34, 0x35, 0x05, 0x4A, 0x4B, 0x4E, 0x4F, 0x49, 0x52, 0x52, 0xD4,
    0x19, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18}},
  {"Toshiba", P_NEC, 0x40,
   {0x12, 0x1A, 0x1E, 0x10, 0x1B, 0x1F, 0x0F, NA, NA, NA, NA, NA, NA, NA, NA,
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09}},
};
static const int NBRANDS = sizeof(BRANDS) / sizeof(BRANDS[0]);

static String lastTx;
static uint32_t lastTxMs = 0;
static int flashKey = -1;

static bool sendKey(int brand, int k) {
  const Brand &b = BRANDS[brand];
  uint16_t c = b.code[k];
  if (c == NA) { toast(String(KEY_NAME[k]) + ": no code for " + b.name, C_WARN); return false; }
  bool ok = irSend(b.proto, b.addr, c);
  char buf[48];
  snprintf(buf, sizeof(buf), "%s %s  %s %X:%X", b.name, KEY_NAME[k], PROTO_NAME[b.proto], b.addr, c);
  lastTx = buf;
  lastTxMs = millis();
  flashKey = k;
  if (!ok) toast("IR send failed", C_BAD);
  return ok;
}

// ------------------------- екран: пульт -------------------------
static void irButton(int x, int y, int w, int h, const char *label, const char *keyl, int k, uint16_t col) {
  bool fl = flashKey == k && millis() - lastTxMs < 180;
  canvas.fillRoundRect(x, y, w, h, h / 2, fl ? col : C_PANEL2);
  canvas.drawRoundRect(x, y, w, h, h / 2, fl ? C_TEXT : col);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(fl ? C_BG : C_TEXT);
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

void drawIR() {
  drawHeader("TV REMOTE");
  int br = constrain(cfg.irBrand, 0, NBRANDS - 1);
  uint32_t now = millis();
  // вибір бренду
  canvas.fillRoundRect(2, 15, 116, 15, 7, C_PANEL);
  canvas.setFont(&fonts::Font2);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(C_ACCENT2);
  canvas.drawString(BRANDS[br].name, 60, 23);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString("<", 8, 23);
  canvas.drawString(">", 112, 23);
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
  // гучність / канали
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
  irButton(192, 74, 44, 15, "0-9", nullptr, -2, C_ACCENT);
  if (flashKey >= K_D0 && now - lastTxMs < 400) {
    canvas.fillRoundRect(192, 74, 44, 15, 7, C_ACCENT);
    canvas.setTextColor(C_BG);
    canvas.setTextDatum(middle_center);
    canvas.drawString(KEY_NAME[flashKey], 214, 82);
  }
  // останній сигнал
  canvas.setTextDatum(top_left);
  canvas.setTextColor(now - lastTxMs < 1500 ? C_GOOD : C_DIM);
  canvas.drawString(lastTx.length() ? ("TX " + lastTx).substring(0, 22) : String("point at the TV"), 144, 96);
  // анімація ІЧ-хвиль
  if (now - lastTxMs < 400) {
    for (int k = 0; k < 3; k++) canvas.fillArc(232, 104, 3 + k * 4, 4 + k * 4, 300, 420, C_BAD);
  }
  drawHint("Tab:brand ;.,/:pad =-:vol []:ch P:power");
}

static int digitKey(const Input &in) {
  for (char c : in.text) if (c >= '0' && c <= '9') return K_D0 + (c - '0');
  return -1;
}

void irInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  int br = constrain(cfg.irBrand, 0, NBRANDS - 1);
  if (in.tab) {
    cfg.irBrand = (br + (in.fn ? NBRANDS - 1 : 1)) % NBRANDS;
    saveSettings();
    toast(BRANDS[cfg.irBrand].name);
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
  else k = digitKey(in);
  if (k >= 0) sendKey(br, k);
}

// ------------------------- екран: знайти свій ТВ -------------------------
static bool findRun = false, findPaused = false;
static int findIdx = 0;
static uint32_t findLast = 0;

void irFindEnter() { findRun = false; findPaused = false; findIdx = 0; }

void irFindTick() {
  if (scr != S_IRFIND || !findRun || findPaused) return;
  if (millis() - findLast < 1500) return;
  findLast = millis();
  sendKey(findIdx, K_POWER);
  findIdx = (findIdx + 1) % NBRANDS;
}

void drawIRFind() {
  drawHeader("FIND MY TV");
  canvas.setTextDatum(top_center);
  canvas.setFont(&fonts::Font0);
  if (!findRun) {
    canvas.setTextColor(C_TEXT);
    canvas.drawString("Point the Cardputer at your TV.", W / 2, 22);
    canvas.drawString("It will send POWER for every brand", W / 2, 34);
    canvas.drawString("one by one. When the TV reacts,", W / 2, 46);
    canvas.drawString("press Enter - that brand is saved.", W / 2, 58);
    canvas.setTextColor(C_DIM);
    canvas.drawString(String(NBRANDS) + " brands, ~" + String(NBRANDS * 3 / 2) + " s per round", W / 2, 76);
    canvas.fillRoundRect(70, 92, 100, 20, 10, C_ACCENT);
    canvas.setTextColor(C_BG);
    canvas.setTextDatum(middle_center);
    canvas.setFont(&fonts::Font2);
    canvas.drawString("START", W / 2, 102);
    drawHint("Enter:start `:back");
    return;
  }
  int cur = findPaused ? findIdx : (findIdx + NBRANDS - 1) % NBRANDS;
  canvas.setTextColor(findPaused ? C_GOOD : C_DIM);
  canvas.drawString(findPaused ? "Did the TV react to:" : "Sending POWER as:", W / 2, 20);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextColor(findPaused ? C_GOOD : C_ACCENT2);
  canvas.setTextDatum(middle_center);
  canvas.drawString(BRANDS[cur].name, W / 2, 50);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString(PROTO_NAME[BRANDS[cur].proto], W / 2, 68);
  for (int i = 0; i < NBRANDS; i++) {
    int x = W / 2 - (NBRANDS - 1) * 7 + i * 14;
    canvas.fillCircle(x, 84, i == cur ? 4 : 2, i == cur ? C_ACCENT2 : C_LINE);
  }
  if (!findPaused) {
    float p = (millis() - findLast) / 1500.0f;
    canvas.fillRect(40, 96, (int)(160 * min(1.0f, p)), 3, C_ACCENT);
    for (int k = 0; k < 3; k++)
      if (millis() - lastTxMs < 400) canvas.fillArc(W / 2, 112, 3 + k * 4, 4 + k * 4, 240, 300, C_BAD);
    drawHint("Enter:TV reacted! `:stop");
  } else {
    drawHint("Enter:save ,/:try prev/next P:resend");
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
      findIdx = (findIdx + NBRANDS - 1) % NBRANDS;  // останній відправлений
    }
    return;
  }
  if (in.back) { findPaused = false; return; }
  if (in.left || in.right) {
    findIdx = (findIdx + (in.left ? NBRANDS - 1 : 1)) % NBRANDS;
    sendKey(findIdx, K_POWER);
  }
  if (key(in, 'p')) sendKey(findIdx, K_POWER);
  if (in.enter) {
    cfg.irBrand = findIdx;
    saveSettings();
    findRun = false;
    toast(String("Saved: ") + BRANDS[findIdx].name, C_GOOD);
    go(S_IR);
  }
}

// ------------------------- екран: свій код / пошук коду -------------------------
static uint8_t cProto = P_NEC;
static uint16_t cAddr = 0, cCmd = 0;
static int cField = 0;  // 0 протокол, 1 адреса, 2 команда
static bool scanRun = false;
static uint32_t scanLast = 0;
static String hexIn;

static uint16_t addrMax(uint8_t p) {
  switch (p) {
    case P_NEC: case P_SAMSUNG: case P_RC6: return 0xFF;
    case P_SONY12: case P_RC5: return 0x1F;
    case P_SONY15: return 0xFF;
    case P_SONY20: return 0x1FFF;
    default: return 0xFFFF;
  }
}
static uint16_t cmdMax(uint8_t p) {
  switch (p) {
    case P_SONY12: case P_SONY15: case P_SONY20: return 0x7F;
    case P_RC5: return 0x7F;
    default: return 0xFF;
  }
}

void irCustomTick() {
  if (scr != S_IRCUSTOM || !scanRun) return;
  if (millis() - scanLast < 700) return;
  scanLast = millis();
  irSend(cProto, cAddr, cCmd);
  lastTxMs = millis();
  if (cCmd >= cmdMax(cProto)) { scanRun = false; toast("Scan finished", C_WARN); }
  else cCmd++;
}

void drawIRCustom() {
  drawHeader("IR CODE / SCAN");
  const char *labels[3] = {"Protocol", "Address", "Command"};
  char vals[3][16];
  snprintf(vals[0], 16, "%s", PROTO_NAME[cProto]);
  snprintf(vals[1], 16, "0x%02X", cAddr);
  snprintf(vals[2], 16, "0x%02X", cCmd);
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
  // права частина: кнопка/стан
  bool tx = millis() - lastTxMs < 300;
  canvas.fillCircle(194, 42, 24, scanRun ? C_WARN : tx ? C_TEXT : C_BAD);
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::Font2);
  canvas.setTextColor(tx ? C_BAD : C_BG);
  canvas.drawString(scanRun ? "SCAN" : "SEND", 194, 42);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString(PROTO_KHZ[cProto] / 1000 == 36 ? "36 kHz" : PROTO_KHZ[cProto] / 1000 == 40 ? "40 kHz" : "38 kHz", 194, 74);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_DIM);
  if (scanRun) {
    canvas.setTextColor(C_WARN);
    canvas.drawString("Scanning commands... watch the device,", 4, 84);
    canvas.drawString("press Enter when it reacts.", 4, 94);
    int pct = cCmd * 100 / (cmdMax(cProto) + 1);
    canvas.fillRect(4, 106, 232 * pct / 100, 3, C_WARN);
  } else {
    canvas.drawString("Type hex to edit, ,/ to step value.", 4, 84);
    canvas.drawString("Tab scans all commands for this addr", 4, 94);
    canvas.drawString("(find codes for unknown devices).", 4, 104);
  }
  drawHint(scanRun ? "Enter:stop here ,:step back `:stop" : ";.:field ,/:value Enter:send Tab:scan");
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
      if (cCmd > 0) cCmd--;  // останній відправлений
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
    } else if (cField == 1) cAddr = (uint16_t)constrain((int)cAddr + dir, 0, (int)addrMax(cProto));
    else cCmd = (uint16_t)constrain((int)cCmd + dir, 0, (int)cmdMax(cProto));
  }
  if (cField > 0) {
    for (char c : in.text) {
      int v = hexVal(c);
      if (v < 0) continue;
      hexIn += (char)toupper(c);
      uint32_t val = strtoul(hexIn.c_str(), nullptr, 16);
      uint16_t mx = cField == 1 ? addrMax(cProto) : cmdMax(cProto);
      if (val > mx || hexIn.length() > 4) { hexIn = String((char)toupper(c)); val = v; }
      if (cField == 1) cAddr = val; else cCmd = val;
    }
    if (in.del && hexIn.length()) {
      hexIn.remove(hexIn.length() - 1);
      uint32_t val = hexIn.length() ? strtoul(hexIn.c_str(), nullptr, 16) : 0;
      if (cField == 1) cAddr = val; else cCmd = val;
    }
  }
  if (in.enter) {
    hexIn = "";
    irSend(cProto, cAddr, cCmd);
    lastTxMs = millis();
  }
  if (in.tab) {
    hexIn = "";
    scanRun = true;
    scanLast = 0;
    toast("Scanning from 0x" + String(cCmd, HEX));
  }
}

const char *irBrandName() { return BRANDS[constrain(cfg.irBrand, 0, NBRANDS - 1)].name; }
