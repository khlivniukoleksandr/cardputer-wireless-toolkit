// Файли .ir (Flipper / Bruce) з SD і універсальний пульт
#include "ir.h"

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

// читає наступний сигнал; wantData - заповнити irPulses сирими даними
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
  if (wantData) irPulses.clear();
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
    if (c != ':') {  // занадто довгий ключ - пропустити рядок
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
          if (wantData) irPut(!(irPulses.size() & 1), v);  // парний індекс - мітка
          v = 0;
          inNum = false;
        }
      }
      if (inNum && wantData) irPut(!(irPulses.size() & 1), v);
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
    else if (strcmp(k, "protocol") == 0) s.proto = irProtoByName(val);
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
  if (s.raw) return irPulses.size() > 1 && irSendPulses(s.freq, s.duty);
  if (s.proto < 0) return false;
  return irSendCode(s.proto, s.addr, s.cmd);
}

// Екран файлів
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
  irLastTx = String(s.name) + " " + (s.raw ? "RAW" : s.proto >= 0 ? PROTO_NAME[s.proto] : "?");
  irLastTxMs = millis();
  if (!ok) toast("Cannot send: " + String(s.proto < 0 && !s.raw ? "unknown protocol" : "error"), C_BAD);
  return ok;
}

// Екран: універсальний (усі коди для однієї клавіші)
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
        if (c != IR_NO_CODE && std::find(uList.begin(), uList.end(), c) == uList.end()) uList.push_back(c);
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
      irSendDb(uList[uPos]);
      uNow = irCodeDesc(uList[uPos]);
      uPos++;
      uSent++;
      irLastTxMs = millis();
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
    irLastTxMs = millis();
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
          if (c != IR_NO_CODE && std::find(t.begin(), t.end(), c) == t.end()) t.push_back(c);
        }
        n = t.size();
      }
    }
    canvas.drawString("Sends every known code for this key:", 4, 66);
    canvas.setTextColor(C_TEXT);
    canvas.drawString(String(n) + " built-in codes" + (uSdFile.length() ? " + SD " + uSdFile.substring(uSdFile.lastIndexOf('/') + 1) : ""), 4, 78);
    canvas.setTextColor(C_DIM);
    if (!uSdFile.length()) canvas.drawString("More: irPut Flipper tv.ir on SD (ir/)", 4, 92);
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
  if (millis() - irLastTxMs < 200)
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
      canvas.drawString("Flipper universal library: flipperzero-", 4, 80);
      canvas.drawString("firmware/.../infrared/assets/*.ir", 4, 92);
      drawHint("R:rescan `:back");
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
    drawHint("Enter:open R:rescan `:back");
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
    bool fl = sel && millis() - irLastTxMs < 200;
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
  canvas.setTextColor(millis() - irLastTxMs < 1500 ? C_GOOD : C_DIM);
  canvas.drawString(irLastTx.length() ? fit("TX " + irLastTx, 230) : String(n) + " signals" + (n >= 500 ? " (first 500)" : ""), 4, HINT_Y - 11);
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
  int n = irFiles.size();
  if (!n) return;
  if (in.up) fSel = (fSel + n - 1) % n;
  if (in.down) fSel = (fSel + 1) % n;
  if (in.left) fSel = max(0, fSel - 7);
  if (in.right) fSel = min(n - 1, fSel + 7);
  if (in.enter) openIrFile(irFiles[fSel]);
}
