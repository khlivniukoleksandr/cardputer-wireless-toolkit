// ESP-NOW: чат і тривоги між кількома Cardputer без роутера (до ~200 м на відкритому просторі).
// Широкомовні пакети на поточному WiFi-каналі (якщо підключено — канал роутера, інакше 1).
// Увага: broadcast ESP-NOW не шифрується — не пишіть секретів.
#include "app.h"
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const uint32_t MAGIC = 0x314E4144;  // "DAN1"
enum : uint8_t { NP_HELLO = 1, NP_TEXT = 2, NP_ALERT = 3 };

struct __attribute__((packed)) NowPkt {
  uint32_t magic;
  uint8_t type;
  uint32_t id;
  char name[12];
  char text[200];
};

struct RxItem {
  uint8_t mac[6];
  int8_t rssi;
  uint8_t len;
  NowPkt p;
};
static RxItem *rxq = nullptr;  // виділяється при старті ESP-NOW
static volatile uint8_t rxHead = 0, rxTail = 0;
static portMUX_TYPE rxMux = portMUX_INITIALIZER_UNLOCKED;

struct Peer {
  uint8_t mac[6];
  char name[12];
  int8_t rssi;
  uint32_t last;
  uint16_t msgs;
};
static std::vector<Peer> peers;
struct NMsg {
  String who;
  String text;
  bool mine, alert;
};
static std::vector<NMsg> nmsgs;
static bool nowOk = false;
static char myName[12];
static uint32_t lastHello = 0, nowRx = 0, nowTx = 0, seenIds[16];
static int seenPos = 0;
static String draft;
static uint8_t nView = 0;

static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len < 21 || len > (int)sizeof(NowPkt) || !rxq) return;
  uint32_t m;
  memcpy(&m, data, 4);
  if (m != MAGIC) return;
  portENTER_CRITICAL_ISR(&rxMux);
  uint8_t nh = (rxHead + 1) % 6;
  if (nh != rxTail) {
    RxItem &it = rxq[rxHead];
    memcpy(it.mac, info->src_addr, 6);
    it.rssi = info->rx_ctrl ? info->rx_ctrl->rssi : 0;
    it.len = len;
    memset(&it.p, 0, sizeof(it.p));
    memcpy(&it.p, data, len);
    rxHead = nh;
  }
  portEXIT_CRITICAL_ISR(&rxMux);
}

static bool nowStart() {
  if (nowOk) return true;
  if (WiFi.getMode() == WIFI_OFF || wifiSuspended()) return false;
  if (!wifiConnected()) esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
  if (!rxq) rxq = (RxItem *)calloc(6, sizeof(RxItem));
  if (!rxq) return false;
  if (esp_now_init() != ESP_OK) return false;
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t pi = {};
  memcpy(pi.peer_addr, BCAST, 6);
  pi.channel = 0;  // поточний канал
  pi.ifidx = WIFI_IF_STA;
  esp_now_add_peer(&pi);
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(myName, sizeof(myName), "CP-%02X%02X", mac[4], mac[5]);
  nowOk = true;
  Serial.printf("ESP-NOW: started as %s on ch %d\n", myName, (int)WiFi.channel());
  return true;
}

static bool nowSend(uint8_t type, const String &text) {
  if (!nowStart()) return false;
  NowPkt p = {};
  p.magic = MAGIC;
  p.type = type;
  p.id = esp_random();
  strlcpy(p.name, myName, sizeof(p.name));
  strlcpy(p.text, text.c_str(), sizeof(p.text));
  size_t len = offsetof(NowPkt, text) + strlen(p.text) + 1;
  seenIds[seenPos] = p.id;
  seenPos = (seenPos + 1) % 16;
  esp_err_t e = esp_now_send(BCAST, (uint8_t *)&p, len);
  if (e == ESP_ERR_ESPNOW_NOT_INIT) { nowOk = false; return false; }
  if (e == ESP_OK) nowTx++;
  return e == ESP_OK;
}

void nowBroadcastAlert(const char *msg) {
  if (nowSend(NP_ALERT, msg)) {
    // повтор: broadcast без підтверджень
    delay(30);
    nowSend(NP_ALERT, msg);
  }
}

static void addNMsg(const String &who, const String &t, bool mine, bool alert) {
  if (nmsgs.size() >= 30) nmsgs.erase(nmsgs.begin());
  nmsgs.push_back({who, t, mine, alert});
}

void nowTick() {
  // WiFi вимикали (BLE-екрани) — ESP-NOW треба запускати заново
  if (nowOk && (WiFi.getMode() == WIFI_OFF || wifiSuspended())) {
    esp_now_deinit();
    nowOk = false;
  }
  while (rxq && rxTail != rxHead) {
    RxItem it;
    portENTER_CRITICAL(&rxMux);
    it = rxq[rxTail];
    rxTail = (rxTail + 1) % 6;
    portEXIT_CRITICAL(&rxMux);
    bool dup = false;
    for (uint32_t s : seenIds) if (s == it.p.id) dup = true;
    if (dup) continue;
    seenIds[seenPos] = it.p.id;
    seenPos = (seenPos + 1) % 16;
    nowRx++;
    it.p.name[sizeof(it.p.name) - 1] = 0;
    it.p.text[sizeof(it.p.text) - 1] = 0;
    Peer *pr = nullptr;
    for (auto &p : peers) if (!memcmp(p.mac, it.mac, 6)) pr = &p;
    if (!pr) {
      if (peers.size() >= 16) peers.erase(peers.begin());
      Peer np = {};
      memcpy(np.mac, it.mac, 6);
      peers.push_back(np);
      pr = &peers.back();
      logEvent(EV_INFO, "NOW", "New ESP-NOW peer %s (%s)", it.p.name, macStr(it.mac).c_str());
    }
    strlcpy(pr->name, it.p.name, sizeof(pr->name));
    pr->rssi = it.rssi;
    pr->last = millis();
    if (it.p.type == NP_TEXT) {
      pr->msgs++;
      addNMsg(it.p.name, it.p.text, false, false);
      String q = it.p.text;
      q.replace("\"", "'");
      sdQueue("espnow_chat.csv", (isoTime() + "," + macStr(it.mac) + "," + it.p.name + "," + String(it.rssi) + ",\"" + q + "\"").c_str(),
              "datetime,mac,name,rssi,text");
      if (scr != S_NOW) toast(String(it.p.name) + ": " + it.p.text, C_ACCENT2, 3500);
      beep(2000, 50);
    } else if (it.p.type == NP_ALERT) {
      addNMsg(it.p.name, it.p.text, false, true);
      logEvent(EV_ALERT, "NOW", "%s: %s", it.p.name, it.p.text);
      toast(String("ALERT ") + it.p.name + ": " + it.p.text, C_BAD, 6000);
      alarmBeep();
    }
  }
  // привітання, поки відкритий екран, — щоб інші бачили нас у списку
  if (scr == S_NOW && millis() - lastHello > 8000) {
    lastHello = millis();
    nowSend(NP_HELLO, "");
  }
}

void nowEnter() {
  nowStart();
  lastHello = 0;
}

void drawNow() {
  drawHeader(nView ? "ESP-NOW PEERS" : "ESP-NOW CHAT");
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_right);
  canvas.setTextColor(C_DIM);
  canvas.drawString("ch" + String(WiFi.channel()) + " rx " + String(nowRx) + " tx " + String(nowTx), 236, 3);
  canvas.setTextDatum(top_left);
  if (!nowOk) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_BAD);
    canvas.drawString(wifiSuspended() ? "WiFi is paused (Bluetooth)" : "ESP-NOW not started", W / 2, 60);
    drawHint("`:back");
    return;
  }
  if (nView == 0) {
    int y = 96;
    for (int i = (int)nmsgs.size() - 1; i >= 0 && y >= 16; i--) {
      NMsg &m = nmsgs[i];
      String line = (m.mine ? String("me") : m.who) + ": " + m.text;
      canvas.setTextColor(m.alert ? C_BAD : m.mine ? C_ACCENT : C_TEXT);
      canvas.drawString(fit(line, 232), 4, y);
      y -= 10;
    }
    if (nmsgs.empty()) {
      canvas.setTextColor(C_DIM);
      canvas.drawString("Chat with other Cardputers nearby,", 4, 24);
      canvas.drawString("no router needed. You are " + String(myName) + ".", 4, 36);
      canvas.drawString("All units must be on the same WiFi", 4, 52);
      canvas.drawString("channel (same network, or none = ch1).", 4, 64);
      canvas.drawString("Motion guard alarms arrive here too.", 4, 80);
    }
    canvas.drawFastHLine(0, 106, W, C_PANEL2);
    canvas.setTextColor(C_TEXT);
    String d = "> " + draft + ((millis() / 400) % 2 ? "_" : " ");
    while (canvas.textWidth(d) > 236 && d.length() > 3) d = "> " + d.substring(3);
    canvas.drawString(d, 2, 110);
    drawHint("Enter:send Tab:peers `:back");
  } else {
    if (peers.empty()) {
      canvas.setTextDatum(middle_center);
      canvas.setTextColor(C_DIM);
      canvas.drawString("No other units heard yet", W / 2, 60);
      canvas.setTextDatum(top_left);
    }
    int r = 0;
    for (auto &p : peers) {
      int y = 18 + r++ * 12;
      if (y > 110) break;
      bool live = millis() - p.last < 30000;
      canvas.setTextColor(live ? C_TEXT : C_DIM);
      canvas.drawString(p.name, 4, y);
      canvas.setTextColor(C_DIM);
      canvas.drawString(macStr(p.mac), 70, y);
      canvas.setTextColor(p.rssi > -60 ? C_GOOD : p.rssi > -80 ? C_ACCENT : C_WARN);
      canvas.drawString(String(p.rssi), 180, y);
      canvas.setTextColor(C_DIM);
      canvas.setTextDatum(top_right);
      uint32_t s = (millis() - p.last) / 1000;
      canvas.drawString(s < 60 ? String(s) + "s" : String(s / 60) + "m", 236, y);
      canvas.setTextDatum(top_left);
    }
    drawHint("Tab:chat `:back");
  }
}

void nowInput(const Input &in) {
  if (in.back && (nView == 1 || draft.length() == 0)) { go(S_MENU); return; }
  if (in.tab) { nView ^= 1; return; }
  if (nView != 0) return;
  if (in.del && draft.length()) draft.remove(draft.length() - 1);
  for (char c : in.text)
    if (c >= 32 && c != '`' && draft.length() < 190) draft += c;
  if (in.enter && draft.length()) {
    if (nowSend(NP_TEXT, draft)) {
      addNMsg(myName, draft, true, false);
      String q = draft;
      q.replace("\"", "'");
      sdQueue("espnow_chat.csv", (isoTime() + ",me," + myName + ",0,\"" + q + "\"").c_str(), "datetime,mac,name,rssi,text");
      draft = "";
    } else toast("Send failed", C_BAD);
  }
}

#ifdef HW_DIAG
void nowDiag() {
  Serial.printf("  now| ok=%d name=%s ch=%d rx=%lu tx=%lu peers=%u msgs=%u\n", nowOk, myName, (int)WiFi.channel(),
                (unsigned long)nowRx, (unsigned long)nowTx, (unsigned)peers.size(), (unsigned)nmsgs.size());
}
#endif
