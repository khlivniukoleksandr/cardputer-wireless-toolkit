// WiFi: таблиця пристроїв, сніфер, ARP, пінг, підозрювані, ефір
#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <vector>
#include "esp_wifi.h"
#include "ping/ping_sock.h"
#include "screens.h"

void wifiScanBegin(); void wifiScanPoll();
extern bool wifiScanning;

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

// Підозрювані / посилений моніторинг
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

// Аналіз пристрою
extern volatile bool probeRunning;
extern volatile int probeProgress;
extern uint32_t probeIp;
void probeStart(uint32_t ip);
bool probeTake(std::vector<String> &out);

// Діагностика
void diagStart();
void diagStop();

// Ефір (AIR)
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
