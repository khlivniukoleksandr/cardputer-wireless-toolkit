// Інтерфейс: примітиви малювання, введення з клавіатури та Serial
#include "app.h"

M5Canvas canvas;

uint16_t lerp565(uint16_t a, uint16_t b, float t) {
  t = constrain(t, 0.0f, 1.0f);
  int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
  int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
  return ((int)(ar + (br - ar) * t) << 11) | ((int)(ag + (bg - ag) * t) << 5) |
         (int)(ab + (bb - ab) * t);
}

// синій (далеко) -> бірюзовий -> зелений -> жовтий -> помаранчевий -> червоний (поруч)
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

// формат "K:опис K:опис" - клавіша жовтим, опис сірим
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

// Toast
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

// Введення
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
