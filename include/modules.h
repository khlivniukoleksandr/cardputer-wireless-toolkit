// Модулі радіо, датчиків, ІЧ і BLE
#pragma once
#include "net.h"

// Звук
void soundEnter();
void soundLeave();
void soundTick();
void fftRun(float *re, float *im, int n);

// Рух
void motionEnter();
void motionLeave();
void motionTick();
bool motionGuardActive();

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
void gpsInit();
void gpsTick();
bool gpsOk();
String gpsStatusLine();
void gpsSuspend(bool s);
double distanceM(double lat1, double lon1, double lat2, double lon2);
void wardriveTick();
void wardriveLeave();

// Мапа
void drawMap();
void mapInput(const Input &in);
void mapEnter();
void mapTick();
bool mapActive();

// LoRa і sub-GHz
void loraInit();
void loraEnter();
void loraTick();
String loraStatusLine();
void loraForEachPos(void (*cb)(const char *name, double lat, double lon));
void subghzEnter();
void subghzLeave();
void subghzTick();

// Датчики Grove
void envEnter();
void envTick();
String envStatusLine();

// ESP-NOW
void nowEnter();
void nowTick();
void nowBroadcastAlert(const char *msg);

// Трекер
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

// Пеленгатор
extern bool imuOk;
void imuInit();
void imuTick();
void dfPush(int8_t rssi);
void openDF(Screen back);
void dfEnter();
void dfLeave();

// ІЧ
const char *irBrandName();
void irFindEnter();
void irFindTick();
void irCustomTick();
void irUniTick();
void irUniEnter();
void irFilesEnter();

// BLE
void bleStart();
void bleStop();
void bleTick();
extern bool bleScanning;
int bleCount();
uint32_t bleAdv();
int airApCount();

#ifdef HW_DIAG
void irSelfTest();
void motionDiag();
void gpsDiag();
void loraDiag();
void subghzDiag();
void envDiag();
void mapDiag();
void nowDiag();
#endif
