// ІЧ-передавач на G44 і кодувальники протоколів.
// Несучу 38 кГц дає апаратний модулятор RMT. Адреси й команди такі самі, як у Flipper Zero.
#include "ir.h"

static const int IR_PIN = 44;


int irProtoByName(const char *n) {
  for (int i = 0; i < P_COUNT; i++)
    if (strcasecmp(n, PROTO_NAME[i]) == 0) return i;
  if (strcasecmp(n, "Samsung") == 0) return P_SAMSUNG;
  if (strcasecmp(n, "Sony") == 0 || strcasecmp(n, "SIRC12") == 0) return P_SIRC;
  return -1;
}

// Передавач
std::vector<uint32_t> irPulses;  // мітка, пауза, мітка, ... (мкс)

void irPut(bool isMark, uint32_t us) {
  if (!us) return;
  if (irPulses.empty()) {
    if (isMark) irPulses.push_back(us);  // пауза на початку не потрібна
    return;
  }
  bool lastMark = irPulses.size() & 1;
  if (isMark == lastMark) irPulses.back() += us;
  else irPulses.push_back(us);
}
static inline void mark(uint32_t us) { irPut(true, us); }
static inline void space(uint32_t us) { irPut(false, us); }
static uint32_t frameLen() {
  uint32_t t = 0;
  for (uint32_t v : irPulses) t += v;
  return t;
}
static void gapTo(uint32_t start, uint32_t period) {
  uint32_t used = frameLen() - start;
  space(period > used + 4000 ? period - used : 4000);
}

static bool irReady = false;
static uint32_t irFreq = 0;
static float irDuty = 0;
static bool txInit() {
  if (irReady) return true;
  irReady = rmtInit(IR_PIN, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_2, 1000000) ||
            rmtInit(IR_PIN, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, 1000000);
  if (!irReady) { Serial.println("IR: rmtInit failed"); return false; }
  rmtSetEOT(IR_PIN, 0);
  irFreq = 0;
  return true;
}

static bool txSend(uint32_t freq, float duty) {
  if (irPulses.empty() || !txInit()) return false;
  if (freq < 15000 || freq > 80000) freq = 38000;
  duty = constrain(duty, 0.1f, 0.6f);
  if (freq != irFreq || duty != irDuty) {
    // в ядрі Arduino 4 carrier_level інвертований - false модулює рівень HIGH
    // (з true несуча йшла в паузи, а імпульси були без 38 кГц - ТВ нічого не бачили)
    rmtSetCarrier(IR_PIN, true, false, freq, duty);
    irFreq = freq;
    irDuty = duty;
  }
  if (!(irPulses.size() & 1)) irPulses.back() = min<uint32_t>(irPulses.back(), 5000);  // хвостова пауза
  // пари (мітка, пауза) -> символи RMT; довгі інтервали ділимо по 32767 мкс
  std::vector<rmt_data_t> sy;
  sy.reserve(irPulses.size() / 2 + 8);
  bool half = false;  // заповнена лише перша половина останнього символу
  uint64_t totalUs = 0;
  for (size_t i = 0; i < irPulses.size(); i++) {
    bool lv = !(i & 1);
    uint32_t us = irPulses[i];
    totalUs += us;
    while (us) {
      uint32_t d = min<uint32_t>(us, 32767);
      us -= d;
      if (half) {
        sy.back().duration1 = d;
        sy.back().level1 = lv;
        half = false;
      } else {
        rmt_data_t x;
        x.duration0 = d; x.level0 = lv; x.duration1 = 0; x.level1 = 0;
        sy.push_back(x);
        half = true;
      }
    }
  }
  if (half) { sy.back().duration1 = 1; sy.back().level1 = 0; }
  bool ok = rmtWrite(IR_PIN, sy.data(), sy.size(), totalUs / 1000 + 200);
  return ok;
}

// Кодувальники
static void bitsL(uint64_t v, int n, uint32_t m, uint32_t s0, uint32_t s1) {
  for (int i = 0; i < n; i++) { mark(m); space((v >> i) & 1 ? s1 : s0); }
}
static void bitsLm(uint64_t v, int n, uint32_t m0, uint32_t m1, uint32_t s) {  // SIRC: довжина мітки
  for (int i = 0; i < n; i++) { mark((v >> i) & 1 ? m1 : m0); space(s); }
}
static uint8_t rcToggle = 0;

// a/c - як "address"/"command" у файлах Flipper (little-endian)
static bool encode(uint8_t p, uint32_t a, uint32_t c) {
  irPulses.clear();
  switch (p) {
    case P_NEC: case P_NECX: case P_NEC42: case P_NEC42X: case P_PIONEER: {
      uint64_t d;
      int nb = 32;
      if (p == P_NEC) d = (a & 0xFF) | ((~a & 0xFFull) << 8) | ((c & 0xFFull) << 16) | ((~c & 0xFFull) << 24);
      else if (p == P_NECX) d = (a & 0xFFFF) | ((uint64_t)(c & 0xFFFF) << 16);
      else if (p == P_NEC42) { d = (a & 0x1FFF) | ((~a & 0x1FFFull) << 13) | ((c & 0xFFull) << 26) | ((~c & 0xFFull) << 34); nb = 42; }
      else if (p == P_NEC42X) { d = (a & 0x3FFFFFF) | ((uint64_t)(c & 0xFFFF) << 26); nb = 42; }
      else { d = (a & 0xFF) | ((~a & 0xFFull) << 8) | ((c & 0xFFull) << 16) | ((~c & 0xFFull) << 24); nb = 33; }
      if (p == P_PIONEER) {
        for (int r = 0; r < 2; r++) {
          uint32_t st = frameLen();
          mark(8500); space(4225);
          bitsL(d, nb, 500, 500, 1500);
          mark(500);
          if (r == 0) gapTo(st, 100000);
        }
      } else {
        mark(9000); space(4500);
        bitsL(d, nb, 560, 560, 1690);
        mark(560);
        gapTo(0, 108000);
        mark(9000); space(2250); mark(560);  // один код повтору, як при короткому натисканні
      }
      break;
    }
    case P_SAMSUNG: {
      uint32_t d = (a & 0xFF) | ((a & 0xFF) << 8) | ((c & 0xFF) << 16) | ((~c & 0xFF) << 24);
      for (int r = 0; r < 2; r++) {
        uint32_t st = frameLen();
        mark(4500); space(4500);
        bitsL(d, 32, 550, 550, 1650);
        mark(550);
        if (r == 0) gapTo(st, 108000);
      }
      break;
    }
    case P_SIRC: case P_SIRC15: case P_SIRC20: {
      int ab = p == P_SIRC ? 5 : p == P_SIRC15 ? 8 : 13;
      uint32_t d = (c & 0x7F) | ((a & ((1u << ab) - 1)) << 7);
      for (int r = 0; r < 3; r++) {
        uint32_t st = frameLen();
        mark(2400); space(600);
        bitsLm(d, 7 + ab, 600, 1200, 600);
        if (r < 2) gapTo(st, 45000);
      }
      break;
    }
    case P_RC5: case P_RC5X: {
      rcToggle ^= 1;
      bool field = p == P_RC5X ? false : !(c & 0x40);
      uint32_t f = (1u << 13) | ((uint32_t)field << 12) | ((uint32_t)rcToggle << 11) | ((a & 0x1F) << 6) | (c & 0x3F);
      for (int r = 0; r < 2; r++) {
        uint32_t st = frameLen();
        for (int i = 13; i >= 0; i--) {
          if ((f >> i) & 1) { space(889); mark(889); }
          else { mark(889); space(889); }
        }
        if (r == 0) gapTo(st, 113778);
      }
      break;
    }
    case P_RC6: {
      rcToggle ^= 1;
      for (int r = 0; r < 2; r++) {
        uint32_t st = frameLen();
        mark(2666); space(889);
        mark(444); space(444);                                   // старт-біт
        for (int i = 0; i < 3; i++) { space(444); mark(444); }  // режим 0
        if (rcToggle) { mark(889); space(889); } else { space(889); mark(889); }
        uint16_t v = ((a & 0xFF) << 8) | (c & 0xFF);
        for (int i = 15; i >= 0; i--) {
          if ((v >> i) & 1) { mark(444); space(444); }
          else { space(444); mark(444); }
        }
        if (r == 0) gapTo(st, 107000);
      }
      break;
    }
    case P_KASEIKYO: {
      uint8_t id = (a >> 24) & 3;
      uint16_t vendor = (a >> 8) & 0xFFFF;
      uint8_t g1 = (a >> 4) & 0xF, g2 = a & 0xF;
      uint8_t b[6];
      b[0] = vendor & 0xFF;
      b[1] = vendor >> 8;
      uint8_t vp = b[0] ^ b[1];
      vp = (vp & 0xF) ^ (vp >> 4);
      b[2] = (vp & 0xF) | (g1 << 4);
      b[3] = (g2 & 0xF) | ((c & 0xF) << 4);
      b[4] = (id << 6) | ((c >> 4) & 0x3F);
      b[5] = b[2] ^ b[3] ^ b[4];
      for (int r = 0; r < 2; r++) {
        uint32_t st = frameLen();
        mark(3456); space(1728);
        for (int k = 0; k < 6; k++) bitsL(b[k], 8, 432, 432, 1296);
        mark(432);
        if (r == 0) gapTo(st, 130000);
      }
      break;
    }
    case P_RCA: {
      uint32_t d = (a & 0xF) | ((c & 0xFF) << 4) | ((~a & 0xF) << 12) | ((~c & 0xFF) << 16);
      for (int r = 0; r < 2; r++) {
        mark(4000); space(4000);
        bitsL(d, 24, 500, 1000, 2000);
        mark(500);
        if (r == 0) space(8000);
      }
      break;
    }
    default: return false;
  }
  return true;
}

bool irSendCode(uint8_t p, uint32_t a, uint32_t c) {
  if (p >= P_COUNT || !encode(p, a, c)) return false;
  bool ok = txSend(PROTO_KHZ[p] * 1000, 0.33f);
  Serial.printf("  ir| %s a=0x%lX c=0x%lX pulses=%u %s\n", PROTO_NAME[p], (unsigned long)a, (unsigned long)c,
                (unsigned)irPulses.size(), ok ? "sent" : "FAILED");
  return ok;
}
bool irSendPulses(uint32_t freq, float duty) {
  bool ok = txSend(freq, duty);
  Serial.printf("  ir| RAW %luHz pulses=%u %s\n", (unsigned long)freq, (unsigned)irPulses.size(), ok ? "sent" : "FAILED");
  return ok;
}
bool irSendDb(uint16_t ci) {
  if (ci >= sizeof(IRDB_CODES) / sizeof(IRDB_CODES[0])) return false;
  const IrdbCode &c = IRDB_CODES[ci];
  if (c.proto != P_RAW) return irSendCode(c.proto, c.addr, c.cmd);
  irPulses.clear();
  const uint8_t *r = IRDB_RAW + c.addr;
  for (uint16_t i = 0; i < c.cmd; i++) {
    uint32_t v = *r++;
    if (v == 255) { v = r[0] | (r[1] << 8); r += 2; }
    irPut(!(i & 1), v * 10);
  }
  return irSendPulses(c.khz * 1000, 0.33f);
}
String irCodeDesc(uint16_t ci) {
  const IrdbCode &c = IRDB_CODES[ci];
  char b[40];
  if (c.proto == P_RAW) snprintf(b, sizeof(b), "RAW %ukHz %u", c.khz, c.cmd);
  else snprintf(b, sizeof(b), "%s %lX:%X", PROTO_NAME[c.proto], (unsigned long)c.addr, c.cmd);
  return b;
}

// Вбудована база (IRDB)
static_assert(K_COUNT == IRDB_KEYS, "keys must match ir_db.h");

int irCurSet() { return constrain(cfg.irBrand, 0, IRDB_NSETS - 1); }
const char *irSetBrand(int s) { return IRDB_BRANDS[IRDB_SETS[s].brand]; }
// номер набору всередині бренду (1..n) і кількість наборів бренду
void irSetPos(int s, int &idx, int &cnt) {
  idx = cnt = 0;
  uint8_t br = IRDB_SETS[s].brand;
  for (int i = 0; i < IRDB_NSETS; i++)
    if (IRDB_SETS[i].brand == br) {
      cnt++;
      if (i == s) idx = cnt;
    }
}
// код клавіші; якщо в наборі нема - з іншого пульта того ж бренду з тим самим POWER
uint16_t irKeyCode(int s, int k) {
  uint16_t c = IRDB_SETS[s].key[k];
  if (c != IR_NO_CODE) return c;
  for (int i = 0; i < IRDB_NSETS; i++)
    if (IRDB_SETS[i].brand == IRDB_SETS[s].brand && IRDB_SETS[i].key[0] == IRDB_SETS[s].key[0] && IRDB_SETS[i].key[k] != IR_NO_CODE)
      return IRDB_SETS[i].key[k];
  return IR_NO_CODE;
}

static String irNameBuf;
const char *irBrandName() {
  int s = irCurSet(), i, n;
  irSetPos(s, i, n);
  irNameBuf = String(irSetBrand(s)) + (n > 1 ? " " + String(i) + "/" + String(n) : "");
  return irNameBuf.c_str();
}

String irLastTx;
uint32_t irLastTxMs = 0;
int irFlashKey = -1;

bool irSendKey(int s, int k) {
  uint16_t c = irKeyCode(s, k);
  if (c == IR_NO_CODE) { toast(String(IRDB_KEY_NAME[k]) + ": no code for " + irSetBrand(s), C_WARN); return false; }
  bool ok = irSendDb(c);
  irLastTx = String(IRDB_KEY_NAME[k]) + " " + irCodeDesc(c);
  irLastTxMs = millis();
  irFlashKey = k;
  if (!ok) toast("IR send failed", C_BAD);
  return ok;
}

// Самоперевірка (лише -DHW_DIAG)
// вимірює реальну частоту несучої на G44 (той самий пін читається як вхід)
#ifdef HW_DIAG
struct DiagCtx { volatile uint32_t e, eMark; volatile int64_t f, l; volatile bool d; };
static DiagCtx dctx;
static void diagTask(void *) {
  int last = gpio_get_level((gpio_num_t)IR_PIN);
  int64_t t0 = 0;
  uint32_t ms0 = millis();
  while (millis() - ms0 < 150) {
    int v = gpio_get_level((gpio_num_t)IR_PIN);
    if (v != last) {
      last = v;
      int64_t t = esp_timer_get_time();
      if (!dctx.f) { dctx.f = t; t0 = t; }
      dctx.e++;
      if (t - t0 < 19500) dctx.eMark++;
      dctx.l = t;
    }
  }
  dctx.d = true;
  vTaskDelete(nullptr);
}
static void measure(const char *name, void (*fire)()) {
  gpio_input_enable((gpio_num_t)IR_PIN);
  memset((void *)&dctx, 0, sizeof(dctx));
  xTaskCreatePinnedToCore(diagTask, "irt", 4096, nullptr, 5, nullptr, 0);
  delay(10);
  fire();
  while (!dctx.d) delay(5);
  float dur = (dctx.l - dctx.f) / 1e6f;
  Serial.printf("IR selftest %-22s edges=%lu inMark=%lu span=%.2fms\n", name, (unsigned long)dctx.e,
                (unsigned long)dctx.eMark, dur * 1000);
}
void irSelfTest() {
  measure("38k NEC-like 20ms", [] { irPulses.clear(); mark(20000); space(1000); txSend(38000, 0.33f); });
  float f = dctx.l > dctx.f ? dctx.eMark / 2.0f / ((dctx.l - dctx.f) / 1e6f) : 0;
  Serial.printf("IR selftest carrier ~%.0f Hz (want 38000), pulses in mark=%lu\n", f, (unsigned long)dctx.eMark / 2);
}
#endif
