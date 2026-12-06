// GPS (Cap LoRa868: ATGM336H, UART G15 RX / G13 TX, 115200) і вардрайвінг у форматі WiGLE.
// Час з GPS виставляє годинник, якщо немає NTP.
#include "app.h"
#include <WiFi.h>

GpsData gps;
static bool gpsPresent = false;
static uint32_t gpsLastByte = 0, gpsSentences = 0;
static char nmea[100];
static int nmeaLen = 0;

// ---------------- розбір NMEA ----------------
static bool nmeaChecksum(const char *s) {
  const char *st = strchr(s, '*');
  if (!st || s[0] != '$') return false;
  uint8_t c = 0;
  for (const char *p = s + 1; p < st; p++) c ^= *p;
  return strtoul(st + 1, nullptr, 16) == c;
}
static int split(char *s, char **f, int max) {
  int n = 0;
  f[n++] = s;
  for (char *p = s; *p && n < max; p++)
    if (*p == ',' || *p == '*') { *p = 0; f[n++] = p + 1; }
  return n;
}
static double nmeaDeg(const char *v, const char *hemi) {
  if (!*v) return 0;
  double x = atof(v);
  int d = (int)(x / 100);
  double r = d + (x - d * 100) / 60.0;
  if (*hemi == 'S' || *hemi == 'W') r = -r;
  return r;
}
static int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

// супутники з GSV (для екрана)
struct Sat { uint8_t id, snr; char sys; };
static Sat sats[24], satsNew[24];
static int nSats = 0, nSatsNew = 0;

static void parse(char *s) {
  if (!nmeaChecksum(s)) return;
  gpsSentences++;
  char *f[24];
  int n = split(s, f, 24);
  const char *t = f[0] + 3;  // після "$GP"/"$GN"/"$BD"
  if (!strcmp(t, "RMC") && n > 9) {
    gps.fix = f[2][0] == 'A';
    if (gps.fix) {
      gps.lat = nmeaDeg(f[3], f[4]);
      gps.lon = nmeaDeg(f[5], f[6]);
      gps.speedKmh = atof(f[7]) * 1.852f;
      gps.course = atof(f[8]);
      gps.lastFix = millis();
    }
    if (strlen(f[1]) >= 6 && strlen(f[9]) == 6) {
      int hh = (f[1][0] - '0') * 10 + f[1][1] - '0', mi = (f[1][2] - '0') * 10 + f[1][3] - '0',
          ss = (f[1][4] - '0') * 10 + f[1][5] - '0';
      int dd = (f[9][0] - '0') * 10 + f[9][1] - '0', mo = (f[9][2] - '0') * 10 + f[9][3] - '0',
          yy = 2000 + (f[9][4] - '0') * 10 + f[9][5] - '0';
      if (yy > 2023) {
        gps.utc = daysFromCivil(yy, mo, dd) * 86400 + hh * 3600 + mi * 60 + ss;
        // годинник з GPS, якщо час ще не синхронізовано (немає WiFi/NTP)
        if (!timeSynced()) {
          struct timeval tv = {(time_t)gps.utc, 0};
          settimeofday(&tv, nullptr);
          logEvent(EV_INFO, "GPS", "Clock set from GPS");
        }
      }
    }
  } else if (!strcmp(t, "GGA") && n > 9) {
    gps.quality = atoi(f[6]);
    gps.satsUsed = atoi(f[7]);
    gps.hdop = atof(f[8]);
    gps.alt = atof(f[9]);
  } else if (!strcmp(t, "GSV") && n > 4) {
    int msg = atoi(f[2]);
    char sys = f[0][2];  // P=GPS, L=GLONASS, B/D=BeiDou, A=Galileo
    if (msg == 1 && sys == 'P') nSatsNew = 0;
    for (int i = 4; i + 3 < n && nSatsNew < 24; i += 4) {
      if (!*f[i]) continue;
      satsNew[nSatsNew++] = {(uint8_t)atoi(f[i]), (uint8_t)atoi(f[i + 3]), sys};
    }
    int total = atoi(f[1]);
    if (msg == total) {
      memcpy(sats, satsNew, sizeof(Sat) * nSatsNew);
      nSats = nSatsNew;
      int v = 0;
      for (int i = 0; i < nSats; i++) v++;
      gps.satsView = v;
    }
  }
}

static void trackTick();
void gpsInit() {
  Serial1.setRxBufferSize(1024);
  Serial1.begin(115200, SERIAL_8N1, 15, 13);
}

void gpsTick() {
  while (Serial1.available()) {
    char c = Serial1.read();
    gpsLastByte = millis();
    if (c == '$') nmeaLen = 0;
    if (c == '\r' || c == '\n') {
      if (nmeaLen > 6) {
        nmea[nmeaLen] = 0;
        parse(nmea);
      }
      nmeaLen = 0;
    } else if (nmeaLen < (int)sizeof(nmea) - 1) nmea[nmeaLen++] = c;
  }
  bool p = gpsLastByte && millis() - gpsLastByte < 3000 && gpsSentences > 2;
  if (p != gpsPresent) {
    gpsPresent = p;
    Serial.printf("GPS: %s\n", p ? "module detected" : "lost");
  }
  if (gps.fix && millis() - gps.lastFix > 5000) gps.fix = false;
  trackTick();
}

bool gpsOk() { return gpsPresent; }

// на BLE-екранах купи обмаль: звільнити UART-драйвер GPS (~2.5 КБ)
void gpsSuspend(bool s) {
  static bool susp = false;
  if (s == susp) return;
  susp = s;
  if (s) Serial1.end();
  else gpsInit();
}

String gpsStatusLine() {
  if (!gpsPresent) return "no GPS module";
  if (gps.fix) return "GPS fix, " + String(gps.satsUsed) + " sats";
  return "GPS searching (" + String(gps.satsView) + " in view)";
}

double distanceM(double lat1, double lon1, double lat2, double lon2) {
  double r = 6371000, p1 = lat1 * PI / 180, p2 = lat2 * PI / 180, dp = p2 - p1, dl = (lon2 - lon1) * PI / 180;
  double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  return 2 * r * atan2(sqrt(a), sqrt(1 - a));
}

// ---------------- екран GPS ----------------
static bool trackOn = false;
static String trackFile;
static uint32_t trackLast = 0, trackPts = 0;
static double trackDist = 0, tLat = 0, tLon = 0;

static void trackTick() {
  if (!trackOn || !gps.fix || millis() - trackLast < 2000) return;
  trackLast = millis();
  if (tLat != 0) trackDist += distanceM(tLat, tLon, gps.lat, gps.lon);
  tLat = gps.lat;
  tLon = gps.lon;
  char b[120];
  snprintf(b, sizeof(b), "%s,%.7f,%.7f,%.1f,%.1f,%d,%.1f", isoTime().c_str(), gps.lat, gps.lon, gps.alt, gps.speedKmh,
           gps.satsUsed, gps.hdop);
  sdAppend(trackFile.c_str(), b, "datetime,lat,lon,alt_m,speed_kmh,sats,hdop");
  trackPts++;
}

static bool mapView = false;
bool mapActive() { return scr == S_GPS && mapView; }

void drawGps() {
  if (mapView) { drawMap(); return; }
  drawHeader("GPS");
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  if (!gpsPresent) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_BAD);
    canvas.drawString("No GPS data on G15/G13", W / 2, 50);
    canvas.setTextColor(C_DIM);
    canvas.drawString("Attach Cap LoRa868 (GPS) to the EXT port", W / 2, 66);
    drawHint("Tab:map `:back");
    return;
  }
  uint16_t col = gps.fix ? C_GOOD : C_WARN;
  canvas.setTextColor(col);
  canvas.setFont(&fonts::Font2);
  canvas.drawString(gps.fix ? (gps.quality == 2 ? "3D FIX (DGPS)" : "FIX") : "SEARCHING...", 4, 16);
  canvas.setFont(&fonts::Font0);
  canvas.setTextColor(C_TEXT);
  if (gps.fix) {
    canvas.drawString(String(gps.lat, 6) + "  " + String(gps.lon, 6), 4, 34);
    canvas.drawString("alt " + String(gps.alt, 0) + " m  " + String(gps.speedKmh, 1) + " km/h  " + String((int)gps.course) + "\xB0", 4, 45);
  } else {
    canvas.setTextColor(C_DIM);
    canvas.drawString("Go outside / near a window.", 4, 34);
    canvas.drawString("Cold start can take 1-5 minutes.", 4, 45);
  }
  canvas.setTextColor(C_DIM);
  canvas.drawString("sats " + String(gps.satsUsed) + "/" + String(gps.satsView) + "  hdop " + String(gps.hdop, 1), 4, 56);
  if (gps.utc) {
    time_t t = gps.utc;
    struct tm tmv;
    localtime_r(&t, &tmv);
    char b[24];
    strftime(b, sizeof(b), "%H:%M:%S %d.%m", &tmv);
    canvas.setTextDatum(top_right);
    canvas.drawString(b, 236, 18);
    canvas.setTextDatum(top_left);
  }
  // супутники: смужки SNR
  const int by = 112, bh = 40;
  int n = min(nSats, 24);
  for (int i = 0; i < n; i++) {
    int x = 4 + i * 10;
    int h = constrain(sats[i].snr * bh / 50, 1, bh);
    uint16_t c = sats[i].snr >= 35 ? C_GOOD : sats[i].snr >= 25 ? C_ACCENT2 : sats[i].snr > 0 ? C_WARN : C_PANEL2;
    canvas.fillRect(x, by - h, 8, h, c);
  }
  canvas.setTextColor(trackOn ? C_BAD : C_DIM);
  canvas.setTextDatum(top_right);
  canvas.drawString(trackOn ? "REC " + String(trackPts) + " pts " + String(trackDist / 1000, 2) + " km" : String("track off"), 236, 34);
  canvas.setTextDatum(top_left);
  drawHint(trackOn ? "Tab:map L:stop track `:back" : "Tab:map L:record track `:back");
}

void gpsInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.tab) {
    mapView = !mapView;
    if (mapView) { mapEnter(); toast("+/-:zoom  arrows:pan  F:follow", C_ACCENT, 2500); }
    return;
  }
  if (mapView && !key(in, 'l')) { mapInput(in); return; }
  if (key(in, 'l')) {
    if (trackOn) {
      trackOn = false;
      logEvent(EV_INFO, "GPS", "Track saved: %lu points, %.2f km", (unsigned long)trackPts, trackDist / 1000);
      toast("Track saved", C_GOOD);
    } else {
      if (!sdOk && !sdInit()) { toast("No SD card", C_BAD); return; }
      trackFile = sdNextName("track", "csv");
      trackFile = trackFile.substring(String(APP_DIR).length() + 1);
      trackOn = true;
      trackPts = 0;
      trackDist = 0;
      tLat = tLon = 0;
      toast("Recording track");
    }
  }
}

// ---------------- вардрайвінг (WiGLE CSV) ----------------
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
    if (!gps.fix) continue;  // без координат WiGLE запис не має сенсу — запишемо, коли буде фікс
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
             max(3.0f, gps.hdop * 5), "");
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
  uint16_t gc = !gpsPresent ? C_BAD : gps.fix ? C_GOOD : C_WARN;
  canvas.setTextColor(gc);
  canvas.drawString(!gpsPresent ? "GPS: no module" : gps.fix ? "GPS fix " + String(gps.satsUsed) + " sats" : String("GPS: waiting for fix..."), 4, 16);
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
  canvas.drawString("networks logged", 4 + canvas.textWidth("0") * 0 + 70, 34);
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

#ifdef HW_DIAG
void gpsDiag() {
  Serial.printf("  gps| present=%d sent=%lu fix=%d q=%d sats=%d/%d hdop=%.1f lat=%.6f lon=%.6f alt=%.0f utc=%lld wd=%d new=%lu scans=%lu\n",
                gpsPresent, (unsigned long)gpsSentences, gps.fix, gps.quality, gps.satsUsed, gps.satsView, gps.hdop, gps.lat,
                gps.lon, gps.alt, (long long)gps.utc, wdOn, (unsigned long)wdNew, (unsigned long)wdScans);
}
#endif
