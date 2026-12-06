// Device Analyzer v3 — спільні оголошення
#pragma once
#include <Arduino.h>
#include <M5Cardputer.h>
#include <WiFi.h>
#include <vector>
#include <algorithm>
#include "esp_wifi.h"
#include "ping/ping_sock.h"

#define APP_VERSION "3.4"
#define APP_DIR "/DeviceAnalyzer"

// ============================ UI ============================
extern M5Canvas canvas;
constexpr int W = 240, H = 135, HEAD_H = 13, HINT_Y = 124;

constexpr uint16_t C_BG = 0x0000;
constexpr uint16_t C_PANEL = 0x10A2;
constexpr uint16_t C_PANEL2 = 0x2124;
constexpr uint16_t C_LINE = 0x39E7;
constexpr uint16_t C_TEXT = 0xFFFF;
constexpr uint16_t C_DIM = 0x8C51;
constexpr uint16_t C_ACCENT = 0x05BF;
constexpr uint16_t C_ACCENT2 = 0xFD20;
constexpr uint16_t C_GOOD = 0x07E8;
constexpr uint16_t C_WARN = 0xFE60;
constexpr uint16_t C_BAD = 0xF8A2;
constexpr uint16_t C_SAVED = 0x47EA;
constexpr uint16_t C_KEY = 0xFFE0;

uint16_t lerp565(uint16_t a, uint16_t b, float t);
uint16_t rssiColor(float r);
String fit(const String &s, int maxW);
void drawHeader(const char *title);
void drawHint(const char *h);
void drawBars(int x, int y, int rssi, uint16_t col);
void drawScrollbar(int top, int visible, int total, int y0, int h);
void drawSpinner(int cx, int cy, int r, uint16_t col);
void drawSpark(int x, int y, int w, int h, const uint16_t *data, int n, int pos, uint16_t col, uint16_t maxv);
void drawToast();
void toast(const String &m, uint16_t col = C_ACCENT, uint32_t ms = 1800);
void beep(int f, int ms);
void alarmBeep();
void listScroll(int &sel, int &top, int count, int rows);
void drawEmpty(const char *msg, bool spin);
String fmtRate(float bps);
void drawMenuIcon(int idx, int cx, int cy, uint16_t c, uint16_t bg);
void drawSectionIcon(int sec, int cx, int cy, float scale, uint16_t c, uint16_t bg);
extern bool inputRepeatAll;  // автоповтор будь-якої клавіші (пульт)

struct Input {
  bool up = false, down = false, left = false, right = false;
  bool enter = false, back = false, tab = false, del = false, fn = false, any = false;
  String text;
};
Input readInput();
bool key(const Input &in, char c);  // нечутливо до регістру

// ========================= ЕКРАНИ ==========================
enum Screen : uint8_t {
  S_MENU, S_WIFI, S_PASS, S_CONNECT, S_DEVICES, S_TRACK, S_INFO, S_GUARD, S_AIR, S_CAM,
  S_DIAG, S_BLE, S_BLEGUARD, S_SENSORS, S_LOG, S_SETTINGS, S_DF, S_IR, S_IRFIND, S_IRCUSTOM, S_ALERTS, S_FOCUS,
  S_IRUNI, S_IRFILES, S_SOUND, S_MOTION, S_ENV, S_GPS, S_WARDRIVE, S_LORA, S_SUBGHZ, S_NOW
};
extern Screen scr;
void go(Screen s);

void drawMenu();      void menuInput(const Input &in);
void drawWifiList();  void wifiInput(const Input &in);
void drawPassword();  void passInput(const Input &in);
void drawConnect();   void connectInput(const Input &in);  void connectPoll();
void drawDevices();   void devicesInput(const Input &in);
void drawTrack();     void trackInput(const Input &in);
void drawInfo();      void infoInput(const Input &in);
void drawGuard();     void guardInput(const Input &in);
void drawAir();       void airInput(const Input &in);
void drawCam();       void camInput(const Input &in);
void drawDiag();      void diagInput(const Input &in);
void drawBle();       void bleInput(const Input &in);
void drawBleGuard();  void bleGuardInput(const Input &in);
void drawSensors();   void sensorsInput(const Input &in);
void drawLog();       void logInput(const Input &in);
void drawSettings();  void settingsInput(const Input &in);
void drawDF();        void dfInput(const Input &in);
void drawAlerts();    void alertsInput(const Input &in);
void drawFocus();     void focusInput(const Input &in);
void drawIR();        void irInput(const Input &in);
void drawIRFind();    void irFindInput(const Input &in);
void drawIRCustom();  void irCustomInput(const Input &in);
void drawIRUni();     void irUniInput(const Input &in);
void drawIRFiles();   void irFilesInput(const Input &in);
void drawSound();     void soundInput(const Input &in);
void soundEnter(); void soundLeave(); void soundTick();
void fftRun(float *re, float *im, int n);
void drawMotion();    void motionInput(const Input &in);
void motionEnter(); void motionLeave(); void motionTick();
bool motionGuardActive();
void nowBroadcastAlert(const char *msg);
// GPS
struct GpsData {
  bool fix = false;
  uint8_t quality = 0, satsUsed = 0, satsView = 0;
  double lat = 0, lon = 0;
  float alt = 0, speedKmh = 0, course = 0, hdop = 99;
  int64_t utc = 0;
  uint32_t lastFix = 0;
};
extern GpsData gps;
void gpsInit(); void gpsTick(); bool gpsOk(); String gpsStatusLine(); void gpsSuspend(bool s);
double distanceM(double lat1, double lon1, double lat2, double lon2);
void drawGps();       void gpsInput(const Input &in);
void drawWardrive();  void wardriveInput(const Input &in);
void wardriveTick(); void wardriveLeave();
void drawMap(); void mapInput(const Input &in); void mapEnter(); void mapTick(); bool mapActive();
void loraForEachPos(void (*cb)(const char *name, double lat, double lon));
// LoRa / sub-GHz (SX1262)
void loraInit(); void loraTick(); bool loraPresent(); String loraStatusLine();
void drawLora();      void loraInput(const Input &in);  void loraEnter();
void drawSubghz();    void subghzInput(const Input &in);
void subghzEnter(); void subghzLeave(); void subghzTick();
// Grove ENV
void drawEnv(); void envInput(const Input &in); void envEnter(); void envTick(); String envStatusLine();
// ESP-NOW
void drawNow(); void nowInput(const Input &in); void nowEnter(); void nowTick();
void wifiScanBegin(); void wifiScanPoll();
extern bool wifiScanning;

// ===================== НАЛАШТУВАННЯ / СХОВИЩЕ =====================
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

// ======================= МЕРЕЖА =======================
struct Dev {
  uint8_t mac[6];
  uint32_t ip;            // формат lwIP, 0 = невідомий
  int8_t rssi;
  float rssiF;
  uint32_t firstSeen, lastHeard, lastArp, pkts;
  // трафік (з ефіру)
  uint32_t upB, dnB, upP, dnP;
  uint32_t lUpB, lDnB, lUpP;
  float upRate, dnRate, upPps, baseUp;
  uint16_t upHist[30];    // вихідний трафік, сотні Б/с
  uint8_t hpos;
  uint8_t hvy, fld, spk;
  uint32_t lastAlert;
  // ARP-аналіз
  uint32_t arpWin;
  uint32_t arpBits[8];
  uint16_t arpReq;
  // ідентифікація
  char name[24];
  char info[36];
  uint8_t namePrio;
  bool present, newNotified;
  uint32_t suspT;        // остання підозріла активність (millis), 0 = нема
  uint8_t suspSev;
  uint32_t dhcpWin;
  uint8_t dhcpN;
  uint32_t nulP, lNulP, rtyP, lRtyP;  // keep-alive (null) кадри і повтори
  float nulPps, rtyPct;
  uint8_t stk;
};
constexpr int MAX_DEV = 48;
extern Dev devs[MAX_DEV];
extern volatile int devCount;
extern portMUX_TYPE devMux;
extern Dev devView[MAX_DEV];
extern int devViewN;
void devSnapshot();
void devClear();
int devFindByIp(uint32_t ip);  // у devView

extern volatile bool bssidValid;
extern uint8_t bssid[6];
extern uint32_t gwIp;
extern uint8_t gwMac[6];
extern volatile bool gwMacValid;

const char *vendorOf(const uint8_t *m);
bool isCamVendor(const uint8_t *m);
bool isIotVendor(const uint8_t *m);
String macStr(const uint8_t *m);
String devLabel(const Dev &d);   // ім'я або IP або MAC

void netInit();
void snifferEnable(bool on);
void onConnected();
extern volatile bool gotIp;
extern volatile uint8_t lastDiscReason;
extern String connSsid, pendPass;
extern uint32_t connStart;
extern bool connFailed;
extern String connError;
void startConnect(const String &ssid, const String &pass);
bool wifiConnected();
void wifiSuspend();
void wifiResume();
bool wifiSuspended();

extern volatile bool arpRunning;
extern volatile int arpProgress;
void arpStart();
void arpStop();
extern volatile bool resolverRunning;
void resolverStart();
void guardTick();  // 1 Гц
extern volatile uint32_t connDeauthCnt;
extern float deauthRate;
void sendWol(const uint8_t *mac);
bool exportDevices();

// ping
struct PingStat {
  esp_ping_handle_t h = nullptr;
  uint32_t ip = 0;
  volatile uint32_t ok = 0, fail = 0, last = 0;
  uint32_t mn = 0, mx = 0;
  float avg = 0, jit = 0;
  uint16_t hist[60] = {0};   // 0 = втрата/нема
  int hpos = 0;
  uint64_t lossBits = 0;
  int lossN = 0;
};
extern PingStat pTrack, pGw, pNet;
void pingStart(PingStat &ps, uint32_t ip, int rate);
void pingStop(PingStat &ps);
float pingLoss(const PingStat &ps);

// ======================= ПІДОЗРЮВАНІ / ПОСИЛЕНИЙ МОНІТОРИНГ =======================
enum SusReason : uint8_t {
  SR_MITM, SR_IPCONF, SR_SCAN, SR_ARPFLOOD, SR_ROGUEDHCP, SR_HEAVY, SR_BOT, SR_FLOOD, SR_SPIKE, SR_NEW,
  SR_DHCPLOOP, SR_STUCK, SR_COUNT
};
void suspectMark(const uint8_t *mac, uint32_t ip, uint8_t reason, const char *detail);
int suspectCount();
void openFocus(const uint8_t *mac, uint32_t ip, Screen back);
bool focusActive();
bool focusMacOf(uint8_t *mac);
void focusSniff(const uint8_t *f, int len, int8_t rssi);
void focusEth(const uint8_t *e, int len);
void focusTick();
void focusEnter();
void focusLeave();
extern PingStat pFocus;

// ======================= ТРЕКЕР =======================
enum TgtType : uint8_t { T_NONE = 0, T_WIFI = 1, T_BLE = 2 };
extern volatile uint8_t targetType;
extern uint8_t targetMac[6];
extern uint32_t targetIp;
extern char targetName[24];
void pushSample(int8_t rssi);
void trackerReset();
void trackerTick();
void selectWifiTarget(const Dev &d);
void selectBleTarget(const uint8_t *addr, const char *name);
void openTracker();
void openInfo(Screen back);
float trackerRssi();  // NAN, якщо сигналу нема

// ======================= ПЕЛЕНГАТОР =======================
extern bool imuOk;
void imuInit();
void imuTick();
void dfPush(int8_t rssi);
void openDF(Screen back);
void dfEnter();
void dfLeave();

// ======================= ІЧ =======================
const char *irBrandName();
void irFindEnter();
void irFindTick();
void irCustomTick();
void irUniTick();
void irUniEnter();
void irFilesEnter();

// ======================= АНАЛІЗ ПРИСТРОЮ =======================
extern volatile bool probeRunning;
extern volatile int probeProgress;
extern uint32_t probeIp;
void probeStart(uint32_t ip);
bool probeTake(std::vector<String> &out);

// ======================= ДІАГНОСТИКА =======================
void diagStart();
void diagStop();

// ======================= ЕФІР (AIR) =======================
void airStart();
void airStop();
void airTick();
extern bool airActive;

// pcap
bool pcapStart(const char *tag);
void pcapStop();
void pcapPush(const uint8_t *data, uint16_t len, int8_t rssi);
extern volatile bool pcapActive;
extern volatile uint32_t pcapFrames, pcapDrops;
extern String pcapFile;

// ======================= BLE =======================
void bleStart();
void bleStop();
void bleTick();
extern bool bleScanning;
int bleCount();
uint32_t bleAdv();
int airApCount();
