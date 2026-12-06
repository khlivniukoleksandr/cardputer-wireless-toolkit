/*
 * Device Analyzer v3 — M5Stack Cardputer ADV (ESP32-S3)
 *
 * WiFi      — сканування мереж, підключення, збережені паролі
 * Devices   — клієнти мережі: IP/MAC/виробник/ім'я (ARP + DHCP/mDNS/SSDP/NetBIOS)
 * Tracker   — "гейгер" до Wi-Fi або BLE пристрою, оцінка відстані
 * Guard     — трафік по пристроях, підозри на ботнет/DDoS, ARP-скан, MITM, rogue DHCP, нові пристрої
 * Air       — аналізатор каналів, deauth-флуд, beacon-спам, Evil Twin, запис .pcap
 * CamFind   — пошук прихованих камер за постійним вихідним трафіком
 * Diag      — пінг роутера/інтернету, джитер, втрати, швидкість DNS
 * BLE       — сканер Bluetooth LE + трекер
 * BLEGuard  — детектор BLE-спаму (Flipper тощо) і трекерів-"хвостів" (AirTag/SmartTag/Tile)
 * Sensors   — BLE-термометри (pvvx/ATC/BTHome/MiBeacon)
 * IR        — пульт ТВ (366 пультів), Find my TV, універсальний, .ir з SD
 * Radio     — GPS, вардрайвінг (WiGLE), LoRa-чат Meshtastic, sub-GHz сканер, ESP-NOW чат (Cap LoRa868)
 * Датчики   — шумомір/спектр/ультразвукові маячки, рівень/вібрація/сторож, Grove ENV
 * Log       — журнал подій (також /DeviceAnalyzer/*.csv на SD)
 * Settings  — звук, екран, калібрування, вихід у Launcher
 *
 * Керування: ; . , / — стрілки, Enter — вибір, ` — назад. Те саме можна слати через Serial.
 */
#include "app.h"

SET_LOOP_TASK_STACK_SIZE(16 * 1024);

Screen scr = S_MENU;

static bool isBleScreen(Screen s) {
  return s == S_BLE || s == S_BLEGUARD || s == S_SENSORS || ((s == S_TRACK || s == S_DF) && targetType == T_BLE);
}

void go(Screen n) {
  Screen o = scr;
  if (o == n) return;
  Serial.printf("  go| %d -> %d\n", (int)o, (int)n);
  if (o == S_AIR) airStop();
  if (o == S_SOUND) soundLeave();
  if (o == S_MOTION) motionLeave();
  if (o == S_WARDRIVE) wardriveLeave();
  if (o == S_SUBGHZ) subghzLeave();
  if (o == S_DIAG) diagStop();
  auto pingScr = [](Screen s) { return s == S_TRACK || s == S_INFO || s == S_DF; };
  if (pingScr(o) && !pingScr(n)) pingStop(pTrack);
  if (o == S_DF) dfLeave();
  if (o == S_FOCUS) focusLeave();
  if (isBleScreen(o) && !isBleScreen(n)) { bleStop(); wifiResume(); gpsSuspend(false); }
  scr = n;
  if (n == S_AIR) airStart();
  if (n == S_SOUND) soundEnter();
  if (n == S_MOTION) motionEnter();
  if (n == S_LORA) loraEnter();
  if (n == S_ENV) envEnter();
  if (n == S_NOW) nowEnter();
  if (n == S_SUBGHZ) subghzEnter();
  if (n == S_DIAG) diagStart();
  if (isBleScreen(n) && !isBleScreen(o)) { wifiSuspend(); gpsSuspend(true); delay(50); bleStart(); }
  if ((n == S_TRACK || n == S_DF) && targetType == T_WIFI && targetIp && !pTrack.h) pingStart(pTrack, targetIp, cfg.pingRate);
  if (n == S_DF) dfEnter();
  if (n == S_FOCUS) focusEnter();
  if (n == S_IRFIND) irFindEnter();
  if (n == S_IRUNI) irUniEnter();
  if (n == S_IRFILES) irFilesEnter();
}

static void drawSplash() {
  canvas.fillSprite(C_BG);
  for (int k = 0; k < 4; k++) canvas.drawCircle(W / 2, 50, 10 + k * 12, lerp565(C_ACCENT, C_BG, k * 0.22f));
  canvas.fillCircle(W / 2, 50, 5, C_ACCENT2);
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextColor(C_TEXT);
  canvas.drawString("Device Analyzer", W / 2, 104);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString("v" APP_VERSION "  WiFi BLE IR LoRa toolkit", W / 2, 124);
  canvas.setTextDatum(top_left);
  canvas.pushSprite(&M5Cardputer.Display, 0, 0);
}

void setup() {
  auto mc = M5.config();
  M5Cardputer.begin(mc, true);
  Serial.begin(115200);
  setenv("TZ", "EET-2EEST,M3.5.0/3,M10.5.0/4", 1);  // Київ
  tzset();
  loadSettings();
  loadCreds();
  loadKnown();
  applyRotation();
  M5Cardputer.Display.setBrightness(cfg.brightness);
  M5Cardputer.Speaker.setVolume(cfg.volume);
  canvas.setColorDepth(16);
  canvas.createSprite(W, H);
  drawSplash();

  sdInit();
#ifdef HW_DIAG
  {
    extern void irSelfTest();
    irSelfTest();
    std::vector<String> fl;
    sdListFiles(APP_DIR, ".csv", fl);
    for (auto &f : fl) Serial.println("  sdfile " + f);
  }
#endif
  {
    const char *rr[] = {"unknown", "power-on", "ext", "software", "panic", "int-wdt", "task-wdt", "wdt", "deepsleep", "brownout", "sdio"};
    int r = (int)esp_reset_reason();
    sdAppend("sessions.csv", isoTime() + ",boot," APP_VERSION ",\"reset=" + String(r < 11 ? rr[r] : "other") +
                                 " heap=" + String(ESP.getFreeHeap()) + " sd=" + sdInfo() + "\"",
             "datetime,event,version,detail");
  }
  imuInit();
  gpsInit();
  loraInit();
  netInit();
  logEvent(EV_INFO, "BOOT", "Device Analyzer v%s, SD %s, %d saved WiFi", APP_VERSION, sdOk ? "ok" : "none",
           (int)creds.size());
  if (!creds.empty()) {  // автопідключення до останньої мережі
    connSsid = creds[0].ssid;
    pendPass = creds[0].pass;
    WiFi.begin(creds[0].ssid.c_str(), creds[0].pass.c_str());
  }
  delay(700);
}

void loop() {
  M5Cardputer.update();
  inputRepeatAll = scr == S_IR || scr == S_IRCUSTOM;
  Input in = readInput();
  uint32_t now = millis();

  // фонове (авто)підключення / реконект
  static bool wasConn = false;
  bool conn = wifiConnected();
  if (conn && !wasConn && scr != S_CONNECT && !airActive) {
    onConnected();
    toast("Connected to " + WiFi.SSID(), C_GOOD);
    static String scannedSsid;
    if (scannedSsid != WiFi.SSID() || devCount < 3) { scannedSsid = WiFi.SSID(); arpStart(); }
  }
  if (conn && wasConn && !bssidValid && !airActive) onConnected();
  if (!conn && wasConn && !airActive && !wifiSuspended()) toast("WiFi lost", C_BAD);
  wasConn = conn;

  if (in.any) {
    switch (scr) {
      case S_MENU: menuInput(in); break;
      case S_WIFI: wifiInput(in); break;
      case S_PASS: passInput(in); break;
      case S_CONNECT: connectInput(in); break;
      case S_DEVICES: devicesInput(in); break;
      case S_TRACK: trackInput(in); break;
      case S_INFO: infoInput(in); break;
      case S_GUARD: guardInput(in); break;
      case S_AIR: airInput(in); break;
      case S_CAM: camInput(in); break;
      case S_DIAG: diagInput(in); break;
      case S_BLE: bleInput(in); break;
      case S_BLEGUARD: bleGuardInput(in); break;
      case S_SENSORS: sensorsInput(in); break;
      case S_LOG: logInput(in); break;
      case S_SETTINGS: settingsInput(in); break;
      case S_DF: dfInput(in); break;
      case S_ALERTS: alertsInput(in); break;
      case S_FOCUS: focusInput(in); break;
      case S_IR: irInput(in); break;
      case S_IRFIND: irFindInput(in); break;
      case S_IRCUSTOM: irCustomInput(in); break;
      case S_IRUNI: irUniInput(in); break;
      case S_IRFILES: irFilesInput(in); break;
      case S_SOUND: soundInput(in); break;
      case S_MOTION: motionInput(in); break;
      case S_GPS: gpsInput(in); break;
      case S_WARDRIVE: wardriveInput(in); break;
      case S_LORA: loraInput(in); break;
      case S_ENV: envInput(in); break;
      case S_NOW: nowInput(in); break;
      case S_SUBGHZ: subghzInput(in); break;
    }
  }

  wifiScanPoll();
  connectPoll();
  trackerTick();
  airTick();
  if (scr == S_DF) imuTick();
  irFindTick();
  focusTick();
  irCustomTick();
  irUniTick();
  soundTick();
  motionTick();
  gpsTick();
  wardriveTick();
  mapTick();
  loraTick();
  subghzTick();
  envTick();
  nowTick();
  static uint32_t lastSec = 0;
  if (now - lastSec >= 1000) {
    lastSec = now;
    guardTick();
    bleTick();
  }
  eventsService();

  static uint32_t lastDraw = 0;
  if (now - lastDraw >= 40) {
    lastDraw = now;
    if (!mapActive()) canvas.fillSprite(C_BG);  // мапа перемальовує себе сама, коли треба
    switch (scr) {
      case S_MENU: drawMenu(); break;
      case S_WIFI: drawWifiList(); break;
      case S_PASS: drawPassword(); break;
      case S_CONNECT: drawConnect(); break;
      case S_DEVICES: drawDevices(); break;
      case S_TRACK: drawTrack(); break;
      case S_INFO: drawInfo(); break;
      case S_GUARD: drawGuard(); break;
      case S_AIR: drawAir(); break;
      case S_CAM: drawCam(); break;
      case S_DIAG: drawDiag(); break;
      case S_BLE: drawBle(); break;
      case S_BLEGUARD: drawBleGuard(); break;
      case S_SENSORS: drawSensors(); break;
      case S_LOG: drawLog(); break;
      case S_SETTINGS: drawSettings(); break;
      case S_DF: drawDF(); break;
      case S_ALERTS: drawAlerts(); break;
      case S_FOCUS: drawFocus(); break;
      case S_IR: drawIR(); break;
      case S_IRFIND: drawIRFind(); break;
      case S_IRCUSTOM: drawIRCustom(); break;
      case S_IRUNI: drawIRUni(); break;
      case S_IRFILES: drawIRFiles(); break;
      case S_SOUND: drawSound(); break;
      case S_MOTION: drawMotion(); break;
      case S_GPS: drawGps(); break;
      case S_WARDRIVE: drawWardrive(); break;
      case S_LORA: drawLora(); break;
      case S_ENV: drawEnv(); break;
      case S_NOW: drawNow(); break;
      case S_SUBGHZ: drawSubghz(); break;
    }
    drawToast();
    canvas.pushSprite(&M5Cardputer.Display, 0, 0);
  }

  static uint32_t lastLog = 0;
  if (now - lastLog >= 5000) {
    lastLog = now;
#ifdef HW_DIAG
    if (scr == S_MOTION) { extern void motionDiag(); motionDiag(); }
    { extern void gpsDiag(); gpsDiag(); extern void loraDiag(); loraDiag(); }
    if (scr == S_ENV) { extern void envDiag(); envDiag(); }
    if (mapActive()) { extern void mapDiag(); mapDiag(); }
    if (scr == S_NOW) { extern void nowDiag(); nowDiag(); }
#endif
    Serial.printf("[%lus] scr=%d wifi=%d devs=%d arp=%d%% tgt=%d heap=%u min=%u ble=%d/%d adv=%lu air=%d/%d\n",
                  (unsigned long)(now / 1000), (int)scr, (int)conn, (int)devCount, (int)arpProgress,
                  (int)targetType, (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (int)bleScanning, bleCount(), (unsigned long)bleAdv(), (int)airActive, airApCount());
  }
  delay(1);
}
