// Device Analyzer для M5Stack Cardputer ADV (ESP32-S3)
// Керування: ; . , / - стрілки, Enter - вибір, ` - назад. Ті самі клавіші працюють через Serial.
#include "app.h"

SET_LOOP_TASK_STACK_SIZE(16 * 1024);

Screen scr = S_MENU;

struct ScreenDef {
  void (*draw)();
  void (*input)(const Input &);
  void (*enter)();
  void (*leave)();
};
// порядок як в enum Screen
static const ScreenDef SCREENS[] = {
  {drawMenu, menuInput},                                        // S_MENU
  {drawWifiList, wifiInput},                                    // S_WIFI
  {drawPassword, passInput},                                    // S_PASS
  {drawConnect, connectInput},                                  // S_CONNECT
  {drawDevices, devicesInput},                                  // S_DEVICES
  {drawTrack, trackInput},                                      // S_TRACK
  {drawInfo, infoInput},                                        // S_INFO
  {drawGuard, guardInput},                                      // S_GUARD
  {drawAir, airInput, airStart, airStop},                       // S_AIR
  {drawCam, camInput},                                          // S_CAM
  {drawDiag, diagInput, diagStart, diagStop},                   // S_DIAG
  {drawBle, bleInput},                                          // S_BLE
  {drawBleGuard, bleGuardInput},                                // S_BLEGUARD
  {drawSensors, sensorsInput},                                  // S_SENSORS
  {drawLog, logInput},                                          // S_LOG
  {drawSettings, settingsInput},                                // S_SETTINGS
  {drawDF, dfInput, dfEnter, dfLeave},                          // S_DF
  {drawIR, irInput},                                            // S_IR
  {drawIRFind, irFindInput, irFindEnter},                       // S_IRFIND
  {drawIRCustom, irCustomInput},                                // S_IRCUSTOM
  {drawAlerts, alertsInput},                                    // S_ALERTS
  {drawFocus, focusInput, focusEnter, focusLeave},              // S_FOCUS
  {drawIRUni, irUniInput, irUniEnter},                          // S_IRUNI
  {drawIRFiles, irFilesInput, irFilesEnter},                    // S_IRFILES
  {drawSound, soundInput, soundEnter, soundLeave},              // S_SOUND
  {drawMotion, motionInput, motionEnter, motionLeave},          // S_MOTION
  {drawEnv, envInput, envEnter},                                // S_ENV
  {drawGps, gpsInput},                                          // S_GPS
  {drawWardrive, wardriveInput, nullptr, wardriveLeave},        // S_WARDRIVE
  {drawLora, loraInput, loraEnter},                             // S_LORA
  {drawSubghz, subghzInput, subghzEnter, subghzLeave},          // S_SUBGHZ
  {drawNow, nowInput, nowEnter},                                // S_NOW
};
static_assert(sizeof(SCREENS) / sizeof(SCREENS[0]) == S_COUNT, "SCREENS must match enum Screen");

static bool isBleScreen(Screen s) {
  return s == S_BLE || s == S_BLEGUARD || s == S_SENSORS || ((s == S_TRACK || s == S_DF) && targetType == T_BLE);
}

static bool isPingScreen(Screen s) { return s == S_TRACK || s == S_INFO || s == S_DF; }

void go(Screen n) {
  Screen o = scr;
  if (o == n) return;
  Serial.printf("  go| %d -> %d\n", (int)o, (int)n);
  if (isPingScreen(o) && !isPingScreen(n)) pingStop(pTrack);
  if (SCREENS[o].leave) SCREENS[o].leave();
  if (isBleScreen(o) && !isBleScreen(n)) { bleStop(); wifiResume(); gpsSuspend(false); }
  scr = n;
  if (isBleScreen(n) && !isBleScreen(o)) { wifiSuspend(); gpsSuspend(true); delay(50); bleStart(); }
  if ((n == S_TRACK || n == S_DF) && targetType == T_WIFI && targetIp && !pTrack.h) pingStart(pTrack, targetIp, cfg.pingRate);
  if (SCREENS[n].enter) SCREENS[n].enter();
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

  if (in.any) SCREENS[scr].input(in);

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
    SCREENS[scr].draw();
    drawToast();
    canvas.pushSprite(&M5Cardputer.Display, 0, 0);
  }

  static uint32_t lastLog = 0;
  if (now - lastLog >= 5000) {
    lastLog = now;
#ifdef HW_DIAG
    gpsDiag();
    loraDiag();
    if (scr == S_MOTION) motionDiag();
    if (scr == S_ENV) envDiag();
    if (scr == S_NOW) nowDiag();
    if (scr == S_SUBGHZ) subghzDiag();
    if (mapActive()) mapDiag();
#endif
    Serial.printf("[%lus] scr=%d wifi=%d devs=%d arp=%d%% tgt=%d heap=%u min=%u ble=%d/%d adv=%lu air=%d/%d\n",
                  (unsigned long)(now / 1000), (int)scr, (int)conn, (int)devCount, (int)arpProgress,
                  (int)targetType, (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (int)bleScanning, bleCount(), (unsigned long)bleAdv(), (int)airActive, airApCount());
  }
  delay(1);
}
