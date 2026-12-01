// Налаштування, паролі, відомі пристрої, SD-карта, журнал подій, вихід у Launcher
#include "app.h"
#include <Preferences.h>
#include <SD.h>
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
static SPIClass sdSpi(HSPI);
bool sdInit() {
  // Cardputer ADV: GPIO5 у HIGH для сумісності SD (як у Launcher)
  pinMode(5, OUTPUT);
  digitalWrite(5, HIGH);
  SD.end();
  sdSpi.end();
  sdSpi.begin(40, 39, 14, 12);
  sdOk = SD.begin(12, sdSpi, 20000000);
  if (!sdOk) sdOk = SD.begin(12, sdSpi, 4000000);  // повільніші карти
  if (sdOk && !SD.exists(APP_DIR)) SD.mkdir(APP_DIR);
  Serial.printf("SD: %s", sdOk ? "OK" : "not found");
  if (sdOk) Serial.printf(" type=%d size=%lluMB", (int)SD.cardType(), SD.cardSize() / (1024 * 1024));
  Serial.println();
  return sdOk;
}
void sdAppend(const char *file, const String &line) {
  if (!sdOk) return;
  String path = String(APP_DIR) + "/" + file;
  File f = SD.open(path, FILE_APPEND);
  if (!f) { sdOk = false; return; }
  f.println(line);
  f.close();
}
String sdNextName(const char *prefix, const char *ext) {
  for (int i = 1; i < 10000; i++) {
    char b[64];
    snprintf(b, sizeof(b), "%s/%s_%04d.%s", APP_DIR, prefix, i, ext);
    if (!SD.exists(b)) return b;
  }
  return String(APP_DIR) + "/" + prefix + "." + ext;
}

// ---------------- час ----------------
bool timeSynced() { return time(nullptr) > 1700000000; }
uint32_t nowStamp(bool &epoch) {
  epoch = timeSynced();
  return epoch ? (uint32_t)time(nullptr) : millis() / 1000;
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
      sdAppend("events.csv", line);
      if (e.sev == EV_ALERT) toast(String("! ") + e.msg, C_BAD, 3500);
      else if (e.sev == EV_WARN) toast(e.msg, C_WARN, 2500);
    }
    done++;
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
