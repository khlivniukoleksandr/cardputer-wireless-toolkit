// МАПА для GPS: тайли OpenTopoMap (z/x/y, 256x256), кеш і офлайн-мапа на SD.
//  /DeviceAnalyzer/map/Z/X/Y.565 — готовий тайл: 256*256 пікселів RGB565 (big-endian), малюється рядками
//  /DeviceAnalyzer/map/Z/X/Y.png — тайл з інтернету або з ПК (tools/map_tiles.py); розпаковується в .565
// HTTPS не влазить у прошивку, тому онлайн — лише OpenTopoMap по HTTP.
// PNG-декодеру треба ~43 КБ суцільної пам'яті: на час розпаковки звільняємо буфер екрана (64 КБ).
#include "app.h"
#include <WiFi.h>
#include <Preferences.h>
#include "lgfx/utility/lgfx_pngle.h"

static const int ZMIN = 2, ZMAX = 17;
static const int MY0 = HEAD_H, MH = H - HEAD_H;  // область мапи
static int mz = 15;
static double cLat = 50.45, cLon = 30.52;  // центр перегляду
static bool follow = true, havePos = false, dirty = true;
static uint32_t lastRender = 0;
static int lastMarkX = -999, lastMarkY = -999;
static String status;

// ---------- проєкція Web Mercator ----------
static double worldPx(int z) { return 256.0 * (double)(1UL << z); }
static void ll2px(double lat, double lon, int z, double &px, double &py) {
  double n = worldPx(z), s = sin(lat * PI / 180);
  s = constrain(s, -0.9999, 0.9999);
  px = (lon + 180) / 360 * n;
  py = (0.5 - log((1 + s) / (1 - s)) / (4 * PI)) * n;
}
static void px2ll(double px, double py, int z, double &lat, double &lon) {
  double n = worldPx(z);
  lon = px / n * 360 - 180;
  lat = atan(sinh(PI * (1 - 2 * py / n))) * 180 / PI;
}
static String tilePath(int z, int x, int y, const char *ext) {
  return String(APP_DIR "/map/") + z + "/" + x + "/" + y + ext;
}

// ---------- останнє місце (NVS), слід ----------
static void loadLastPos() {
  Preferences p;
  if (!p.begin("dna_map", true)) return;
  if (p.isKey("lat")) {
    cLat = p.getDouble("lat", cLat);
    cLon = p.getDouble("lon", cLon);
    mz = constrain(p.getInt("z", mz), ZMIN, ZMAX);
    havePos = true;
  }
  p.end();
}
static void saveLastPos() {
  Preferences p;
  if (!p.begin("dna_map", false)) return;
  p.putDouble("lat", gps.lat);
  p.putDouble("lon", gps.lon);
  p.putInt("z", mz);
  p.end();
}
struct LL { float lat, lon; };
static LL *trail = nullptr;
static const int TRAIL_N = 240;
static int trailPos = 0, trailCnt = 0;

// ---------- завантаження тайлів у фоні ----------
enum DlState : uint8_t { DL_IDLE, DL_BUSY, DL_DONE };
static volatile DlState dl = DL_IDLE;
static volatile bool dlOk = false;
static int dlZ, dlX, dlY;
static uint32_t dlCount = 0, dlFail = 0, decCount = 0;
struct Fail { int z, x, y; uint32_t t; };
static Fail fails[8];
static int failPos = 0;

static bool recentlyFailed(int z, int x, int y) {
  for (auto &f : fails)
    if (f.t && f.z == z && f.x == x && f.y == y && millis() - f.t < 60000) return true;
  return false;
}

static void dlTask(void *) {
  bool ok = false;
  String host = String((char)('a' + (dlX + dlY) % 3)) + ".tile.opentopomap.org";
  String tmp = tilePath(dlZ, dlX, dlY, ".part");
  WiFiClient c;
  if (c.connect(host.c_str(), 80, 5000)) {
    c.printf("GET /%d/%d/%d.png HTTP/1.0\r\nHost: %s\r\nUser-Agent: DeviceAnalyzer/" APP_VERSION " (M5Stack Cardputer)\r\n\r\n",
             dlZ, dlX, dlY, host.c_str());
    c.setTimeout(8000);  // мс
    String st = c.readStringUntil('\n');
    bool good = st.indexOf(" 200") > 0;
#ifdef HW_DIAG
    Serial.printf("  tile| %s %s\n", host.c_str(), st.c_str());
#endif
    // заголовки
    uint32_t t0 = millis();
    while (c.connected() && millis() - t0 < 8000) {
      String h = c.readStringUntil('\n');
      if (h == "\r" || h.length() == 0) break;
    }
    if (good && sdFOpen(0, tmp, true)) {
      uint8_t buf[1024];
      uint32_t total = 0;
      t0 = millis();
      while (millis() - t0 < 15000) {
        int n = c.read(buf, sizeof(buf));
        if (n > 0) {
          if (!sdFWrite(0, buf, n)) break;
          total += n;
          t0 = millis();
        } else if (!c.connected()) break;
        else delay(5);
      }
      sdFClose(0);
      ok = total > 100 && !c.connected();
#ifdef HW_DIAG
      Serial.printf("  tile| body %lu bytes, connected=%d\n", (unsigned long)total, (int)c.connected());
#endif
      if (ok) ok = sdRename(tmp, tilePath(dlZ, dlX, dlY, ".png"));
      else sdRemove(tmp);
    }
    c.stop();
  }
#ifdef HW_DIAG
  Serial.printf("  tile| %d/%d/%d -> %s\n", dlZ, dlX, dlY, ok ? "ok" : "fail");
#endif
  dlOk = ok;
  dl = DL_DONE;
  vTaskDelete(nullptr);
}

static bool requestDownload(int z, int x, int y) {
  if (dl != DL_IDLE || !wifiConnected() || recentlyFailed(z, x, y) || !sdOk) return false;
  if (ESP.getFreeHeap() < 20000) return false;
  dlZ = z; dlX = x; dlY = y;
  dl = DL_BUSY;
  if (xTaskCreatePinnedToCore(dlTask, "tile", 6144, nullptr, 1, nullptr, 0) != pdPASS) { dl = DL_IDLE; return false; }
  return true;
}

// ---------- PNG -> .565 ----------
struct DecCtx {
  uint32_t expect;
  bool bad;
  uint8_t out[512];
  int outN;
};
static uint32_t pngRead(void *, uint8_t *buf, uint32_t len) {
  if (!buf) {  // пропустити байти
    uint8_t tmp[64];
    uint32_t left = len;
    while (left) {
      int n = sdFRead(2, tmp, min<uint32_t>(left, sizeof(tmp)));
      if (n <= 0) break;
      left -= n;
    }
    return len - left;
  }
  int n = sdFRead(2, buf, len);
  return n < 0 ? 0 : n;
}
static void pngDraw(void *ud, uint32_t x, uint32_t y, uint_fast8_t divx, size_t len, const uint8_t *argb) {
  DecCtx *c = (DecCtx *)ud;
  if (c->bad) return;
  if (divx != 1 || y * 256 + x != c->expect) { c->bad = true; return; }  // черезрядкові PNG не підтримуємо
  for (size_t i = 0; i < len; i++, argb += 4) {
    uint8_t a = argb[0], r = argb[1], g = argb[2], b = argb[3];
    if (a < 255) {  // прозоре — на білому
      r = (r * a + 255 * (255 - a)) / 255;
      g = (g * a + 255 * (255 - a)) / 255;
      b = (b * a + 255 * (255 - a)) / 255;
    }
    uint16_t v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    c->out[c->outN++] = v >> 8;
    c->out[c->outN++] = v;
    if (c->outN == sizeof(c->out)) {
      if (!sdFWrite(1, c->out, c->outN)) c->bad = true;
      c->outN = 0;
    }
  }
  c->expect += len;
}

static bool decodeTile(int z, int x, int y) {
  String src = tilePath(z, x, y, ".png"), tmp = tilePath(z, x, y, ".t65"), dst = tilePath(z, x, y, ".565");
  if (!sdFOpen(2, src, false)) return false;
  if (!sdFOpen(1, tmp, true)) { sdFClose(2); return false; }
  auto &d = M5Cardputer.Display;
  d.fillRect(W / 2 - 60, H / 2 - 9, 120, 18, C_PANEL);
  d.setTextColor(C_TEXT, C_PANEL);
  d.setTextDatum(middle_center);
  d.drawString("Loading map...", W / 2, H / 2);
  canvas.deleteSprite();  // 64 КБ для декодера
  bool ok = false;
  DecCtx *ctx = (DecCtx *)calloc(1, sizeof(DecCtx));
  pngle_t *p = ctx ? lgfx_pngle_new() : nullptr;
  if (p) {
    if (lgfx_pngle_prepare(p, pngRead, ctx) >= 0 && lgfx_pngle_get_width(p) == 256 && lgfx_pngle_get_height(p) == 256 &&
        lgfx_pngle_get_ihdr(p)->interlace == 0) {
      int r = lgfx_pngle_decomp(p, pngDraw);
      if (ctx->outN) sdFWrite(1, ctx->out, ctx->outN);
      ok = r >= 0 && !ctx->bad && ctx->expect == 256 * 256;
    }
    lgfx_pngle_destroy(p);
  }
  free(ctx);
  sdFClose(1);
  sdFClose(2);
  // буфер екрана назад; якщо купа фрагментувалась — кілька спроб
  for (int i = 0; i < 40 && !canvas.createSprite(W, H); i++) delay(50);
  if (!canvas.getBuffer()) ESP.restart();
  if (ok) {
    ok = sdRename(tmp, dst);
    if (ok) sdRemove(src);  // .png більше не потрібен
    decCount++;
  } else {
    sdRemove(tmp);
    sdRemove(src);  // битий файл — завантажимо знову
  }
  return ok;
}

// ---------- малювання ----------
static int pendDecZ = -1, pendDecX, pendDecY;
static int missing = 0;

static void drawTile(int z, int tx, int ty, int sx, int sy) {
  // sx, sy — де на екрані лівий верхній кут тайла
  int x0 = max(0, sx), x1 = min(W, sx + 256), y0 = max(MY0, sy), y1 = min(H, sy + 256);
  if (x0 >= x1 || y0 >= y1) return;
  int n = 1 << z;
  int wx = ((tx % n) + n) % n;  // по довготі мапа замикається
  if (ty < 0 || ty >= n) { canvas.fillRect(x0, y0, x1 - x0, y1 - y0, C_PANEL); return; }
  String raw = tilePath(z, wx, ty, ".565");
  if (sdFOpen(2, raw, false)) {
    static uint8_t row[W * 2];
    int len = x1 - x0;
    for (int y = y0; y < y1; y++) {
      sdFSeek(2, ((uint32_t)(y - sy) * 256 + (x0 - sx)) * 2);
      if (sdFRead(2, row, len * 2) != len * 2) break;
      canvas.pushImage(x0, y, len, 1, (const lgfx::swap565_t *)row);
    }
    sdFClose(2);
    return;
  }
  missing++;
  // плейсхолдер: сітка
  canvas.fillRect(x0, y0, x1 - x0, y1 - y0, C_PANEL);
  for (int gx = sx; gx < sx + 256; gx += 32)
    if (gx >= x0 && gx < x1) canvas.drawFastVLine(gx, y0, y1 - y0, C_PANEL2);
  for (int gy = sy; gy < sy + 256; gy += 32)
    if (gy >= y0 && gy < y1) canvas.drawFastHLine(x0, gy, x1 - x0, C_PANEL2);
  if (sdExists(tilePath(z, wx, ty, ".png"))) {
    if (pendDecZ < 0) { pendDecZ = z; pendDecX = wx; pendDecY = ty; }
  } else if (dl == DL_IDLE) {
    requestDownload(z, wx, ty);
  }
}

static void renderBase() {
  double cx, cy;
  ll2px(cLat, cLon, mz, cx, cy);
  double left = cx - W / 2.0, top = cy - (MY0 + MH / 2.0);
  int tx0 = (int)floor(left / 256), ty0 = (int)floor(top / 256);
  missing = 0;
  for (int ty = ty0; ty * 256 - top < H; ty++)
    for (int tx = tx0; tx * 256 - left < W; tx++) drawTile(mz, tx, ty, (int)lround(tx * 256 - left), (int)lround(ty * 256 - top));
  // слід
  if (trail && trailCnt > 1) {
    int px = 0, py = 0;
    for (int i = 0; i < trailCnt; i++) {
      LL &p = trail[(trailPos - trailCnt + i + TRAIL_N) % TRAIL_N];
      double x, y;
      ll2px(p.lat, p.lon, mz, x, y);
      int sx = (int)lround(x - left), sy = (int)lround(y - top);
      if (i) canvas.drawLine(px, py, sx, sy, 0xF81F);
      px = sx; py = sy;
    }
  }
  // вузли LoRa з позицією
  static double sLeft, sTop;
  sLeft = left; sTop = top;
  loraForEachPos([](const char *nm, double lat, double lon) {
    double x, y;
    ll2px(lat, lon, mz, x, y);
    int sx = (int)lround(x - sLeft), sy = (int)lround(y - sTop);
    if (sx < -20 || sx > W + 20 || sy < MY0 || sy > H) return;
    canvas.fillRect(sx - 3, sy - 3, 7, 7, C_ACCENT2);
    canvas.drawRect(sx - 3, sy - 3, 7, 7, C_BG);
    canvas.setFont(&fonts::Font0);
    canvas.setTextDatum(middle_left);
    canvas.setTextColor(C_BG, C_ACCENT2);
    canvas.drawString(nm, sx + 6, sy);
  });
  // я
  if (havePos) {
    double x, y;
    ll2px(gps.fix ? gps.lat : cLat, gps.fix ? gps.lon : cLon, mz, x, y);
    int sx = (int)lround(x - left), sy = (int)lround(y - top);
    lastMarkX = sx; lastMarkY = sy;
    if (gps.fix && gps.hdop < 20) {
      // коло точності: hdop*5 м
      double mpp = 156543.03 * cos(gps.lat * PI / 180) / (1 << mz);
      int r = (int)(gps.hdop * 5 / mpp);
      if (r > 8 && r < 120) canvas.drawCircle(sx, sy, r, C_ACCENT);
    }
    canvas.fillCircle(sx, sy, 6, C_BG);
    canvas.fillCircle(sx, sy, 5, gps.fix ? 0x041F : C_DIM);
    canvas.fillCircle(sx, sy, 2, 0xFFFF);
    if (gps.fix && gps.speedKmh > 3) {
      float a = (gps.course - 90) * PI / 180;
      canvas.drawWideLine(sx, sy, sx + cosf(a) * 14, sy + sinf(a) * 14, 2, 0x041F);
    }
  }
  // масштаб
  double mpp = 156543.03 * cos(cLat * PI / 180) / (1 << mz);
  static const int steps[] = {10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 200000, 500000};
  int m = steps[0];
  for (int s : steps) if (s / mpp < 70) m = s;
  int bw = (int)(m / mpp);
  canvas.fillRect(3, H - 21, bw + 4, 9, 0xFFFF);
  canvas.drawFastHLine(5, H - 14, bw, C_BG);
  canvas.drawFastVLine(5, H - 17, 4, C_BG);
  canvas.drawFastVLine(5 + bw, H - 17, 4, C_BG);
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_BG);
  canvas.drawString(m >= 1000 ? String(m / 1000) + "km" : String(m) + "m", 8, H - 21);
  // атрибуція (CC-BY-SA)
  canvas.setTextDatum(bottom_right);
  canvas.setTextColor(0x8410, 0xFFFF);
  canvas.drawString("OpenTopoMap OSM", W - 1, H - 1);
  canvas.setTextDatum(top_left);
}

void drawMap() {
  uint32_t now = millis();
  // база з SD — лише коли щось змінилось або раз на 1.5 с (інакше екран не очищується)
  if (havePos && gps.fix) {
    double x, y, cx, cy;
    ll2px(gps.lat, gps.lon, mz, x, y);
    ll2px(cLat, cLon, mz, cx, cy);
    if (follow && (fabs(x - cx) > 1 || fabs(y - cy) > 1)) dirty = true;
  }
  if (dirty || now - lastRender > 1500) {
    if (follow && gps.fix) { cLat = gps.lat; cLon = gps.lon; }
    renderBase();
    lastRender = now;
    dirty = false;
  }
  drawHeader("MAP");
  canvas.setFont(&fonts::Font0);
  canvas.setTextDatum(top_left);
  canvas.setTextColor(C_DIM);
  String s = "z" + String(mz);
  if (dl == DL_BUSY) s = "loading  " + s;
  else if (missing && !wifiConnected()) s = "offline  " + s;
  if (!gps.fix) s = (gpsOk() ? "no fix  " : "no GPS  ") + s;
  if (!follow) s = "free  " + s;
  canvas.drawString(s, 30, 3);
  canvas.setTextDatum(top_left);
}

void mapEnter() {
  static bool loaded = false;
  if (!loaded) { loaded = true; if (!havePos) loadLastPos(); }
  if (gps.fix) { cLat = gps.lat; cLon = gps.lon; havePos = true; }
  if (!trail) trail = (LL *)calloc(TRAIL_N, sizeof(LL));
  follow = true;
  dirty = true;
}

bool mapActive();
void mapTick() {
  // слід і збереження позиції — завжди, коли є фікс
  static uint32_t lastTrail = 0, lastSave = 0;
  static double sLat = 0, sLon = 0;
  uint32_t now = millis();
  if (gps.fix) {
    havePos = true;
    if (trail && now - lastTrail > 5000) {
      lastTrail = now;
      LL &prev = trail[(trailPos - 1 + TRAIL_N) % TRAIL_N];
      if (!trailCnt || distanceM(prev.lat, prev.lon, gps.lat, gps.lon) > 5) {
        trail[trailPos] = {(float)gps.lat, (float)gps.lon};
        trailPos = (trailPos + 1) % TRAIL_N;
        if (trailCnt < TRAIL_N) trailCnt++;
      }
    }
    if (now - lastSave > 300000 && distanceM(sLat, sLon, gps.lat, gps.lon) > 200) {
      lastSave = now;
      sLat = gps.lat; sLon = gps.lon;
      saveLastPos();
    }
  }
  if (dl == DL_DONE) {
    if (dlOk) dlCount++;
    else { dlFail++; fails[failPos] = {dlZ, dlX, dlY, now}; failPos = (failPos + 1) % 8; }
    dl = DL_IDLE;
    dirty = true;
  }
  if (!mapActive()) { pendDecZ = -1; return; }
  if (pendDecZ >= 0 && dl == DL_IDLE) {  // не одночасно з завантаженням (SPI/SD)
    decodeTile(pendDecZ, pendDecX, pendDecY);
    pendDecZ = -1;
    dirty = true;
  }
}

void mapInput(const Input &in) {
#ifdef HW_DIAG
  if (key(in, '!')) {  // знімок екрана в Serial (swap565)
    Serial.printf("\nSHOT %d %d\n", W, H);
    Serial.write((const uint8_t *)canvas.getBuffer(), W * H * 2);
    Serial.flush();
    Serial.println("\nENDSHOT");
    return;
  }
  if (key(in, '@')) {  // тест: імітація фіксу біля центру
    gps.fix = true; gps.lat = cLat + 0.001; gps.lon = cLon + 0.002; gps.hdop = 3; gps.lastFix = millis();
    gps.speedKmh = 10; gps.course = 45; havePos = true;
    return;
  }
#endif
  double cx, cy;
  ll2px(cLat, cLon, mz, cx, cy);
  int step = in.fn ? 120 : 48;
  bool moved = false;
  if (in.up) { cy -= step; moved = true; }
  if (in.down) { cy += step; moved = true; }
  if (in.left) { cx -= step; moved = true; }
  if (in.right) { cx += step; moved = true; }
  if (moved) {
    px2ll(cx, cy, mz, cLat, cLon);
    follow = false;
    dirty = true;
  }
  for (char ch : in.text) {
    if ((ch == '=' || ch == '+') && mz < ZMAX) { mz++; dirty = true; }
    if ((ch == '-' || ch == '_') && mz > ZMIN) { mz--; dirty = true; }
  }
  if (key(in, 'f') || in.enter) {
    follow = true;
    if (gps.fix) { cLat = gps.lat; cLon = gps.lon; }
    dirty = true;
    toast(gps.fix ? "Following GPS" : "No GPS fix yet");
  }
}

#ifdef HW_DIAG
void mapDiag() {
  Serial.printf("  map| z=%d c=%.5f,%.5f follow=%d dl=%d ok=%lu fail=%lu dec=%lu missing=%d heap=%u largest=%u\n", mz, cLat, cLon,
                follow, (int)dl, (unsigned long)dlCount, (unsigned long)dlFail, (unsigned long)decCount, missing,
                (unsigned)ESP.getFreeHeap(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}
#endif
