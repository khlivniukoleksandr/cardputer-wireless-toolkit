// Вардрайвінг: мережі WiFi з координатами у форматі WiGLE CSV
#include "app.h"

static bool wdOn = false;
static String wdFile;
static uint32_t wdNew = 0, wdSeen = 0, wdOpen = 0, wdScans = 0, wdNoFix = 0;
static std::vector<uint32_t> wdHash;  // відомі BSSID у цій сесії
static uint32_t wdLastScan = 0;
static bool wdScanning = false;
struct WdLast { char ssid[22]; int8_t rssi; uint8_t enc; uint8_t ch; };
static WdLast wdLast[6];
static int wdLastN = 0;

static const char *authStr(wifi_auth_mode_t a) {
  switch (a) {
    case WIFI_AUTH_OPEN: return "[ESS]";
    case WIFI_AUTH_WEP: return "[WEP][ESS]";
    case WIFI_AUTH_WPA_PSK: return "[WPA-PSK-CCMP+TKIP][ESS]";
    case WIFI_AUTH_WPA2_PSK: return "[WPA2-PSK-CCMP][ESS]";
    case WIFI_AUTH_WPA_WPA2_PSK: return "[WPA-PSK-CCMP+TKIP][WPA2-PSK-CCMP+TKIP][ESS]";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "[WPA2-EAP-CCMP][ESS]";
    case WIFI_AUTH_WPA3_PSK: return "[WPA3-SAE-CCMP][ESS]";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "[WPA2-PSK-CCMP][WPA3-SAE-CCMP][ESS]";
    default: return "[ESS]";
  }
}

static void wdStart() {
  if (!sdOk && !sdInit()) { toast("No SD card", C_BAD); return; }
  wdFile = sdNextName("wigle", "csv");
  wdFile = wdFile.substring(String(APP_DIR).length() + 1);
  String hdr = "WigleWifi-1.6,appRelease=" APP_VERSION ",model=Cardputer ADV,release=" APP_VERSION
               ",device=DeviceAnalyzer,display=ST7789,board=ESP32-S3,brand=M5Stack,star=Sol,body=3,subBody=0\r\n"
               "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,CurrentLongitude,AltitudeMeters,"
               "AccuracyMeters,RCOIs,MfgrId,Type";
  sdWriteText(wdFile, hdr + "\r\n");
  wdHash.clear();
  wdHash.reserve(256);
  wdNew = wdSeen = wdOpen = wdScans = wdNoFix = 0;
  wdLastN = 0;
  wdOn = true;
  wdLastScan = 0;
  snifferEnable(false);
  logEvent(EV_INFO, "WARDR", "Wardriving -> %s", wdFile.c_str());
}
static void wdStop() {
  if (!wdOn) return;
  wdOn = false;
  if (wdScanning) { WiFi.scanDelete(); wdScanning = false; }
  if (wifiConnected()) snifferEnable(true);
  logEvent(EV_INFO, "WARDR", "Wardriving stopped: %lu networks", (unsigned long)wdNew);
}
void wardriveLeave() { wdStop(); }

void wardriveTick() {
  if (!wdOn) return;
  uint32_t now = millis();
  if (!wdScanning) {
    if (now - wdLastScan < 2500) return;
    if (WiFi.scanNetworks(true, true, false, 110) == WIFI_SCAN_FAILED) return;
    wdScanning = true;
    return;
  }
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  wdScanning = false;
  wdLastScan = now;
  if (n < 0) return;
  wdScans++;
  if (!gps.fix) wdNoFix++;
  String batch;
  for (int i = 0; i < n; i++) {
    uint8_t *b = WiFi.BSSID(i);
    uint32_t h = 2166136261u;
    for (int k = 0; k < 6; k++) h = (h ^ b[k]) * 16777619u;
    wdSeen++;
    if (std::find(wdHash.begin(), wdHash.end(), h) != wdHash.end()) continue;
    if (!gps.fix) continue;  // без координат WiGLE запис не має сенсу - запишемо, коли буде фікс
    wdHash.push_back(h);
    wdNew++;
    wifi_auth_mode_t a = WiFi.encryptionType(i);
    if (a == WIFI_AUTH_OPEN) wdOpen++;
    String ssid = WiFi.SSID(i);
    ssid.replace(",", " ");
    ssid.replace("\"", "'");
    int ch = WiFi.channel(i);
    char line[220];
    snprintf(line, sizeof(line), "%s,%s,%s,%s,%d,%d,%d,%.7f,%.7f,%.1f,%.1f,,,WIFI", macStr(b).c_str(), ssid.c_str(), authStr(a),
             isoTime().c_str(), ch, ch == 14 ? 2484 : 2407 + ch * 5, (int)WiFi.RSSI(i), gps.lat, gps.lon, gps.alt,
             max(3.0f, gps.hdop * 5));
    batch += line;
    batch += "\r\n";
    WdLast &L = wdLast[wdLastN % 6];
    strlcpy(L.ssid, ssid.length() ? ssid.c_str() : "(hidden)", sizeof(L.ssid));
    L.rssi = WiFi.RSSI(i);
    L.enc = a;
    L.ch = ch;
    wdLastN++;
  }
  WiFi.scanDelete();
  if (batch.length()) {
    batch.remove(batch.length() - 2);
    sdAppend(wdFile.c_str(), batch);
  }
}

void drawWardrive() {
  drawHeader("WARDRIVING");
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  uint16_t gc = !gpsOk() ? C_BAD : gps.fix ? C_GOOD : C_WARN;
  canvas.setTextColor(gc);
  canvas.drawString(!gpsOk() ? "GPS: no module" : gps.fix ? "GPS fix " + String(gps.satsUsed) + " sats" : String("GPS: waiting for fix..."), 4, 16);
  if (!wdOn) {
    canvas.setTextColor(C_TEXT);
    canvas.drawString("Logs every WiFi network you pass with", 4, 32);
    canvas.drawString("its GPS position (WiGLE CSV on SD).", 4, 43);
    canvas.setTextColor(C_DIM);
    canvas.drawString("Upload to wigle.net or open in QGIS.", 4, 58);
    canvas.drawString("WiFi monitoring pauses while logging.", 4, 69);
    canvas.fillRoundRect(70, 86, 100, 20, 10, C_ACCENT);
    canvas.setTextColor(C_BG);
    canvas.setTextDatum(middle_center);
    canvas.setFont(&fonts::Font2);
    canvas.drawString("START", W / 2, 96);
    drawHint("Enter:start `:back");
    return;
  }
  canvas.setTextDatum(top_right);
  canvas.setTextColor(C_BAD);
  canvas.drawString((millis() / 500) % 2 ? "REC" : "", 236, 16);
  canvas.setTextDatum(top_left);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextColor(C_TEXT);
  canvas.drawString(String(wdNew), 4, 28);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_DIM);
  canvas.drawString("networks logged", 74, 34);
  canvas.drawString("open " + String(wdOpen) + "  scans " + String(wdScans) + (wdNoFix ? "  no-fix " + String(wdNoFix) : String("")), 4, 50);
  int rows = min(wdLastN, 5);
  for (int r = 0; r < rows; r++) {
    WdLast &L = wdLast[(wdLastN - 1 - r) % 6];
    int y = 62 + r * 11;
    canvas.setTextColor(L.enc == WIFI_AUTH_OPEN ? C_WARN : C_TEXT);
    canvas.drawString(fit(L.ssid, 150), 4, y);
    canvas.setTextColor(C_DIM);
    canvas.drawString("ch" + String(L.ch) + " " + String(L.rssi), 180, y);
  }
  drawHint(("Enter:stop  " + wdFile.substring(wdFile.lastIndexOf('/') + 1)).c_str());
}

void wardriveInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.enter) {
    if (wdOn) { wdStop(); toast("Saved " + String(wdNew) + " networks", C_GOOD); }
    else wdStart();
  }
}
