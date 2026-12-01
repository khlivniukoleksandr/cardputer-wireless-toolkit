// Глибокий аналіз пристрою: відкриті порти, HTTP-банер, здогадка про тип
#include "app.h"

struct PortInfo { uint16_t port; const char *name; };
static const PortInfo PORTS[] = {
  {80,"HTTP"},{443,"HTTPS"},{8000,"HTTP"},{8080,"HTTP"},{8081,"HTTP"},{8888,"HTTP"},
  {3000,"HTTP"},{5000,"HTTP"},{1883,"MQTT"},{6053,"ESPHome"},{6668,"Tuya"},{55443,"Yeelight"},
  {22,"SSH"},{23,"Telnet"},{21,"FTP"},{53,"DNS"},{139,"NetBIOS"},{445,"SMB"},{554,"RTSP"},
  {502,"Modbus"},{8009,"Cast"},{8443,"HTTPS"},{9999,"Kasa"},{62078,"iPhone"},{7000,"AirPlay"},
  {9100,"Printer"},{631,"IPP"},{5555,"ADB"},{8008,"Cast"},{1900,"UPnP"},{3389,"RDP"},{5900,"VNC"},
};
static bool isHttpPort(uint16_t p) {
  return p == 80 || p == 8000 || p == 8080 || p == 8081 || p == 8888 || p == 3000 || p == 5000 || p == 8008;
}

volatile bool probeRunning = false;
volatile int probeProgress = 0;
uint32_t probeIp = 0;
static std::vector<String> probeLines;
static SemaphoreHandle_t probeLock = nullptr;
static volatile bool probeFresh = false;

static String printable(const String &s, size_t maxLen) {
  String o;
  for (size_t i = 0; i < s.length() && o.length() < maxLen; i++) {
    char c = s[i];
    if (c == '\r') continue;
    if (c == '\n' || c == '\t') c = ' ';
    if (c < 32 || c > 126) c = '.';
    if (c == ' ' && o.endsWith(" ")) continue;
    o += c;
  }
  return o;
}
static String hdrVal(const String &hdrs, const char *name) {
  String low = hdrs; low.toLowerCase();
  String key = String("\n") + name + ":"; key.toLowerCase();
  int i = low.indexOf(key);
  if (i < 0) return "";
  int s = i + key.length();
  int e = hdrs.indexOf('\r', s);
  if (e < 0) e = hdrs.length();
  String v = hdrs.substring(s, e); v.trim();
  return v;
}
static void wrapInto(std::vector<String> &out, const String &prefix, const String &txt) {
  String s = prefix + txt;
  const int w = 38;
  out.push_back(s.substring(0, w));
  for (size_t i = w; i < s.length(); i += w - 1) out.push_back(" " + s.substring(i, i + w - 1));
}

static void probeTaskFn(void *) {
  std::vector<String> L;
  IPAddress ip(probeIp);
  String found, guessSrc;
  std::vector<uint16_t> open;
  int np = sizeof(PORTS) / sizeof(PORTS[0]);
  for (int k = 0; k < np; k++) {
    WiFiClient c;
    if (c.connect(ip, PORTS[k].port, 300)) {
      open.push_back(PORTS[k].port);
      found += String(PORTS[k].port) + "/" + PORTS[k].name + " ";
      c.stop();
    }
    probeProgress = (k + 1) * 70 / np;
  }
  wrapInto(L, "Open: ", found.length() ? found : String("none"));
  guessSrc += found;

  for (uint16_t port : open) {
    if (!isHttpPort(port)) continue;
    WiFiClient cl;
    if (!cl.connect(ip, port, 1500)) continue;
    cl.printf("GET / HTTP/1.1\r\nHost: %s\r\nUser-Agent: Cardputer\r\nConnection: close\r\n\r\n",
              ip.toString().c_str());
    String resp;
    uint32_t t0 = millis();
    while (millis() - t0 < 3000 && resp.length() < 3000) {
      while (cl.available() && resp.length() < 3000) resp += (char)cl.read();
      if (!cl.connected() && !cl.available()) break;
      delay(5);
    }
    cl.stop();
    if (!resp.startsWith("HTTP/")) { wrapInto(L, ":" + String(port) + " ", "not HTTP: " + printable(resp, 80)); continue; }
    int eol = resp.indexOf('\n');
    String st = resp.substring(0, eol); st.trim();
    L.push_back(":" + String(port) + " " + st);
    int he = resp.indexOf("\r\n\r\n");
    String hdrs = he > 0 ? resp.substring(0, he) : resp;
    String body = he > 0 ? resp.substring(he + 4) : "";
    String v;
    if ((v = hdrVal(hdrs, "Server")).length()) wrapInto(L, " Server: ", v);
    if ((v = hdrVal(hdrs, "Content-Type")).length()) wrapInto(L, " Type: ", v);
    if ((v = hdrVal(hdrs, "WWW-Authenticate")).length()) wrapInto(L, " Auth: ", v);
    if ((v = hdrVal(hdrs, "Location")).length()) wrapInto(L, " Location: ", v);
    String low = body; low.toLowerCase();
    int ts = low.indexOf("<title>"), te = low.indexOf("</title>");
    if (ts >= 0 && te > ts) wrapInto(L, " Title: ", printable(body.substring(ts + 7, te), 80));
    if (body.length()) wrapInto(L, " Body: ", printable(body, 200));
    guessSrc += " " + hdrs + " " + body.substring(0, 1500);
  }
  probeProgress = 90;
  devSnapshot();
  int di = devFindByIp(probeIp);
  if (di >= 0) guessSrc += String(" ") + devView[di].name + " " + devView[di].info + " " + vendorOf(devView[di].mac);

  String g = guessSrc; g.toLowerCase();
  struct Hint { const char *k, *v; };
  const Hint hints[] = {
    {"esphome","ESPHome device"},{"6053/","ESPHome device"},{"tasmota","Tasmota"},{"wled","WLED LED"},
    {"shelly","Shelly"},{"6668/","Tuya / Smart Life"},{"tuya","Tuya / Smart Life"},{"55443/","Yeelight lamp"},
    {"googlecast","Chromecast/Google"},{"8009/","Chromecast/Google"},{"airplay","AirPlay device"},
    {"7000/","AirPlay / Apple"},{"62078/","iPhone/iPad"},{"5555/","Android (ADB open!)"},
    {"printer","Printer"},{"9100/","Printer"},{"ipp","Printer"},{"554/","IP camera (RTSP)"},
    {"hikvision","Hikvision camera"},{"dahua","Dahua camera"},{"mjpeg","Camera"},{"esp32-cam","ESP32-CAM"},
    {"camera","Camera"},{"3389/","Windows PC (RDP)"},{"netbios","Windows/Samba PC"},{"445/","PC / NAS (SMB)"},
    {"22/","Linux / NAS"},{"samsung","Samsung"},{"lg ","LG TV"},{"android","Android"},{"iphone","iPhone"},
    {"53/","Router / DNS"},{"esp-async","DIY ESP web"},{"espressif","Espressif IoT"},{"esp32","ESP32 DIY"},
    {"esp8266","ESP8266 DIY"},
  };
  String guess = "?";
  for (auto &h : hints) if (g.indexOf(h.k) >= 0) { guess = h.v; break; }
  L.insert(L.begin(), "GUESS: " + guess);
  for (auto &ln : L) Serial.println("  probe| " + ln);

  xSemaphoreTake(probeLock, portMAX_DELAY);
  probeLines.swap(L);
  probeFresh = true;
  xSemaphoreGive(probeLock);
  probeProgress = 100;
  probeRunning = false;
  vTaskDelete(nullptr);
}

void probeStart(uint32_t ip) {
  if (!probeLock) probeLock = xSemaphoreCreateMutex();
  if (probeRunning || !ip || !wifiConnected()) return;
  probeIp = ip;
  probeRunning = true;
  probeProgress = 0;
  xTaskCreatePinnedToCore(probeTaskFn, "probe", 8192, nullptr, 1, nullptr, 0);
}

bool probeTake(std::vector<String> &out) {
  if (!probeFresh || !probeLock) return false;
  if (xSemaphoreTake(probeLock, 0) != pdTRUE) return false;
  out = probeLines;
  probeFresh = false;
  xSemaphoreGive(probeLock);
  return true;
}
