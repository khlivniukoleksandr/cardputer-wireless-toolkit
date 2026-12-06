// Налаштування, паролі, відомі пристрої, SD-карта, журнал подій, вихід у Launcher
#include "app.h"
#include <Preferences.h>
#include <WiFi.h>
#include <SdFat.h>
#include <SPI.h>
#include <stdarg.h>
#include <time.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"

Settings cfg;
const float ENV_N[] = {2.0f, 2.5f, 3.0f, 3.5f};
const char *ENV_NAME[] = {"Open space", "Home", "Walls", "Dense walls"};
static Preferences prefs;

// Простори імен NVS з префіксом "dna", щоб не перетинатися з Launcher
void loadSettings() {
  prefs.begin("dna", true);
  cfg.sound = prefs.getBool("snd", true);
  cfg.volume = prefs.getInt("vol", 120);
  cfg.brightness = prefs.getInt("bri", 140);
  cfg.pingRate = prefs.getInt("prate", 20);
  cfg.envIdx = constrain(prefs.getInt("env", 1), 0, 3);
  cfg.rssi1m = prefs.getInt("a1m", -45);
  cfg.followMin = prefs.getInt("follow", 10);
  cfg.flip = prefs.getBool("flip", false);
  cfg.irBrand = prefs.getInt("irb", 0);
  cfg.dfInvert = prefs.getBool("dfinv", false);
  prefs.end();
}
void saveSettings() {
  prefs.begin("dna", false);
  prefs.putBool("snd", cfg.sound);
  prefs.putInt("vol", cfg.volume);
  prefs.putInt("bri", cfg.brightness);
  prefs.putInt("prate", cfg.pingRate);
  prefs.putInt("env", cfg.envIdx);
  prefs.putInt("a1m", cfg.rssi1m);
  prefs.putInt("follow", cfg.followMin);
  prefs.putBool("flip", cfg.flip);
  prefs.putInt("irb", cfg.irBrand);
  prefs.putBool("dfinv", cfg.dfInvert);
  prefs.end();
}

static int landscapeRot = -1;
void applyRotation() {
  if (landscapeRot < 0) {
    landscapeRot = 1;
    for (int r = 0; r < 4; r++) {
      M5Cardputer.Display.setRotation(r);
      if (M5Cardputer.Display.width() > M5Cardputer.Display.height()) { landscapeRot = r; break; }
    }
  }
  M5Cardputer.Display.setRotation((landscapeRot + (cfg.flip ? 2 : 0)) % 4);
}

// ---------------- збережені мережі ----------------
std::vector<Cred> creds;
static const char *NS_WIFI = "dna_wifi";

void loadCreds() {
  creds.clear();
  prefs.begin(NS_WIFI, true);
  int n = prefs.getInt("n", 0);
  for (int i = 0; i < n && i < 8; i++) {
    Cred c;
    c.ssid = prefs.getString(("s" + String(i)).c_str(), "");
    c.pass = prefs.getString(("p" + String(i)).c_str(), "");
    if (c.ssid.length()) creds.push_back(c);
  }
  prefs.end();
  if (creds.empty()) {  // міграція з v2
    prefs.begin("wifi", true);
    int n2 = prefs.getInt("n", 0);
    for (int i = 0; i < n2 && i < 8; i++) {
      Cred c;
      c.ssid = prefs.getString(("s" + String(i)).c_str(), "");
      c.pass = prefs.getString(("p" + String(i)).c_str(), "");
      if (c.ssid.length()) creds.push_back(c);
    }
    prefs.end();
    if (!creds.empty()) {
      storeCreds();
      prefs.begin("wifi", false);
      prefs.clear();
      prefs.end();
    }
  }
}
void storeCreds() {
  prefs.begin(NS_WIFI, false);
  prefs.clear();
  prefs.putInt("n", creds.size());
  for (size_t i = 0; i < creds.size(); i++) {
    prefs.putString(("s" + String(i)).c_str(), creds[i].ssid);
    prefs.putString(("p" + String(i)).c_str(), creds[i].pass);
  }
  prefs.end();
}
int findCred(const String &ssid) {
  for (size_t i = 0; i < creds.size(); i++)
    if (creds[i].ssid == ssid) return i;
  return -1;
}
void rememberCred(const String &ssid, const String &pass) {
  int i = findCred(ssid);
  if (i >= 0) creds.erase(creds.begin() + i);
  creds.insert(creds.begin(), {ssid, pass});
  if (creds.size() > 8) creds.resize(8);
  storeCreds();
}
void forgetCred(const String &ssid) {
  int i = findCred(ssid);
  if (i >= 0) { creds.erase(creds.begin() + i); storeCreds(); }
}

// ---------------- відомі пристрої ----------------
static uint8_t known[96][6];
static int knownN = 0;
void loadKnown() {
  prefs.begin("dna_known", true);
  knownN = prefs.getBytes("m", known, sizeof(known)) / 6;
  prefs.end();
}
static void saveKnown() {
  prefs.begin("dna_known", false);
  prefs.putBytes("m", known, knownN * 6);
  prefs.end();
}
bool isKnown(const uint8_t *mac) {
  for (int i = 0; i < knownN; i++)
    if (memcmp(known[i], mac, 6) == 0) return true;
  return false;
}
void addKnown(const uint8_t *mac) {
  if (isKnown(mac) || knownN >= 96) return;
  memcpy(known[knownN++], mac, 6);
  saveKnown();
}
void clearKnown() { knownN = 0; saveKnown(); }
int knownCount() { return knownN; }

// ---------------- SD-карта ----------------
bool sdOk = false;
// FSPI = SPI2: дисплей ADV сидить на SPI3 (у Arduino для S3 це "HSPI") — спільна шина вішала екран
static SPIClass sdSpi(FSPI);
static SdFs sdfs;
static SemaphoreHandle_t sdMtx = nullptr;
static FsFile sdStream;
static String sdDesc = "none";

struct SdLock {
  SdLock() { if (!sdMtx) sdMtx = xSemaphoreCreateRecursiveMutex(); xSemaphoreTakeRecursive(sdMtx, portMAX_DELAY); }
  ~SdLock() { xSemaphoreGiveRecursive(sdMtx); }
};

// шина спільна з LoRa (Cap LoRa868: NSS G5) — RadioLib бере той самий м'ютекс
SPIClass &sdBus() { return sdSpi; }
void sdBusLock() { if (!sdMtx) sdMtx = xSemaphoreCreateRecursiveMutex(); xSemaphoreTakeRecursive(sdMtx, portMAX_DELAY); }
void sdBusUnlock() { xSemaphoreGiveRecursive(sdMtx); }

static String fullPath(const char *file) {
  if (file[0] == '/') return file;
  return String(APP_DIR) + "/" + file;
}
static void ensureDirFor(const String &path) {
  int s = path.lastIndexOf('/');
  if (s > 0) {
    String dir = path.substring(0, s);
    if (!sdfs.exists(dir.c_str())) sdfs.mkdir(dir.c_str(), true);
  }
}

// SdFat: читає і FAT32, і exFAT (стандартна SD-бібліотека Arduino exFAT не підтримує)
bool sdInit() {
  SdLock l;
  if (sdStream.isOpen()) sdStream.close();
  sdfs.end();
  sdSpi.end();
  pinMode(5, OUTPUT);  // Cardputer ADV: як у Launcher
  digitalWrite(5, HIGH);
  sdSpi.begin(40, 39, 14, 12);
  const uint32_t speeds[3] = {SD_SCK_MHZ(25), SD_SCK_MHZ(10), SD_SCK_MHZ(4)};
  sdOk = false;
  for (uint32_t sp : speeds) {
    if (sdfs.begin(SdSpiConfig(12, SHARED_SPI, sp, &sdSpi))) { sdOk = true; break; }
  }
  if (sdOk) {
    if (!sdfs.exists(APP_DIR)) sdfs.mkdir(APP_DIR);
    uint8_t ft = sdfs.fatType();
    uint64_t total = (uint64_t)sdfs.clusterCount() * sdfs.bytesPerCluster();
    int32_t fc = sdfs.freeClusterCount();
    uint64_t freeB = fc >= 0 ? (uint64_t)fc * sdfs.bytesPerCluster() : 0;
    char b[48];
    snprintf(b, sizeof(b), "%s %.1fGB, %.1fGB free", ft == FAT_TYPE_EXFAT ? "exFAT" : ft == 32 ? "FAT32" : "FAT16",
             total / 1e9, freeB / 1e9);
    sdDesc = b;
    Serial.printf("SD: OK %s\n", b);
  } else {
    sdDesc = "none";
    Serial.printf("SD: not found (err 0x%02X)\n", sdfs.sdErrorCode());
  }
  return sdOk;
}
String sdInfo() { return sdDesc; }

bool sdAppend(const char *file, const String &line, const char *header) {
  if (!sdOk) return false;
  SdLock l;
  String path = fullPath(file);
  ensureDirFor(path);
  FsFile f;
  if (!f.open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND)) {
    // карту могли вийняти й вставити — одна спроба перемонтувати
    if (!sdInit() || !f.open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND)) { sdOk = false; return false; }
  }
  if (header && f.fileSize() == 0) { f.write(header, strlen(header)); f.write("\r\n", 2); }
  f.write(line.c_str(), line.length());
  f.write("\r\n", 2);
  // ротація великих журналів
  bool big = f.fileSize() > 4 * 1024 * 1024;
  f.close();
  if (big) {
    for (int i = 1; i < 100; i++) {
      String old = path.substring(0, path.lastIndexOf('.')) + "_" + String(i) + path.substring(path.lastIndexOf('.'));
      if (!sdfs.exists(old.c_str())) { sdfs.rename(path.c_str(), old.c_str()); break; }
    }
  }
  return true;
}

bool sdWriteText(const String &path, const String &text) {
  if (!sdOk) return false;
  SdLock l;
  String p = fullPath(path.c_str());
  ensureDirFor(p);
  FsFile f;
  if (!f.open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC)) return false;
  size_t w = f.write(text.c_str(), text.length());
  f.close();
  return w == text.length();
}

// нове ім'я: /DeviceAnalyzer/<тека>/<prefix>_0001.<ext>  (pcap → pcap/, інше → exports/)
String sdNextName(const char *prefix, const char *ext) {
  SdLock l;
  String dir = String(APP_DIR) + "/" + (strcmp(ext, "pcap") == 0 ? "pcap" : "exports");
  if (sdOk && !sdfs.exists(dir.c_str())) sdfs.mkdir(dir.c_str(), true);
  for (int i = 1; i < 10000; i++) {
    char b[96];
    snprintf(b, sizeof(b), "%s/%s_%04d.%s", dir.c_str(), prefix, i, ext);
    if (!sdfs.exists(b)) return b;
  }
  return dir + "/" + prefix + "." + ext;
}

bool sdStreamOpen(const String &path) {
  if (!sdOk) return false;
  SdLock l;
  if (sdStream.isOpen()) sdStream.close();
  ensureDirFor(path);
  return sdStream.open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC);
}
bool sdStreamWrite(const uint8_t *d, size_t n) {
  SdLock l;
  return sdStream.isOpen() && sdStream.write(d, n) == n;
}
void sdStreamFlush() {
  SdLock l;
  if (sdStream.isOpen()) sdStream.sync();
}
void sdStreamClose() {
  SdLock l;
  if (sdStream.isOpen()) sdStream.close();
}

// список файлів з розширенням (для .ir), з підтеками
static void listDir(const String &dir, const char *ext, std::vector<String> &out, int depth) {
  FsFile d, e;
  if (!d.open(dir.c_str())) return;
  char name[96];
  while (e.openNext(&d, O_RDONLY) && out.size() < 400) {
    e.getName(name, sizeof(name));
    String full = dir + (dir.endsWith("/") ? "" : "/") + name;
    if (e.isDir()) { if (depth < 3 && name[0] != '.') listDir(full, ext, out, depth + 1); }
    else {
      String n = name;
      n.toLowerCase();
      if (n.endsWith(ext) && name[0] != '.') out.push_back(full);
    }
    e.close();
  }
  d.close();
}
int sdListFiles(const char *dir, const char *ext, std::vector<String> &out) {
  if (!sdOk) return 0;
  SdLock l;
  if (!sdfs.exists(dir)) return 0;
  size_t before = out.size();
  listDir(dir, ext, out, 0);
  return out.size() - before;
}

// послідовне читання одного файлу (ІЧ-бази): відкрити, читати блоками, переходити на позицію
static FsFile sdRd;
// окремі дескриптори (мапа: завантаження у фоні, декодування, читання тайлів)
static FsFile fh[3];
bool sdFOpen(int h, const String &path, bool write) {
  if (!sdOk || h < 0 || h > 2) return false;
  SdLock l;
  if (fh[h].isOpen()) fh[h].close();
  if (write) ensureDirFor(path);
  return fh[h].open(path.c_str(), write ? (O_WRONLY | O_CREAT | O_TRUNC) : O_RDONLY);
}
int sdFRead(int h, uint8_t *b, int n) { SdLock l; return fh[h].isOpen() ? fh[h].read(b, n) : -1; }
bool sdFWrite(int h, const uint8_t *b, size_t n) { SdLock l; return fh[h].isOpen() && fh[h].write(b, n) == n; }
bool sdFSeek(int h, uint32_t pos) { SdLock l; return fh[h].isOpen() && fh[h].seekSet(pos); }
uint32_t sdFSize(int h) { SdLock l; return fh[h].isOpen() ? fh[h].fileSize() : 0; }
void sdFClose(int h) { SdLock l; if (fh[h].isOpen()) fh[h].close(); }

bool sdRename(const String &from, const String &to) {
  if (!sdOk) return false;
  SdLock l;
  if (sdfs.exists(to.c_str())) sdfs.remove(to.c_str());
  return sdfs.rename(from.c_str(), to.c_str());
}
bool sdRemove(const String &path) {
  if (!sdOk) return false;
  SdLock l;
  return sdfs.remove(path.c_str());
}

bool sdReadOpen(const String &path) {
  if (!sdOk) return false;
  SdLock l;
  if (sdRd.isOpen()) sdRd.close();
  return sdRd.open(path.c_str(), O_RDONLY);
}
int sdReadBuf(uint8_t *b, int n) {
  SdLock l;
  return sdRd.isOpen() ? sdRd.read(b, n) : -1;
}
bool sdReadSeek(uint32_t pos) {
  SdLock l;
  return sdRd.isOpen() && sdRd.seekSet(pos);
}
uint32_t sdReadSize() {
  SdLock l;
  return sdRd.isOpen() ? sdRd.fileSize() : 0;
}
void sdReadClose() {
  SdLock l;
  if (sdRd.isOpen()) sdRd.close();
}
bool sdExists(const String &path) {
  if (!sdOk) return false;
  SdLock l;
  return sdfs.exists(path.c_str());
}

// читання текстового файлу рядок за рядком; cb повертає false, щоб зупинитись
bool sdReadLines(const String &path, bool (*cb)(const char *line, void *ctx), void *ctx) {
  if (!sdOk) return false;
  SdLock l;
  FsFile f;
  if (!f.open(path.c_str(), O_RDONLY)) return false;
  char line[512];
  while (f.available()) {
    int n = f.fgets(line, sizeof(line));
    if (n <= 0) break;
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    if (!cb(line, ctx)) break;
  }
  f.close();
  return true;
}

// черга записів на SD з будь-якого завдання (сніфер, lwIP): пише loop()
struct SdQ { char file[20]; char header[64]; char line[200]; };
static SdQ sdq[16];
static volatile int sdqH = 0, sdqT = 0;
static portMUX_TYPE sdqMux = portMUX_INITIALIZER_UNLOCKED;
void sdQueue(const char *file, const char *line, const char *header) {
  if (!sdOk) return;
  portENTER_CRITICAL(&sdqMux);
  if (sdqH - sdqT < 16) {
    SdQ &q = sdq[sdqH % 16];
    strlcpy(q.file, file, sizeof(q.file));
    strlcpy(q.header, header ? header : "", sizeof(q.header));
    strlcpy(q.line, line, sizeof(q.line));
    sdqH = sdqH + 1;
  }
  portEXIT_CRITICAL(&sdqMux);
}
static void sdQueueDrain() {
  while (sdqT != sdqH) {
    SdQ q;
    portENTER_CRITICAL(&sdqMux);
    q = sdq[sdqT % 16];
    sdqT = sdqT + 1;
    portEXIT_CRITICAL(&sdqMux);
    sdAppend(q.file, q.line, q.header[0] ? q.header : nullptr);
  }
}

// ---------------- час ----------------
bool timeSynced() { return time(nullptr) > 1700000000; }
uint32_t nowStamp(bool &epoch) {
  epoch = timeSynced();
  return epoch ? (uint32_t)time(nullptr) : millis() / 1000;
}
String isoTime() {
  bool ep;
  uint32_t t = nowStamp(ep);
  char b[24];
  if (ep) {
    time_t tt = t;
    struct tm tmv;
    localtime_r(&tt, &tmv);
    strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &tmv);
  } else snprintf(b, sizeof(b), "uptime+%lus", (unsigned long)t);
  return b;
}
String timeStr(uint32_t t, bool epoch) {
  char b[16];
  if (epoch) {
    time_t tt = t;
    struct tm tmv;
    localtime_r(&tt, &tmv);
    snprintf(b, sizeof(b), "%02d:%02d:%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
  } else {
    snprintf(b, sizeof(b), "+%02lu:%02lu", (unsigned long)(t / 60) % 100, (unsigned long)(t % 60));
  }
  return b;
}

// ---------------- журнал подій ----------------
static Event evRing[EV_MAX];
static volatile int evHead = 0, evCount = 0;  // evHead = індекс наступного
static volatile int evFlushed = 0;            // скільки записано на SD (загальний лічильник)
static volatile uint32_t evTotal = 0;
static portMUX_TYPE evMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t alertCounter = 0;
static volatile uint32_t pendingAlarm = 0;

void logEvent(uint8_t sev, const char *cat, const char *fmt, ...) {
  Event e;
  e.t = nowStamp(e.epoch);
  e.sev = sev;
  strlcpy(e.cat, cat, sizeof(e.cat));
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(e.msg, sizeof(e.msg), fmt, ap);
  va_end(ap);
  portENTER_CRITICAL(&evMux);
  evRing[evHead] = e;
  evHead = (evHead + 1) % EV_MAX;
  if (evCount < EV_MAX) evCount = evCount + 1;
  evTotal = evTotal + 1;
  if (sev == EV_ALERT) { alertCounter = alertCounter + 1; pendingAlarm = pendingAlarm + 1; }
  portEXIT_CRITICAL(&evMux);
}
int eventCount() { return evCount; }
bool eventGet(int i, Event &out) {
  bool ok = false;
  portENTER_CRITICAL(&evMux);
  if (i >= 0 && i < evCount) {
    out = evRing[(evHead - 1 - i + EV_MAX * 2) % EV_MAX];
    ok = true;
  }
  portEXIT_CRITICAL(&evMux);
  return ok;
}
void eventsClear() {
  portENTER_CRITICAL(&evMux);
  evCount = 0;
  alertCounter = 0;
  portEXIT_CRITICAL(&evMux);
}

void eventsService() {
  // нові події → Serial + SD
  static uint32_t done = 0;
  static uint32_t lastAlarm = 0;
  while (done < evTotal) {
    int back = evTotal - 1 - done;  // індекс від найновішої
    Event e;
    if (back < EV_MAX && eventGet(back, e)) {
      const char *sv = e.sev == EV_ALERT ? "ALERT" : e.sev == EV_WARN ? "WARN" : "info";
      String line = timeStr(e.t, e.epoch) + "," + sv + "," + e.cat + ",\"" + e.msg + "\"";
      Serial.println("[EVENT] " + line);
      String dt;
      if (e.epoch) {
        time_t tt = e.t;
        struct tm tmv;
        localtime_r(&tt, &tmv);
        char b[24];
        strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &tmv);
        dt = b;
      } else dt = "uptime+" + String(e.t) + "s";
      String msg = e.msg;
      msg.replace("\"", "'");
      sdAppend("events.csv", dt + "," + sv + "," + e.cat + ",\"" + msg + "\"", "datetime,severity,category,message");
      if (e.sev >= EV_WARN) sdAppend("alerts.csv", dt + "," + sv + "," + e.cat + ",\"" + msg + "\"", "datetime,severity,category,message");
      if (e.sev == EV_ALERT) toast(String("! ") + e.msg, C_BAD, 3500);
      else if (e.sev == EV_WARN) toast(e.msg, C_WARN, 2500);
    }
    done++;
  }
  sdQueueDrain();
  // знімок усіх пристроїв мережі кожні 5 хв (перезаписується) + перший раз після синхронізації часу
  static uint32_t lastSnap = 0;
  static bool synced = false;
  if (sdOk && WiFi.status() == WL_CONNECTED && (millis() - lastSnap > 300000 || (!synced && timeSynced()))) {
    if (timeSynced() && !synced) {
      synced = true;
      sdAppend("sessions.csv", isoTime() + ",time synced,,", "datetime,event,version,detail");
    }
    lastSnap = millis();
    sdWriteText("devices_now.csv", "# snapshot " + isoTime() + "\r\n" + devicesCsv());
  }
  if (pendingAlarm && millis() - lastAlarm > 4000) {
    pendingAlarm = 0;
    lastAlarm = millis();
    alarmBeep();
  }
}

// ---------------- вихід у Launcher ----------------
static const esp_partition_t *findLauncher() {
  const esp_partition_t *run = esp_ota_get_running_partition();
  const esp_partition_t *cand = nullptr;
  esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, nullptr);
  while (it) {
    const esp_partition_t *p = esp_partition_get(it);
    if (p && p->address != run->address) {
      esp_app_desc_t d;
      if (esp_ota_get_partition_description(p, &d) == ESP_OK) {
        String nm = d.project_name;
        nm.toLowerCase();
        if (nm.indexOf("launcher") >= 0) { cand = p; break; }
        if (!cand) cand = p;
      }
    }
    it = esp_partition_next(it);
  }
  if (it) esp_partition_iterator_release(it);
  return cand;
}
bool launcherAvailable(String *name) {
  static int cached = -1;
  static const esp_partition_t *cp = nullptr;
  if (cached < 0) { cp = findLauncher(); cached = 1; }
  const esp_partition_t *p = cp;
  if (p && name) {
    esp_app_desc_t d;
    esp_ota_get_partition_description(p, &d);
    *name = d.project_name;
  }
  return p != nullptr;
}
void exitToLauncher() {
  const esp_partition_t *p = findLauncher();
  if (!p) { toast("Launcher not found", C_BAD); return; }
  if (esp_ota_set_boot_partition(p) == ESP_OK) {
    toast("Rebooting to Launcher...", C_GOOD, 3000);
    delay(500);
    esp_restart();
  } else {
    toast("Can't switch partition", C_BAD);
  }
}
