// LoRa (Cap LoRa868, SX1262): чат, сумісний з Meshtastic (EU_868 LongFast, канал за замовчуванням),
// і sub-GHz сканер ефіру (RSSI-розгортка 863-870 / 433 МГц, водоспад, журнал активності).
// SX1262 сидить на одній SPI-шині з SD-карткою: усі транзакції під м'ютексом SD.
#include "app.h"
#include <RadioLib.h>
#include <WiFi.h>
#include "aes/esp_aes.h"
#include <esp_mac.h>

SPIClass &sdBus();
void sdBusLock();
void sdBusUnlock();

class SharedHal : public ArduinoHal {
 public:
  SharedHal() : ArduinoHal(sdBus(), SPISettings(8000000, MSBFIRST, SPI_MODE0)) {}
  void spiBegin() override {}  // шину запускає sdInit()
  void spiEnd() override {}
  void spiBeginTransaction() override {
    sdBusLock();
    sdBus().beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  }
  void spiEndTransaction() override {
    sdBus().endTransaction();
    sdBusUnlock();
  }
};

// доступ до setRx() без перенастроювання пакета/IRQ — для швидкої розгортки
class Radio : public SX1262 {
 public:
  using SX1262::SX1262;
  int16_t rxRaw() { return setRx(RADIOLIB_SX126X_RX_TIMEOUT_INF); }
  Module *mod() { return getMod(); }
};
static SharedHal *hal = nullptr;
static Radio *radio = nullptr;
static bool loraOk = false;
enum RMode : uint8_t { RM_OFF, RM_MESH, RM_SCAN };
static RMode rmode = RM_OFF;
static volatile bool rxFlag = false;
static void IRAM_ATTR onDio1() { rxFlag = true; }

// ---------------- Meshtastic ----------------
static const uint8_t PSK[16] = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
                                0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};
static const char *CH_NAME = "LongFast";
static const float MESH_FREQ = 869.525f;
static uint8_t chHash = 0;
static uint32_t myNode = 0;
static char myLong[24], myShort[5];

struct MNode {
  uint32_t num;
  char sn[5];
  char ln[25];
  int16_t rssi;
  float snr;
  uint32_t last;
  int32_t lat, lon;
  bool pos;
  uint8_t hops;
  uint16_t pkts;
};
static std::vector<MNode> nodes;
struct Msg {
  uint32_t from;
  uint32_t t;
  int16_t rssi;
  bool mine;
  String text;
};
static std::vector<Msg> msgs;
static uint32_t rxPkts = 0, rxOther = 0, rxBad = 0, txPkts = 0, unread = 0;
static uint32_t seen[32];
static int seenPos = 0;
static int16_t lastRssi = 0;
static float lastSnr = 0;
static uint32_t lastNodeInfo = 0;

static void aesCtr(uint32_t from, uint32_t id, uint8_t *buf, size_t len) {
  esp_aes_context ctx;
  esp_aes_init(&ctx);
  esp_aes_setkey(&ctx, PSK, 128);
  uint8_t ctr[16] = {0}, ks[16];
  memcpy(ctr, &id, 4);  // packetId як uint64 LE
  memcpy(ctr + 8, &from, 4);
  for (size_t off = 0; off < len; off += 16) {
    esp_aes_crypt_ecb(&ctx, ESP_AES_ENCRYPT, ctr, ks);
    for (size_t i = 0; i < 16 && off + i < len; i++) buf[off + i] ^= ks[i];
    for (int i = 15; i >= 12; i--)  // лічильник: big-endian у кінці блоку
      if (++ctr[i]) break;
  }
  esp_aes_free(&ctx);
}

// мінімальний protobuf
struct PbField {
  uint32_t tag;
  uint8_t wt;
  uint64_t v;
  const uint8_t *p;
  size_t len;
};
static bool pbNext(const uint8_t *&p, const uint8_t *end, PbField &f) {
  auto varint = [&](uint64_t &out) {
    out = 0;
    for (int s = 0; p < end && s < 64; s += 7) {
      uint8_t b = *p++;
      out |= (uint64_t)(b & 0x7F) << s;
      if (!(b & 0x80)) return true;
    }
    return false;
  };
  if (p >= end) return false;
  uint64_t k;
  if (!varint(k)) return false;
  f.tag = k >> 3;
  f.wt = k & 7;
  f.p = nullptr;
  f.len = 0;
  if (f.wt == 0) return varint(f.v);
  if (f.wt == 1) { if (end - p < 8) return false; memcpy(&f.v, p, 8); p += 8; return true; }
  if (f.wt == 5) { if (end - p < 4) return false; f.v = 0; memcpy(&f.v, p, 4); p += 4; return true; }
  if (f.wt == 2) {
    uint64_t l;
    if (!varint(l) || l > (uint64_t)(end - p)) return false;
    f.p = p;
    f.len = l;
    p += l;
    return true;
  }
  return false;
}
static void pbVarint(std::vector<uint8_t> &o, uint64_t v) {
  while (v >= 0x80) { o.push_back((v & 0x7F) | 0x80); v >>= 7; }
  o.push_back(v);
}
static void pbBytes(std::vector<uint8_t> &o, uint32_t tag, const void *d, size_t n) {
  pbVarint(o, tag << 3 | 2);
  pbVarint(o, n);
  o.insert(o.end(), (const uint8_t *)d, (const uint8_t *)d + n);
}
static void pbFixed32(std::vector<uint8_t> &o, uint32_t tag, uint32_t v) {
  pbVarint(o, tag << 3 | 5);
  for (int i = 0; i < 4; i++) o.push_back(v >> (8 * i));
}

static MNode *nodeGet(uint32_t num, bool create) {
  for (auto &n : nodes) if (n.num == num) return &n;
  if (!create) return nullptr;
  if (nodes.size() >= 48) {  // витіснити найстаріший
    size_t o = 0;
    for (size_t i = 1; i < nodes.size(); i++) if (nodes[i].last < nodes[o].last) o = i;
    nodes.erase(nodes.begin() + o);
  }
  MNode n = {};
  n.num = num;
  snprintf(n.sn, sizeof(n.sn), "%04x", (unsigned)(num & 0xFFFF));
  snprintf(n.ln, sizeof(n.ln), "!%08x", (unsigned)num);
  nodes.push_back(n);
  return &nodes.back();
}
String nodeName(uint32_t num) {
  if (num == myNode) return myShort;
  MNode *n = nodeGet(num, false);
  return n ? String(n->ln) : "!" + String(num, HEX);
}
static void copyStr(char *dst, size_t cap, const PbField &f) {
  size_t n = min(f.len, cap - 1);
  memcpy(dst, f.p, n);
  dst[n] = 0;
}

static void addMsg(uint32_t from, const String &text, int16_t rssi, bool mine) {
  if (msgs.size() >= 40) msgs.erase(msgs.begin());
  msgs.push_back({from, (uint32_t)millis(), rssi, mine, text});
}

static void handleData(uint32_t from, uint32_t to, uint8_t hops, const uint8_t *d, size_t n) {
  const uint8_t *p = d, *end = d + n;
  PbField f;
  uint32_t port = 0;
  const uint8_t *pl = nullptr;
  size_t plen = 0;
  while (pbNext(p, end, f)) {
    if (f.tag == 1 && f.wt == 0) port = f.v;
    else if (f.tag == 2 && f.wt == 2) { pl = f.p; plen = f.len; }
  }
  if (!pl && port != 1) return;
  MNode *nd = nodeGet(from, true);
  if (port == 1) {  // TEXT_MESSAGE_APP
    String t;
    for (size_t i = 0; i < plen; i++) t += (char)pl[i];
    addMsg(from, t, lastRssi, false);
    String who = nd->ln;
    logEvent(EV_INFO, "LORA", "%s%s: %s", who.c_str(), to == 0xFFFFFFFF ? "" : " (DM)", t.c_str());
    String q = t;
    q.replace("\"", "'");
    sdQueue("lora_chat.csv",
            (isoTime() + "," + String(from, HEX) + ",\"" + who + "\"," + String(lastRssi) + "," + String(lastSnr, 1) + "," +
                String(hops) + ",\"" + q + "\"")
                .c_str(),
            "datetime,from,name,rssi,snr,hops,text");
    if (scr != S_LORA) {
      unread++;
      toast("LoRa " + String(nd->sn) + ": " + t, C_ACCENT2, 3500);
    }
    beep(1800, 60);
  } else if (port == 4) {  // NODEINFO_APP → User
    const uint8_t *q = pl, *qe = pl + plen;
    bool fresh = !strncmp(nd->ln, "!", 1);
    while (pbNext(q, qe, f)) {
      if (f.tag == 2 && f.wt == 2) copyStr(nd->ln, sizeof(nd->ln), f);
      else if (f.tag == 3 && f.wt == 2) copyStr(nd->sn, sizeof(nd->sn), f);
    }
    if (fresh)
      sdQueue("lora_nodes.csv", (isoTime() + "," + String(from, HEX) + ",\"" + nd->ln + "\"," + nd->sn + "," + String(lastRssi)).c_str(),
              "datetime,node,long_name,short_name,rssi");
  } else if (port == 3) {  // POSITION_APP
    const uint8_t *q = pl, *qe = pl + plen;
    while (pbNext(q, qe, f)) {
      if (f.tag == 1 && f.wt == 5) nd->lat = (int32_t)f.v;
      else if (f.tag == 2 && f.wt == 5) nd->lon = (int32_t)f.v;
    }
    nd->pos = nd->lat != 0 || nd->lon != 0;
  }
}

static void handlePacket(uint8_t *b, size_t n) {
  if (n < 16) { rxBad++; return; }
  uint32_t to, from, id;
  memcpy(&to, b, 4);
  memcpy(&from, b + 4, 4);
  memcpy(&id, b + 8, 4);
  uint8_t flags = b[12], ch = b[13];
  if (from == myNode) return;
  uint32_t key = from ^ (id * 2654435761u);
  for (uint32_t s : seen) if (s == key) return;  // ретрансляція того самого пакета
  seen[seenPos] = key;
  seenPos = (seenPos + 1) % 32;
  rxPkts++;
  uint8_t hl = flags & 7, hs = flags >> 5;
  uint8_t hops = hs >= hl ? hs - hl : 0;
  MNode *nd = nodeGet(from, true);
  nd->rssi = lastRssi;
  nd->snr = lastSnr;
  nd->last = millis();
  nd->hops = hops;
  nd->pkts++;
  if (ch != chHash) { rxOther++; return; }  // інший канал / ключ
  aesCtr(from, id, b + 16, n - 16);
  handleData(from, to, hops, b + 16, n - 16);
}

static bool txRaw(const std::vector<uint8_t> &data, uint32_t to = 0xFFFFFFFF) {
  if (!loraOk || rmode != RM_MESH) return false;
  uint8_t pkt[256];
  if (data.size() > 237) return false;
  uint32_t id = esp_random() & 0x7FFFFFFF;
  memcpy(pkt, &to, 4);
  memcpy(pkt + 4, &myNode, 4);
  memcpy(pkt + 8, &id, 4);
  pkt[12] = 3 | (3 << 5);  // hop_limit 3, hop_start 3
  pkt[13] = chHash;
  pkt[14] = 0;
  pkt[15] = myNode & 0xFF;
  memcpy(pkt + 16, data.data(), data.size());
  aesCtr(myNode, id, pkt + 16, data.size());
  // слухаємо перед передачею (CAD)
  for (int i = 0; i < 6; i++) {
    if (radio->scanChannel() != RADIOLIB_LORA_DETECTED) break;
    delay(80 + esp_random() % 160);
  }
  int st = radio->transmit(pkt, 16 + data.size());
  rxFlag = false;
  radio->startReceive();
  uint32_t key = myNode ^ (id * 2654435761u);
  seen[seenPos] = key;
  seenPos = (seenPos + 1) % 32;
  if (st != RADIOLIB_ERR_NONE) {
    Serial.printf("LoRa: TX error %d\n", st);
    return false;
  }
  txPkts++;
  return true;
}

static void sendNodeInfo(bool wantResp) {
  std::vector<uint8_t> u, d;
  char id[12];
  snprintf(id, sizeof(id), "!%08x", (unsigned)myNode);
  pbBytes(u, 1, id, strlen(id));
  pbBytes(u, 2, myLong, strlen(myLong));
  pbBytes(u, 3, myShort, strlen(myShort));
  pbVarint(u, 5 << 3);
  pbVarint(u, 255);  // hw_model PRIVATE_HW
  pbVarint(d, 1 << 3);
  pbVarint(d, 4);
  pbBytes(d, 2, u.data(), u.size());
  if (wantResp) { pbVarint(d, 3 << 3); pbVarint(d, 1); }
  txRaw(d);
  lastNodeInfo = millis();
}
static bool sendText(const String &t) {
  std::vector<uint8_t> d;
  pbVarint(d, 1 << 3);
  pbVarint(d, 1);
  pbBytes(d, 2, t.c_str(), t.length());
  return txRaw(d);
}
static bool sendPosition() {
  if (!gps.fix) return false;
  std::vector<uint8_t> p, d;
  pbFixed32(p, 1, (uint32_t)(int32_t)lround(gps.lat * 1e7));
  pbFixed32(p, 2, (uint32_t)(int32_t)lround(gps.lon * 1e7));
  pbVarint(p, 3 << 3);
  pbVarint(p, (uint64_t)(int64_t)lround(gps.alt));
  pbVarint(d, 1 << 3);
  pbVarint(d, 3);
  pbBytes(d, 2, p.data(), p.size());
  return txRaw(d);
}

static bool meshConfig() {
  if (!loraOk) return false;
  radio->standby();
  int st = radio->setFrequency(MESH_FREQ);
  st |= radio->setBandwidth(250.0);
  st |= radio->setSpreadingFactor(11);
  st |= radio->setCodingRate(5);
  st |= radio->setSyncWord(0x2B);
  st |= radio->setPreambleLength(16);
  st |= radio->setOutputPower(22);
  rxFlag = false;
  st |= radio->startReceive();
  rmode = RM_MESH;
  return st == RADIOLIB_ERR_NONE;
}

void loraInit() {
  hal = new SharedHal();
  radio = new Radio(new Module(hal, 5, 4, 3, 6));  // NSS G5, DIO1 G4, RST G3, BUSY G6
  int st = radio->begin(MESH_FREQ, 250.0, 11, 5, 0x2B, 22, 16, 3.0, true);
  loraOk = st == RADIOLIB_ERR_NONE;
  Serial.printf("LoRa: %s (%d)\n", loraOk ? "SX1262 ok" : "not found", st);
  if (!loraOk) return;
  radio->setCurrentLimit(140);
  radio->setPacketReceivedAction(onDio1);
  uint8_t h = 0;
  for (const char *c = CH_NAME; *c; c++) h ^= *c;
  for (uint8_t k : PSK) h ^= k;
  chHash = h;
  uint8_t mac[6];
  esp_efuse_mac_get_default(mac);
  myNode = (uint32_t)mac[2] << 24 | mac[3] << 16 | mac[4] << 8 | mac[5];
  snprintf(myShort, sizeof(myShort), "C%03X", (unsigned)(myNode & 0xFFF));
  snprintf(myLong, sizeof(myLong), "Cardputer %04X", (unsigned)(myNode & 0xFFFF));
  meshConfig();
  logEvent(EV_INFO, "LORA", "SX1262 ready, node !%08x, Meshtastic LongFast 869.525", (unsigned)myNode);
}

bool loraPresent() { return loraOk; }

void loraTick() {
  if (!loraOk || rmode != RM_MESH) return;
  if (rxFlag) {
    rxFlag = false;
    uint8_t buf[256];
    size_t n = radio->getPacketLength();
    int st = radio->readData(buf, min(n, sizeof(buf)));
    lastRssi = radio->getRSSI();
    lastSnr = radio->getSNR();
    if (st == RADIOLIB_ERR_NONE) handlePacket(buf, n);
    else rxBad++;
  }
  // NodeInfo: при старті і кожні 30 хв, щоб нас бачили в мережі
  uint32_t now = millis();
  if ((!lastNodeInfo && now > 20000) || (lastNodeInfo && now - lastNodeInfo > 1800000)) sendNodeInfo(!lastNodeInfo);
}

// ---------------- екран чату ----------------
static uint8_t lView = 0;  // 0 чат, 1 вузли
static String draft;
static int nodeSel = 0;

static String ago(uint32_t t) {
  uint32_t s = (millis() - t) / 1000;
  if (s < 60) return String(s) + "s";
  if (s < 3600) return String(s / 60) + "m";
  return String(s / 3600) + "h";
}

void loraEnter() {
  unread = 0;
  inputRepeatAll = false;
}

void drawLora() {
  drawHeader(lView ? "LORA NODES" : "LORA CHAT");
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  if (!loraOk) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_BAD);
    canvas.drawString("SX1262 not found", W / 2, 50);
    canvas.setTextColor(C_DIM);
    canvas.drawString("Attach Cap LoRa868 to the EXT port", W / 2, 66);
    drawHint("`:back");
    return;
  }
  canvas.setTextColor(C_DIM);
  canvas.setTextDatum(top_right);
  canvas.drawString("rx " + String(rxPkts) + " tx " + String(txPkts), 236, 3);
  canvas.setTextDatum(top_left);
  if (lView == 0) {
    // повідомлення знизу вгору, з переносом
    const int top = 16, bottom = 104, lh = 10;
    std::vector<std::pair<String, uint16_t>> lines;
    for (int i = (int)msgs.size() - 1; i >= 0 && (int)lines.size() < 12; i--) {
      Msg &m = msgs[i];
      String head = m.mine ? String("me") : nodeName(m.from);
      MNode *n = m.mine ? nullptr : nodeGet(m.from, false);
      if (n && strlen(n->sn)) head = n->sn;
      String full = head + ": " + m.text;
      std::vector<String> wr;
      while (full.length()) {
        int cut = full.length();
        while (canvas.textWidth(full.substring(0, cut)) > 232) cut--;
        if (cut < (int)full.length()) {
          int sp = full.substring(0, cut).lastIndexOf(' ');
          if (sp > 10) cut = sp + 1;
        }
        wr.push_back(full.substring(0, cut));
        full = full.substring(cut);
      }
      for (int k = wr.size() - 1; k >= 0; k--) lines.push_back({wr[k], m.mine ? C_ACCENT : k == 0 ? C_ACCENT2 : C_TEXT});
    }
    int y = bottom - lh;
    for (auto &l : lines) {
      if (y < top) break;
      canvas.setTextColor(l.second);
      canvas.drawString(l.first, 4, y);
      y -= lh;
    }
    if (msgs.empty()) {
      canvas.setTextColor(C_DIM);
      canvas.drawString("Meshtastic EU_868 LongFast, 869.525 MHz", 4, 24);
      canvas.drawString("You: " + String(myLong) + " (" + myShort + ")", 4, 36);
      canvas.drawString("Nodes heard: " + String(nodes.size()), 4, 48);
      canvas.drawString("Type a message and press Enter.", 4, 66);
    }
    canvas.drawFastHLine(0, 106, W, C_PANEL2);
    canvas.setTextColor(C_TEXT);
    String d = "> " + draft + ((millis() / 400) % 2 ? "_" : " ");
    while (canvas.textWidth(d) > 236 && d.length() > 3) d = "> " + d.substring(3);
    canvas.drawString(d, 2, 110);
    drawHint("Enter:send Tab:nodes Del:erase `:back");
  } else {
    std::vector<int> idx;
    for (size_t i = 0; i < nodes.size(); i++) idx.push_back(i);
    std::sort(idx.begin(), idx.end(), [](int a, int b) { return nodes[a].last > nodes[b].last; });
    if (idx.empty()) {
      canvas.setTextColor(C_DIM);
      canvas.setTextDatum(middle_center);
      canvas.drawString("No Meshtastic nodes heard yet", W / 2, 50);
      canvas.drawString("N: announce myself (ask for replies)", W / 2, 66);
      canvas.setTextDatum(top_left);
    }
    nodeSel = constrain(nodeSel, 0, max(0, (int)idx.size() - 1));
    int first = max(0, nodeSel - 7);
    for (int r = 0; r < 8 && first + r < (int)idx.size(); r++) {
      MNode &n = nodes[idx[first + r]];
      int y = 16 + r * 12;
      bool sel = first + r == nodeSel;
      if (sel) canvas.fillRect(0, y - 1, W, 11, C_PANEL2);
      canvas.setTextColor(C_ACCENT2);
      canvas.drawString(n.sn, 3, y);
      canvas.setTextColor(C_TEXT);
      canvas.drawString(fit(n.ln, 92), 32, y);
      canvas.setTextColor(n.rssi > -90 ? C_GOOD : n.rssi > -110 ? C_ACCENT : C_WARN);
      canvas.drawString(String(n.rssi) + "/" + String(n.snr, 0), 128, y);
      canvas.setTextColor(C_DIM);
      String extra = n.hops ? String(n.hops) + "h " : String("");
      if (n.pos && gps.fix) {
        double dm = distanceM(gps.lat, gps.lon, n.lat * 1e-7, n.lon * 1e-7);
        extra += dm < 1000 ? String((int)dm) + "m" : String(dm / 1000, 1) + "km";
      }
      canvas.drawString(extra, 172, y);
      canvas.setTextDatum(top_right);
      canvas.drawString(ago(n.last), 236, y);
      canvas.setTextDatum(top_left);
    }
    drawHint(gps.fix ? "Tab:chat N:announce P:send my position" : "Tab:chat N:announce  ;/.:scroll");
  }
}

void loraInput(const Input &in) {
  if (lView == 0) {
    if (in.back && draft.length() == 0) { go(S_MENU); return; }
    if (in.tab) { lView = 1; return; }
    if (in.del && draft.length()) draft.remove(draft.length() - 1);
    for (char c : in.text)
      if (c >= 32 && c != '`' && draft.length() < 200) draft += c;
    if (in.enter && draft.length() && loraOk) {
      toast("Sending...");
      if (sendText(draft)) {
        addMsg(myNode, draft, 0, true);
        String q = draft;
        q.replace("\"", "'");
        sdQueue("lora_chat.csv", (isoTime() + "," + String(myNode, HEX) + ",\"me\",0,0,0,\"" + q + "\"").c_str(),
                "datetime,from,name,rssi,snr,hops,text");
        draft = "";
        toast("Sent", C_GOOD);
      } else toast("Send failed", C_BAD);
    }
    return;
  }
  if (in.back) { go(S_MENU); return; }
  if (in.tab) { lView = 0; return; }
  if (in.up) nodeSel--;
  if (in.down) nodeSel++;
  if (key(in, 'n')) { sendNodeInfo(true); toast("Announced"); }
  if (key(in, 'p')) toast(sendPosition() ? "Position sent" : "No GPS fix", gps.fix ? C_GOOD : C_BAD);
}

// вузли з координатами — для мапи
void loraForEachPos(void (*cb)(const char *name, double lat, double lon)) {
  for (auto &n : nodes)
    if (n.pos) cb(n.sn, n.lat * 1e-7, n.lon * 1e-7);
}

String loraStatusLine() {
  if (!loraOk) return gpsStatusLine();
  return "LoRa " + String(nodes.size()) + " nodes, " + gpsStatusLine();
}

// ---------------- sub-GHz сканер ----------------
static const int SB = 118;  // смужок по 2 px
// буфери сканера (~6 КБ) — лише поки відкритий екран: купа потрібна BLE
struct ScanBuf {
  int8_t cur[SB], hold[SB];
  float floorDb[SB];
  uint32_t lastHit[SB];
  uint8_t wfall[SB * 40];
};
static ScanBuf *sbuf = nullptr;
#define cur (sbuf->cur)
#define hold (sbuf->hold)
#define floorDb (sbuf->floorDb)
#define lastHit (sbuf->lastHit)
#define wfall (sbuf->wfall)
static uint8_t band = 0;  // 0: 863-870, 1: 433.05-434.79
static const float BF0[2] = {863.0f, 433.05f}, BF1[2] = {870.0f, 434.79f};
static int cursor = SB / 2;
static uint32_t sweeps = 0, bursts = 0, sweepMs = 0;
struct Burst { float mhz; int8_t dbm; uint32_t t; };
static Burst blog[5];
static int blogN = 0;

static uint32_t scanDelayUs = 950;
static float binMhz(int i) { return BF0[band] + (BF1[band] - BF0[band]) * (i + 0.5f) / SB; }
static const char *bandLabel(float f) {
  if (f >= 433.05f && f <= 434.79f) return "ISM 433: remotes, weather stations";
  if (f < 865.0f) return "wireless audio / mics";
  if (f < 868.0f) return "RFID, SRD";
  if (f < 868.6f) return "LoRaWAN, sensors, alarms";
  if (f < 868.7f) return "SRD";
  if (f < 869.2f) return "wM-Bus meters, alarms";
  if (f < 869.4f) return "SRD";
  if (f < 869.65f) return "Meshtastic / high power";
  return "SRD, voice";
}
static void scanReset() {
  if (!sbuf) return;
  for (int i = 0; i < SB; i++) { cur[i] = hold[i] = -128; floorDb[i] = 0; lastHit[i] = 0; }
  memset(wfall, 0, sizeof(wfall));
  sweeps = bursts = 0;
  blogN = 0;
}

void subghzEnter() {
  if (!loraOk) return;
  if (!sbuf) sbuf = (ScanBuf *)calloc(1, sizeof(ScanBuf));
  if (!sbuf) { toast("Low memory", C_BAD); return; }
  rmode = RM_SCAN;
  radio->standby();
  radio->setBandwidth(125.0);
  radio->startReceive();  // один раз налаштувати RX (IRQ, параметри пакета)
  radio->setFrequency(band ? 434.0f : 868.0f);  // калібрування образу під діапазон
  scanReset();
}
void subghzLeave() {
  free(sbuf);
  sbuf = nullptr;
  if (!loraOk) return;
  meshConfig();
}

void subghzTick() {
  if (scr != S_SUBGHZ || rmode != RM_SCAN || !sbuf) return;
  static int pos = 0;
  static uint32_t sweepStart = 0;
  uint32_t t0 = millis();
  if (pos == 0) sweepStart = t0;
  int endPos = min(SB, pos + 24);  // ~25 мс за раз, щоб не гальмувати UI
  for (int i = pos; i < endPos; i++) {
    // XOSC-standby: TCXO не вимикається, RX стартує за ~100 мкс
    radio->standby(RADIOLIB_SX126X_STANDBY_XOSC);
    radio->setFrequency(binMhz(i), true);
    radio->rxRaw();
    // RSSI стає дійсним через ~0.8 мс після SetRx (до того 0xFF = -127.5)
    delayMicroseconds(scanDelayUs);
    float r = radio->getRSSI(false);
    int8_t v = (int8_t)constrain((int)r, -127, 0);
    cur[i] = v;
    if (v > hold[i]) hold[i] = v;
    // фон біна: швидко вниз, повільно вгору
    if (floorDb[i] == 0) floorDb[i] = v;
    else floorDb[i] += (v - floorDb[i]) * (v < floorDb[i] ? 0.3f : 0.01f);
    if (sweeps > 10 && v > floorDb[i] + 15 && v > -105 && t0 - lastHit[i] > 3000) {
      // сусідні біни — та сама передача
      bool near = false;
      for (int k = max(0, i - 3); k <= min(SB - 1, i + 3); k++) if (k != i && t0 - lastHit[k] < 500) near = true;
      lastHit[i] = t0;
      if (!near) {
        bursts++;
        blog[blogN % 5] = {binMhz(i), v, t0};
        blogN++;
        char b[64];
        snprintf(b, sizeof(b), "%.3f,%d,%.0f,%s", binMhz(i), v, floorDb[i], bandLabel(binMhz(i)));
        sdQueue("subghz.csv", (isoTime() + "," + b).c_str(), "datetime,mhz,rssi_dbm,floor_dbm,band");
      }
    }
  }
  pos = endPos;
  if (pos < SB) return;
  pos = 0;
  memmove(wfall + SB, wfall, SB * 39);
  for (int i = 0; i < SB; i++) wfall[i] = constrain((cur[i] - floorDb[i]) * 8, 0, 255);
  sweeps++;
  sweepMs = millis() - sweepStart;
}

void drawSubghz() {
  drawHeader(band ? "SUB-GHZ 433" : "SUB-GHZ 868");
  canvas.setFont(&fonts::Font0);
  if (!loraOk || !sbuf) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(C_BAD);
    canvas.drawString("SX1262 not found", W / 2, 60);
    drawHint("`:back");
    return;
  }
  // спектр: -125..-40 дБм
  const int sy = 16, sh = 44;
  auto yOf = [&](int db) { return sy + sh - constrain((db + 125) * sh / 85, 0, sh); };
  canvas.drawRect(0, sy - 1, W, sh + 2, C_PANEL);
  for (int i = 0; i < SB; i++) {
    int y = yOf(cur[i]);
    uint16_t c = cur[i] > floorDb[i] + 15 ? C_WARN : C_ACCENT;
    canvas.fillRect(2 + i * 2, y, 2, sy + sh - y, c);
    canvas.drawPixel(2 + i * 2, yOf(hold[i]), C_ACCENT2);
    canvas.drawPixel(3 + i * 2, yOf(hold[i]), C_ACCENT2);
  }
  canvas.drawFastVLine(2 + cursor * 2, sy, sh, C_TEXT);
  // водоспад
  const int wy = sy + sh + 2;
  for (int r = 0; r < 26; r++)
    for (int i = 0; i < SB; i++) {
      uint8_t v = wfall[r * SB + i];
      if (v) canvas.fillRect(2 + i * 2, wy + r, 2, 1, lerp565(C_BG, v > 160 ? C_WARN : C_ACCENT, v / 255.0f));
    }
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_TEXT);
  float f = binMhz(cursor);
  canvas.drawString(String(f, 3) + " MHz " + String(cur[cursor]) + " dBm (max " + String(hold[cursor]) + ")", 2, 96);
  canvas.setTextColor(C_DIM);
  if (blogN && millis() - blog[(blogN - 1) % 5].t < 15000) {
    Burst &b = blog[(blogN - 1) % 5];
    canvas.setTextColor(C_WARN);
    canvas.drawString("burst " + String(b.mhz, 3) + " " + String(b.dbm) + "dBm  " + fit(bandLabel(b.mhz), 90), 2, 106);
  } else canvas.drawString(fit(bandLabel(f), 150) + "  bursts " + String(bursts), 2, 106);
  drawHint("</>:cursor B:band R:reset  log: subghz.csv");
}

void subghzInput(const Input &in) {
  if (in.back) { go(S_MENU); return; }
  if (in.left) cursor = max(0, cursor - (in.fn ? 10 : 1));
  if (in.right) cursor = min(SB - 1, cursor + (in.fn ? 10 : 1));
  if (key(in, 'b')) { band ^= 1; subghzEnter(); }
  if (key(in, 'r')) scanReset();
}

#ifdef HW_DIAG
void loraDiag() {
  Serial.printf("  lora| ok=%d mode=%d node=!%08x hash=%02x rx=%lu other=%lu bad=%lu tx=%lu nodes=%u msgs=%u rssi=%d snr=%.1f",
                loraOk, rmode, (unsigned)myNode, chHash, (unsigned long)rxPkts, (unsigned long)rxOther,
                (unsigned long)rxBad, (unsigned long)txPkts, (unsigned)nodes.size(), (unsigned)msgs.size(), lastRssi, lastSnr);
  if (rmode == RM_SCAN && sbuf) {
    int mx = 0;
    for (int i = 0; i < SB; i++) if (cur[i] > cur[mx]) mx = i;
    float fl = 0;
    for (int i = 0; i < SB; i++) fl += floorDb[i];
    Serial.printf(" scan=%lu sweep=%lums floor=%.1f max=%.3f/%d bursts=%lu", (unsigned long)sweeps, (unsigned long)sweepMs,
                  fl / SB, binMhz(mx), cur[mx], (unsigned long)bursts);
  }
  if (rmode == RM_MESH) {
    uint8_t st = 0;
    radio->mod()->SPIreadStream(RADIOLIB_SX126X_CMD_GET_STATUS, &st, 1);
    Serial.printf(" inst=%.1f status=%02x", radio->getRSSI(false), st);
  }
  Serial.println();
  for (auto &n : nodes) Serial.printf("    node !%08x %s '%s' rssi=%d snr=%.1f hops=%d pkts=%d\n", (unsigned)n.num, n.sn, n.ln, n.rssi, n.snr, n.hops, n.pkts);
}
#endif
