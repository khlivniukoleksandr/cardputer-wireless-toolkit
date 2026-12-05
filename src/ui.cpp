// Інтерфейс: примітиви малювання, іконки, введення з клавіатури та Serial
#include "app.h"

M5Canvas canvas;

uint16_t lerp565(uint16_t a, uint16_t b, float t) {
  t = constrain(t, 0.0f, 1.0f);
  int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
  int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
  return ((int)(ar + (br - ar) * t) << 11) | ((int)(ag + (bg - ag) * t) << 5) |
         (int)(ab + (bb - ab) * t);
}

// синій (далеко) → бірюзовий → зелений → жовтий → помаранчевий → червоний (поруч)
uint16_t rssiColor(float r) {
  float t = constrain((r + 95.0f) / 55.0f, 0.0f, 1.0f);
  static const uint16_t stops[] = {0x231F, 0x07FF, 0x07E0, 0xFFE0, 0xFC00, 0xF800};
  float p = t * 5.0f;
  int i = min(4, (int)p);
  return lerp565(stops[i], stops[i + 1], p - i);
}

String fit(const String &s, int maxW) {
  if (canvas.textWidth(s) <= maxW) return s;
  String t = s;
  while (t.length() > 1 && canvas.textWidth(t + "..") > maxW) t.remove(t.length() - 1);
  return t + "..";
}

String fmtRate(float bps) {
  if (bps < 1000) return String((int)bps) + "B";
  if (bps < 100000) return String(bps / 1000.0f, 1) + "k";
  if (bps < 1000000) return String((int)(bps / 1000)) + "k";
  return String(bps / 1e6f, 1) + "M";
}

void drawBars(int x, int y, int rssi, uint16_t col) {
  int lvl = rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : rssi >= -85 ? 1 : 0;
  for (int i = 0; i < 4; i++) {
    int h = 3 + i * 2;
    canvas.fillRect(x + i * 4, y + 10 - h, 3, h, i < lvl ? col : C_LINE);
  }
}

void drawHeader(const char *title) {
  canvas.fillRect(0, 0, W, HEAD_H, C_PANEL);
  canvas.drawFastHLine(0, HEAD_H - 1, W, C_ACCENT);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_ACCENT);
  canvas.drawString(title, 4, 3);
  int x = W - 4;
  int bat = M5Cardputer.Power.getBatteryLevel();
  if (bat >= 0 && bat <= 100) {
    x -= 18;
    canvas.drawRect(x, 3, 15, 7, C_DIM);
    canvas.fillRect(x + 15, 5, 2, 3, C_DIM);
    canvas.fillRect(x + 1, 4, 13 * bat / 100, 5, bat > 20 ? C_GOOD : C_BAD);
    x -= 4;
  }
  if (alertCounter) {  // непрочитані тривоги
    x -= 8;
    canvas.fillCircle(x + 3, 6, 3, (millis() / 400) % 2 ? C_BAD : 0x8000);
    x -= 3;
  }
  if (sdOk) { x -= 12; canvas.setTextColor(C_DIM); canvas.drawString("SD", x, 3); x -= 3; }
  bool conn = wifiConnected();
  x -= 16;
  if (airActive) { canvas.setTextColor(C_ACCENT2); canvas.drawString("AIR", x - 2, 3); }
  else if (wifiSuspended()) { canvas.setTextColor(C_ACCENT); canvas.drawString("BLE", x - 2, 3); }
  else if (conn) drawBars(x, 1, WiFi.RSSI(), C_GOOD);
  else { canvas.setTextColor(C_BAD); canvas.drawString("x", x + 5, 3); }
  if (conn && !airActive) {
    canvas.setTextColor(C_DIM);
    canvas.setTextDatum(top_right);
    int maxW = x - 8 - canvas.textWidth(title) - 4;
    if (maxW > 20) canvas.drawString(fit(WiFi.SSID(), maxW), x - 4, 3);
    canvas.setTextDatum(top_left);
  }
}

// формат "K:опис K:опис" — клавіша жовтим, опис сірим
void drawHint(const char *h) {
  canvas.fillRect(0, HINT_Y, W, H - HINT_Y, C_PANEL);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  int x = 3;
  String s = h;
  int i = 0;
  while (i < (int)s.length()) {
    int sp = s.indexOf(' ', i);
    if (sp < 0) sp = s.length();
    String tok = s.substring(i, sp);
    int c = tok.indexOf(':', 1);
    if (c > 0) {
      String k = tok.substring(0, c), d = tok.substring(c + 1);
      canvas.setTextColor(C_KEY);
      canvas.drawString(k, x, HINT_Y + 2);
      x += canvas.textWidth(k) + 1;
      canvas.setTextColor(C_DIM);
      canvas.drawString(d, x, HINT_Y + 2);
      x += canvas.textWidth(d) + 5;
    } else {
      canvas.setTextColor(C_DIM);
      canvas.drawString(tok, x, HINT_Y + 2);
      x += canvas.textWidth(tok) + 5;
    }
    i = sp + 1;
  }
}

void drawScrollbar(int top, int visible, int total, int y0, int h) {
  if (total <= visible) return;
  int sh = max(6, h * visible / total);
  int sy = y0 + (h - sh) * top / max(1, total - visible);
  canvas.fillRect(W - 3, y0, 2, h, C_PANEL2);
  canvas.fillRect(W - 3, sy, 2, sh, C_ACCENT);
}

void drawSpinner(int cx, int cy, int r, uint16_t col) {
  float a = (millis() % 1000) * 0.36f;
  canvas.fillArc(cx, cy, r - 3, r, a, a + 90, col);
  canvas.fillArc(cx, cy, r - 3, r, a + 180, a + 270, lerp565(col, C_BG, 0.5f));
}

void drawSpark(int x, int y, int w, int h, const uint16_t *data, int n, int pos, uint16_t col, uint16_t maxv) {
  if (maxv == 0) {
    for (int i = 0; i < n; i++) maxv = max(maxv, data[i]);
    if (maxv == 0) maxv = 1;
  }
  float bw = (float)w / n;
  for (int i = 0; i < n; i++) {
    uint16_t v = data[(pos + i) % n];
    if (!v) continue;
    int hh = max(1, (int)((float)h * min<uint16_t>(v, maxv) / maxv));
    canvas.fillRect(x + (int)(i * bw), y + h - hh, max(1, (int)bw), hh, col);
  }
}

void drawEmpty(const char *msg, bool spin) {
  if (spin) drawSpinner(W / 2, 56, 16, C_ACCENT);
  canvas.setFont(&fonts::Font2);
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(C_DIM);
  canvas.drawString(msg, W / 2, spin ? 90 : 66);
  canvas.setTextDatum(top_left);
}

void listScroll(int &sel, int &top, int count, int rows) {
  sel = constrain(sel, 0, max(0, count - 1));
  if (sel < top) top = sel;
  if (sel >= top + rows) top = sel - rows + 1;
  top = constrain(top, 0, max(0, count - rows));
}

// ---------- toast ----------
static String toastMsg;
static uint32_t toastUntil = 0;
static uint16_t toastColor = C_ACCENT;
void toast(const String &m, uint16_t col, uint32_t ms) {
  toastMsg = m; toastColor = col; toastUntil = millis() + ms;
}
void drawToast() {
  if (millis() > toastUntil) return;
  canvas.setFont(&fonts::Font2);
  int w = min(232, (int)canvas.textWidth(toastMsg) + 16);
  int x = (W - w) / 2, y = 54;
  canvas.fillRoundRect(x, y, w, 24, 6, C_PANEL2);
  canvas.drawRoundRect(x, y, w, 24, 6, toastColor);
  canvas.drawRoundRect(x + 1, y + 1, w - 2, 22, 5, lerp565(toastColor, C_BG, 0.5f));
  canvas.setTextColor(C_TEXT);
  canvas.setTextDatum(middle_center);
  canvas.drawString(fit(toastMsg, w - 10), W / 2, y + 12);
  canvas.setTextDatum(top_left);
}

void beep(int f, int ms) {
  if (cfg.sound) M5Cardputer.Speaker.tone(f, ms);
}
void alarmBeep() {
  if (!cfg.sound) return;
  M5Cardputer.Speaker.tone(2600, 90);
  delay(110);
  M5Cardputer.Speaker.tone(1900, 90);
  delay(110);
  M5Cardputer.Speaker.tone(2600, 120);
}

// ---------- іконки меню (≈18×18) ----------
void drawMenuIcon(int idx, int cx, int cy, uint16_t c, uint16_t bg) {
  switch (idx) {
    case 0:  // WiFi
      for (int k = 0; k < 3; k++) canvas.fillArc(cx, cy + 6, 3 + k * 4, 4 + k * 4, 225, 315, c);
      canvas.fillCircle(cx, cy + 6, 1, c);
      break;
    case 1:  // Devices
      canvas.drawRoundRect(cx - 9, cy - 6, 12, 9, 1, c);
      canvas.drawFastHLine(cx - 6, cy + 5, 6, c);
      canvas.fillRoundRect(cx + 2, cy - 3, 7, 10, 1, bg);
      canvas.drawRoundRect(cx + 2, cy - 3, 7, 10, 1, c);
      break;
    case 2: {  // Tracker / radar
      canvas.drawCircle(cx, cy, 8, c);
      canvas.drawCircle(cx, cy, 4, c);
      float a = (millis() % 2000) / 2000.0f * 360.0f;
      canvas.fillArc(cx, cy, 0, 8, a - 50, a, lerp565(c, bg, 0.55f));
      canvas.fillCircle(cx + 3, cy - 4, 1, C_BAD);
      break;
    }
    case 3:  // Guard — щит
      canvas.fillTriangle(cx - 7, cy - 2, cx + 7, cy - 2, cx, cy + 9, c);
      canvas.fillRoundRect(cx - 7, cy - 8, 15, 7, 2, c);
      canvas.drawLine(cx - 3, cy, cx - 1, cy + 3, bg);
      canvas.drawLine(cx - 1, cy + 3, cx + 4, cy - 3, bg);
      break;
    case 4:  // Air — антена з хвилями
      canvas.drawLine(cx, cy - 2, cx - 4, cy + 8, c);
      canvas.drawLine(cx, cy - 2, cx + 4, cy + 8, c);
      canvas.fillCircle(cx, cy - 3, 2, c);
      canvas.fillArc(cx, cy - 3, 5, 6, 200, 250, c);
      canvas.fillArc(cx, cy - 3, 5, 6, 290, 340, c);
      canvas.fillArc(cx, cy - 3, 8, 9, 200, 250, c);
      canvas.fillArc(cx, cy - 3, 8, 9, 290, 340, c);
      break;
    case 5:  // Camera finder
      canvas.fillRoundRect(cx - 9, cy - 5, 14, 11, 2, c);
      canvas.fillTriangle(cx + 5, cy, cx + 9, cy - 4, cx + 9, cy + 5, c);
      canvas.fillCircle(cx - 2, cy, 3, bg);
      canvas.fillCircle(cx - 2, cy, 1, c);
      break;
    case 6:  // Diag — пульс
      canvas.drawLine(cx - 9, cy + 1, cx - 4, cy + 1, c);
      canvas.drawLine(cx - 4, cy + 1, cx - 2, cy - 7, c);
      canvas.drawLine(cx - 2, cy - 7, cx + 1, cy + 7, c);
      canvas.drawLine(cx + 1, cy + 7, cx + 3, cy + 1, c);
      canvas.drawLine(cx + 3, cy + 1, cx + 9, cy + 1, c);
      break;
    case 7:  // BLE
    case 8: {  // BLE Guard
      int x = idx == 8 ? cx - 3 : cx;
      canvas.drawLine(x - 4, cy - 4, x + 4, cy + 4, c);
      canvas.drawLine(x - 4, cy + 4, x + 4, cy - 4, c);
      canvas.drawLine(x, cy - 8, x, cy + 8, c);
      canvas.drawLine(x, cy - 8, x + 4, cy - 4, c);
      canvas.drawLine(x, cy + 8, x + 4, cy + 4, c);
      if (idx == 8) {
        canvas.fillCircle(cx + 6, cy + 4, 4, C_BAD);
        canvas.drawFastVLine(cx + 6, cy + 2, 3, C_TEXT);
        canvas.drawPixel(cx + 6, cy + 6, C_TEXT);
      }
      break;
    }
    case 9:  // Sensors — термометр
      canvas.fillRoundRect(cx - 2, cy - 8, 5, 12, 2, c);
      canvas.fillCircle(cx, cy + 5, 4, c);
      canvas.fillRect(cx - 1, cy - 6, 2, 9, bg);
      canvas.fillCircle(cx, cy + 5, 2, C_BAD);
      canvas.drawFastHLine(cx + 4, cy - 5, 3, c);
      canvas.drawFastHLine(cx + 4, cy - 2, 3, c);
      break;
    case 10:  // Log
      canvas.drawRoundRect(cx - 7, cy - 8, 14, 17, 2, c);
      for (int k = 0; k < 4; k++) canvas.drawFastHLine(cx - 4, cy - 5 + k * 4, 8, c);
      break;
    case 12: {  // Direction — компас
      canvas.drawCircle(cx, cy, 8, c);
      float a = (millis() % 4000) / 4000.0f * 2 * PI;
      a = sinf(a) * 0.6f - PI / 2;
      float pa = a + PI / 2;
      canvas.fillTriangle(cx + cosf(a) * 7, cy + sinf(a) * 7, cx + cosf(pa) * 3, cy + sinf(pa) * 3,
                          cx - cosf(pa) * 3, cy - sinf(pa) * 3, C_BAD);
      canvas.fillTriangle(cx - cosf(a) * 7, cy - sinf(a) * 7, cx + cosf(pa) * 3, cy + sinf(pa) * 3,
                          cx - cosf(pa) * 3, cy - sinf(pa) * 3, c);
      break;
    }
    case 13:  // TV Remote — пульт
      canvas.drawRoundRect(cx - 4, cy - 8, 9, 17, 3, c);
      canvas.fillCircle(cx, cy - 4, 2, C_BAD);
      canvas.fillRect(cx - 2, cy + 1, 2, 2, c);
      canvas.fillRect(cx + 1, cy + 1, 2, 2, c);
      canvas.fillRect(cx - 2, cy + 4, 2, 2, c);
      canvas.fillRect(cx + 1, cy + 4, 2, 2, c);
      canvas.fillArc(cx, cy - 8, 6, 7, 230, 310, c);
      break;
    case 14:  // Find my TV — телевізор
      canvas.drawRoundRect(cx - 9, cy - 6, 18, 12, 2, c);
      canvas.drawLine(cx - 3, cy + 8, cx + 3, cy + 8, c);
      canvas.drawFastVLine(cx, cy + 6, 2, c);
      canvas.fillArc(cx, cy, 2, 3, -60, 240, c);
      canvas.drawFastVLine(cx, cy - 3, 3, c);
      break;
    case 15:  // Code — шістнадцяткові
      canvas.setFont(&fonts::Font0);
      canvas.setTextDatum(middle_center);
      canvas.setTextColor(c);
      canvas.drawString("0x", cx, cy - 3);
      canvas.drawFastHLine(cx - 7, cy + 5, 14, c);
      canvas.drawFastHLine(cx - 5, cy + 8, 10, c);
      break;
    case 16:  // Launcher — двері зі стрілкою
      canvas.drawRect(cx - 8, cy - 8, 10, 17, c);
      canvas.drawLine(cx - 2, cy, cx + 8, cy, c);
      canvas.fillTriangle(cx + 9, cy, cx + 5, cy - 4, cx + 5, cy + 4, c);
      break;
    case 17:  // Suspects — трикутник
      canvas.fillTriangle(cx, cy - 8, cx - 9, cy + 7, cx + 9, cy + 7, c);
      canvas.fillRect(cx - 1, cy - 3, 2, 6, bg);
      canvas.fillRect(cx - 1, cy + 4, 2, 2, bg);
      break;
    case 18:  // Deep monitor — лупа
      canvas.drawCircle(cx - 2, cy - 2, 6, c);
      canvas.drawCircle(cx - 2, cy - 2, 5, c);
      canvas.drawWideLine(cx + 2, cy + 2, cx + 8, cy + 8, 2, c);
      canvas.fillCircle(cx - 2, cy - 2, 2, C_BAD);
      break;
    case 19:  // Universal — промені
      canvas.fillCircle(cx - 5, cy + 3, 3, C_BAD);
      for (int k = 0; k < 3; k++) canvas.fillArc(cx - 5, cy + 3, 6 + k * 4, 7 + k * 4, 290, 350, c);
      break;
    case 20:  // SD-файли — картка
      canvas.drawLine(cx - 6, cy - 8, cx + 3, cy - 8, c);
      canvas.drawLine(cx + 3, cy - 8, cx + 7, cy - 4, c);
      canvas.drawFastVLine(cx + 7, cy - 4, 13, c);
      canvas.drawFastVLine(cx - 6, cy - 8, 17, c);
      canvas.drawFastHLine(cx - 6, cy + 8, 14, c);
      for (int k = 0; k < 4; k++) canvas.fillRect(cx - 4 + k * 3, cy - 6, 2, 4, C_ACCENT2);
      break;
    case 21:  // Sound — еквалайзер
      for (int k = 0; k < 5; k++) {
        int h = 4 + (int)(fabsf(sinf(millis() / 180.0f + k * 1.3f)) * 10);
        canvas.fillRect(cx - 9 + k * 4, cy + 8 - h, 3, h, k == 4 ? C_BAD : c);
      }
      break;
    case 22:  // Motion — бульбашковий рівень
      canvas.drawRoundRect(cx - 10, cy - 4, 20, 9, 4, c);
      canvas.fillCircle(cx + (int)(sinf(millis() / 500.0f) * 5), cy, 2, C_GOOD);
      canvas.drawFastVLine(cx - 3, cy - 4, 9, c);
      canvas.drawFastVLine(cx + 3, cy - 4, 9, c);
      break;
    case 23:  // GPS — супутник/мітка
      canvas.fillCircle(cx, cy - 3, 6, c);
      canvas.fillCircle(cx, cy - 3, 2, bg);
      canvas.fillTriangle(cx - 5, cy, cx + 5, cy, cx, cy + 9, c);
      break;
    case 24:  // Wardriving — карта з точками
      canvas.drawRect(cx - 9, cy - 7, 18, 14, c);
      canvas.drawLine(cx - 9, cy + 2, cx + 9, cy - 3, c);
      canvas.fillCircle(cx - 4, cy - 2, 2, C_GOOD);
      canvas.fillCircle(cx + 4, cy + 3, 2, C_WARN);
      break;
    case 25:  // LoRa chat — бульбашка повідомлення
      canvas.drawRoundRect(cx - 9, cy - 7, 18, 12, 3, c);
      canvas.fillTriangle(cx - 5, cy + 4, cx - 1, cy + 4, cx - 6, cy + 9, c);
      for (int k = -1; k <= 1; k++) canvas.fillCircle(cx + k * 5, cy - 1, 1, c);
      break;
    case 26:  // Sub-GHz — спектр
      for (int k = 0; k < 7; k++) {
        int h = 3 + (int)(6 * (1 + sinf(millis() / 300.0f + k * 1.3f)));
        canvas.fillRect(cx - 10 + k * 3, cy + 8 - h, 2, h, k == 3 ? C_WARN : c);
      }
      break;
    case 27:  // Environment — термометр
      canvas.drawRoundRect(cx - 2, cy - 9, 5, 13, 2, c);
      canvas.fillCircle(cx, cy + 5, 4, c);
      canvas.fillRect(cx - 1, cy - 3, 3, 6, C_WARN);
      canvas.drawFastHLine(cx + 4, cy - 6, 3, c);
      canvas.drawFastHLine(cx + 4, cy - 2, 3, c);
      break;
    case 28:  // ESP-NOW — два пристрої і хвилі
      canvas.drawRect(cx - 10, cy - 3, 5, 8, c);
      canvas.drawRect(cx + 6, cy - 3, 5, 8, c);
      canvas.drawArc(cx, cy + 1, 4, 3, 220, 320, C_ACCENT2);
      canvas.drawArc(cx, cy + 1, 8, 7, 230, 310, C_ACCENT2);
      break;
    default:  // Settings — шестерня
      for (int k = 0; k < 8; k++) canvas.fillArc(cx, cy, 5, 8, k * 45 - 12, k * 45 + 12, c);
      canvas.fillCircle(cx, cy, 6, c);
      canvas.fillCircle(cx, cy, 2, bg);
      break;
  }
}

// ---------- введення ----------
static void classify(Input &in, char c) {
  in.text += c;
  if (c == ';') in.up = true;
  else if (c == '.') in.down = true;
  else if (c == ',') in.left = true;
  else if (c == '/') in.right = true;
  else if (c == '`' || c == 0x1B) in.back = true;
}

bool inputRepeatAll = false;

Input readInput() {
  static Input held;
  static uint32_t holdStart = 0, lastRep = 0;
  Input in;
  auto &kb = M5Cardputer.Keyboard;
  uint32_t now = millis();
  if (kb.isChange()) {
    if (kb.isPressed()) {
      auto st = kb.keysState();
      in.enter = st.enter; in.del = st.del; in.tab = st.tab; in.fn = st.fn;
      for (char c : st.word) classify(in, c);
      in.any = true;
      held = in;
      holdStart = lastRep = now;
    } else {
      held = Input();
    }
  } else if (kb.isPressed() && (held.up || held.down || held.left || held.right || held.del ||
                                  (inputRepeatAll && held.text.length())) &&
             now - holdStart > 420 && now - lastRep > (inputRepeatAll ? 160u : 65u)) {
    lastRep = now;
    in.up = held.up; in.down = held.down; in.left = held.left; in.right = held.right;
    in.del = held.del; in.any = true;
    if (inputRepeatAll) in.text = held.text;
  }
  // те саме керування із Serial-монітора (\n = Enter, \t = Tab, \b = Del)
  if (!in.any && Serial.available()) {
    char c = Serial.read();
    in.any = true;
    if (c == '\n' || c == '\r') {
      in.enter = true;
      while (Serial.peek() == '\n' || Serial.peek() == '\r') Serial.read();
    } else if (c == '\b' || c == 0x7F) in.del = true;
    else if (c == '\t') in.tab = true;
    else classify(in, c);
  }
  return in;
}

bool key(const Input &in, char c) {
  for (char x : in.text)
    if (tolower(x) == tolower(c)) return true;
  return false;
}

// Великі іконки розділів (масштабовані)
void drawSectionIcon(int sec, int cx, int cy, float s, uint16_t c, uint16_t bg) {
  auto S = [&](float v) { return (int)lroundf(v * s); };
  switch (sec) {
    case 0: {  // WiFi
      int by = cy + S(14);
      for (int k = 0; k < 3; k++) canvas.fillArc(cx, by, S(9 + k * 9), S(14 + k * 9), 225, 315, c);
      canvas.fillCircle(cx, by - S(2), S(4), c);
      break;
    }
    case 1: {  // Bluetooth
      int w = max(2, S(3));
      canvas.drawWideLine(cx, cy - S(17), cx, cy + S(17), w, c);
      canvas.drawWideLine(cx, cy - S(17), cx + S(9), cy - S(8), w, c);
      canvas.drawWideLine(cx + S(9), cy - S(8), cx - S(9), cy + S(9), w, c);
      canvas.drawWideLine(cx, cy + S(17), cx + S(9), cy + S(8), w, c);
      canvas.drawWideLine(cx + S(9), cy + S(8), cx - S(9), cy - S(9), w, c);
      break;
    }
    case 2: {  // Infrared — пульт з хвилями
      canvas.fillRoundRect(cx - S(8), cy - S(6), S(16), S(26), S(4), c);
      canvas.fillCircle(cx, cy - S(1), S(3), bg);
      for (int r = 0; r < 2; r++)
        for (int q = 0; q < 2; q++) canvas.fillRect(cx - S(5) + q * S(7), cy + S(5) + r * S(6), S(3), S(3), bg);
      float t = (millis() % 1200) / 1200.0f;
      for (int k = 0; k < 3; k++) {
        float ph = fmodf(t + k / 3.0f, 1.0f);
        uint16_t wc = lerp565(c, bg, ph);
        int rr = S(6 + ph * 14);
        canvas.fillArc(cx, cy - S(8), rr, rr + max(1, S(2)), 235, 305, wc);
      }
      break;
    }
    case 4: {  // Alerts — трикутник з пульсом
      int r = S(19);
      canvas.fillTriangle(cx, cy - r, cx - r - S(3), cy + S(14), cx + r + S(3), cy + S(14), c);
      canvas.fillTriangle(cx, cy - r + S(6), cx - r + S(3), cy + S(10), cx + r - S(3), cy + S(10), bg);
      canvas.fillRoundRect(cx - S(2), cy - S(6), max(2, S(4)), S(11), S(2), c);
      canvas.fillCircle(cx, cy + S(7), max(1, S(2)), c);
      if ((millis() / 500) % 2 && suspectCount()) canvas.drawCircle(cx, cy, S(26), lerp565(c, bg, 0.5f));
      break;
    }
    case 5: {  // Radio — щогла з хвилями
      canvas.fillTriangle(cx, cy - S(8), cx - S(9), cy + S(18), cx + S(9), cy + S(18), c);
      canvas.fillTriangle(cx, cy - S(1), cx - S(4), cy + S(16), cx + S(4), cy + S(16), bg);
      canvas.fillCircle(cx, cy - S(10), max(2, S(4)), c);
      for (int k = 0; k < 2; k++) {
        canvas.fillArc(cx, cy - S(10), S(9 + k * 7), S(11 + k * 7), 300, 360 + 60, c);
        canvas.fillArc(cx, cy - S(10), S(9 + k * 7), S(11 + k * 7), 120, 240, c);
      }
      break;
    }
    case 6: {  // Sensors — хвиля звуку
      int w = S(22);
      for (int x = -w; x < w; x++) {
        float a = sinf(x * 0.35f / max(0.3f, s) + millis() / 200.0f) * S(12) * (1 - fabsf((float)x / w));
        canvas.fillRect(cx + x, cy - (int)fabsf(a), 1, max(1, (int)fabsf(a) * 2), c);
      }
      break;
    }
    default: {  // System — шестерня
      for (int k = 0; k < 8; k++) canvas.fillArc(cx, cy, S(11), S(17), k * 45 - 11 + millis() / 40 % 45, k * 45 + 11 + millis() / 40 % 45, c);
      canvas.fillCircle(cx, cy, S(12), c);
      canvas.fillCircle(cx, cy, S(5), bg);
      break;
    }
  }
}
