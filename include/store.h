// Налаштування, SD-карта, журнал подій
#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <vector>

struct Settings {
  bool sound = true;
  int volume = 120;
  int brightness = 140;
  int pingRate = 20;
  int envIdx = 1;
  int rssi1m = -45;
  int followMin = 10;
  bool flip = false;
  int irBrand = 0;
  bool dfInvert = false;
};
extern Settings cfg;
extern const float ENV_N[];
extern const char *ENV_NAME[];
void loadSettings();
void saveSettings();
void applyRotation();

struct Cred { String ssid, pass; };
extern std::vector<Cred> creds;
void loadCreds();
void storeCreds();
int findCred(const String &ssid);
void rememberCred(const String &ssid, const String &pass);
void forgetCred(const String &ssid);

// відомі (свої) пристрої
void loadKnown();
bool isKnown(const uint8_t *mac);
void addKnown(const uint8_t *mac);
void clearKnown();
int knownCount();

// SD-карта
extern bool sdOk;
bool sdInit();
bool sdAppend(const char *file, const String &line, const char *header = nullptr);
bool sdWriteText(const String &path, const String &text);
String sdNextName(const char *prefix, const char *ext);
String sdInfo();
bool sdStreamOpen(const String &path);
bool sdStreamWrite(const uint8_t *d, size_t n);
void sdStreamFlush();
void sdStreamClose();
int sdListFiles(const char *dir, const char *ext, std::vector<String> &out);
bool sdReadLines(const String &path, bool (*cb)(const char *line, void *ctx), void *ctx);
String isoTime();
bool sdReadOpen(const String &path);
int sdReadBuf(uint8_t *b, int n);
bool sdReadSeek(uint32_t pos);
uint32_t sdReadSize();
void sdReadClose();
bool sdExists(const String &path);
bool sdRename(const String &from, const String &to);
bool sdFOpen(int h, const String &path, bool write);  // h = 0..2
int sdFRead(int h, uint8_t *b, int n);
bool sdFWrite(int h, const uint8_t *b, size_t n);
bool sdFSeek(int h, uint32_t pos);
uint32_t sdFSize(int h);
void sdFClose(int h);
bool sdRemove(const String &path);
void sdQueue(const char *file, const char *line, const char *header = nullptr);
String devicesCsv();

// журнал подій
enum Sev : uint8_t { EV_INFO = 0, EV_WARN = 1, EV_ALERT = 2 };
struct Event {
  uint32_t t;     // epoch (якщо час синхронізовано) або аптайм, с
  bool epoch;
  uint8_t sev;
  char cat[6];
  char msg[64];
};
constexpr int EV_MAX = 64;
void logEvent(uint8_t sev, const char *cat, const char *fmt, ...);
int eventCount();
bool eventGet(int newestIdx, Event &out);  // 0 = найновіша
void eventsClear();
void eventsService();  // у loop: SD + сигналізація
extern volatile uint32_t alertCounter;
String timeStr(uint32_t t, bool epoch);
bool timeSynced();
uint32_t nowStamp(bool &epoch);

// вихід у Launcher
bool launcherAvailable(String *name = nullptr);
void exitToLauncher();

// шина SD спільна з LoRa
SPIClass &sdBus();
void sdBusLock();
void sdBusUnlock();
