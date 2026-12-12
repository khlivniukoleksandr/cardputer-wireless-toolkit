// Екрани пульта: вбудовані бренди, пошук свого ТВ, довільний код
#include "ir.h"

// Екран: пульт
static uint8_t rPage = 0;  // 0 пульт, 1 додаткові клавіші, 2 вибір бренду
static int moreSel = 0, brSel = 0, brTop = 0;
static const uint8_t MORE[] = {K_INFO,  K_GUIDE, K_EXIT,    K_SETTINGS, K_PLAY,  K_PAUSE, K_STOP,  K_REW,
                               K_FF,    K_SUBS,  K_NETFLIX, K_YOUTUBE,  K_RED,   K_GREEN, K_YELLOW, K_BLUE,
                               K_SLEEP, K_INPUT, K_HOME,    K_MENU};
static const int NMORE = sizeof(MORE);

static void irButton(int x, int y, int w, int h, const char *label, const char *keyl, int k, uint16_t col) {
  bool fl = irFlashKey == k && millis() - irLastTxMs < 180;
  bool has = k < 0 || irKeyCode(irCurSet(), k) != IR_NO_CODE;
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
  bool fu = irFlashKey == kUp && now - irLastTxMs < 180, fd = irFlashKey == kDn && now - irLastTxMs < 180;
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
    bool has = irKeyCode(irCurSet(), k) != IR_NO_CODE;
    bool fl = irFlashKey == k && millis() - irLastTxMs < 180;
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
    bool fl = irFlashKey == dk[i] && now - irLastTxMs < 180;
    if (fl) canvas.fillArc(cx, cy, 13, r - 1, -90 + i * 90 - 40, -90 + i * 90 + 40, C_ACCENT);
    float pa = a + PI / 2;
    canvas.fillTriangle(ax + cosf(a) * 5, ay + sinf(a) * 5, ax + cosf(pa) * 5, ay + sinf(pa) * 5,
                        ax - cosf(pa) * 5, ay - sinf(pa) * 5, fl ? C_BG : C_TEXT);
  }
  bool fo = irFlashKey == K_OK && now - irLastTxMs < 180;
  canvas.fillCircle(cx, cy, 12, fo ? C_ACCENT : C_PANEL);
  canvas.drawCircle(cx, cy, 12, C_ACCENT);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(fo ? C_BG : C_TEXT);
  canvas.drawString("OK", cx, cy);
  drawRocker(78, 40, "VOL", K_VOLUP, K_VOLDN, "=", "-");
  drawRocker(110, 40, "CH", K_CHUP, K_CHDN, "]", "[");
  // живлення
  bool fp = irFlashKey == K_POWER && now - irLastTxMs < 250;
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
  if (irFlashKey >= K_D0 && irFlashKey <= K_D9 && now - irLastTxMs < 400) {
    canvas.fillRoundRect(192, 74, 44, 15, 7, C_ACCENT);
    canvas.setTextColor(C_BG);
    canvas.setTextDatum(middle_center);
    canvas.drawString(IRDB_KEY_NAME[irFlashKey], 214, 82);
  }
  canvas.setTextDatum(top_left);
  canvas.setTextColor(now - irLastTxMs < 1500 ? C_GOOD : C_DIM);
  canvas.drawString(irLastTx.length() ? fit(irLastTx, 94) : String("0-9: digits"), 144, 96);
  if (now - irLastTxMs < 400)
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
  int s = irCurSet();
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
    if (in.enter) irSendKey(s, MORE[moreSel]);
    if (key(in, 'p')) irSendKey(s, K_POWER);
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
  if (k >= 0) irSendKey(s, k);
}

// Екран: знайти свій ТВ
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
  irSendDb(IRDB_POWER[findIdx]);
  irLastTxMs = millis();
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
  canvas.drawString(irCodeDesc(IRDB_POWER[cur]) + "   " + String(cur + 1) + "/" + String(IRDB_NPOWER), W / 2, 64);
  int bw = 200 * (cur + 1) / IRDB_NPOWER;
  canvas.fillRect(20, 76, 200, 4, C_PANEL2);
  canvas.fillRect(20, 76, bw, 4, findPaused ? C_GOOD : C_ACCENT);
  if (!findPaused) {
    float p = (millis() - findLast) / (float)FIND_MS;
    canvas.fillRect(20, 84, (int)(200 * min(1.0f, p)), 2, C_LINE);
    if (millis() - irLastTxMs < 400)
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
    irSendDb(IRDB_POWER[findIdx]);
    irLastTxMs = millis();
  }
  if (key(in, 'p')) { irSendDb(IRDB_POWER[findIdx]); irLastTxMs = millis(); }
  if (in.enter) {
    setRemote(setOfPower(findIdx));
    findRun = false;
    logEvent(EV_INFO, "IR", "TV remote set to %s (%s)", irBrandName(), irCodeDesc(IRDB_POWER[findIdx]).c_str());
    toast(String("Remote: ") + irBrandName(), C_GOOD, 2500);
    go(S_IR);
  }
}

// Екран: свій код / пошук коду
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
  irSendCode(cProto, cAddr, scanCmd(cCmd));
  irLastTxMs = millis();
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
  bool tx = millis() - irLastTxMs < 300;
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
    irSendCode(cProto, cAddr, cCmd);
    irLastTxMs = millis();
  }
  if (in.tab) {
    hexIn = "";
    cCmd &= 0xFF;
    scanRun = true;
    scanLast = 0;
    toast("Scanning from 0x" + String(cCmd, HEX));
  }
}
