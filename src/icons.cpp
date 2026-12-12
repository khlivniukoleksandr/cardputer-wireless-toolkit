// Іконки меню і розділів
#include "app.h"

// 18x18
void drawMenuIcon(int idx, int cx, int cy, uint16_t c, uint16_t bg) {
  switch (idx) {
    case 0:  // WiFi
      for (int k = 0; k < 3; k++) canvas.fillArc(cx, cy + 6, 3 + k * 4, 4 + k * 4, 225, 315, c);
      canvas.fillCircle(cx, cy + 6, 1, c);
      break;
    case 1:  // Devices
      canvas.drawRoundRect(cx - 9, cy - 6, 12, 9, 1, c);
      canvas.drawFastHLine(cx - 6, cy + 5, 6, c);
      canvas.fillRoundRect(cx + 2, cy - 3, 7, 10, 1, bg);
      canvas.drawRoundRect(cx + 2, cy - 3, 7, 10, 1, c);
      break;
    case 2: {  // Tracker / radar
      canvas.drawCircle(cx, cy, 8, c);
      canvas.drawCircle(cx, cy, 4, c);
      float a = (millis() % 2000) / 2000.0f * 360.0f;
      canvas.fillArc(cx, cy, 0, 8, a - 50, a, lerp565(c, bg, 0.55f));
      canvas.fillCircle(cx + 3, cy - 4, 1, C_BAD);
      break;
    }
    case 3:  // Guard - щит
      canvas.fillTriangle(cx - 7, cy - 2, cx + 7, cy - 2, cx, cy + 9, c);
      canvas.fillRoundRect(cx - 7, cy - 8, 15, 7, 2, c);
      canvas.drawLine(cx - 3, cy, cx - 1, cy + 3, bg);
      canvas.drawLine(cx - 1, cy + 3, cx + 4, cy - 3, bg);
      break;
    case 4:  // Air - антена з хвилями
      canvas.drawLine(cx, cy - 2, cx - 4, cy + 8, c);
      canvas.drawLine(cx, cy - 2, cx + 4, cy + 8, c);
      canvas.fillCircle(cx, cy - 3, 2, c);
      canvas.fillArc(cx, cy - 3, 5, 6, 200, 250, c);
      canvas.fillArc(cx, cy - 3, 5, 6, 290, 340, c);
      canvas.fillArc(cx, cy - 3, 8, 9, 200, 250, c);
      canvas.fillArc(cx, cy - 3, 8, 9, 290, 340, c);
      break;
    case 5:  // Camera finder
      canvas.fillRoundRect(cx - 9, cy - 5, 14, 11, 2, c);
      canvas.fillTriangle(cx + 5, cy, cx + 9, cy - 4, cx + 9, cy + 5, c);
      canvas.fillCircle(cx - 2, cy, 3, bg);
      canvas.fillCircle(cx - 2, cy, 1, c);
      break;
    case 6:  // Diag - пульс
      canvas.drawLine(cx - 9, cy + 1, cx - 4, cy + 1, c);
      canvas.drawLine(cx - 4, cy + 1, cx - 2, cy - 7, c);
      canvas.drawLine(cx - 2, cy - 7, cx + 1, cy + 7, c);
      canvas.drawLine(cx + 1, cy + 7, cx + 3, cy + 1, c);
      canvas.drawLine(cx + 3, cy + 1, cx + 9, cy + 1, c);
      break;
    case 7:  // BLE
    case 8: {  // BLE Guard
      int x = idx == 8 ? cx - 3 : cx;
      canvas.drawLine(x - 4, cy - 4, x + 4, cy + 4, c);
      canvas.drawLine(x - 4, cy + 4, x + 4, cy - 4, c);
      canvas.drawLine(x, cy - 8, x, cy + 8, c);
      canvas.drawLine(x, cy - 8, x + 4, cy - 4, c);
      canvas.drawLine(x, cy + 8, x + 4, cy + 4, c);
      if (idx == 8) {
        canvas.fillCircle(cx + 6, cy + 4, 4, C_BAD);
        canvas.drawFastVLine(cx + 6, cy + 2, 3, C_TEXT);
        canvas.drawPixel(cx + 6, cy + 6, C_TEXT);
      }
      break;
    }
    case 9:  // Sensors - термометр
      canvas.fillRoundRect(cx - 2, cy - 8, 5, 12, 2, c);
      canvas.fillCircle(cx, cy + 5, 4, c);
      canvas.fillRect(cx - 1, cy - 6, 2, 9, bg);
      canvas.fillCircle(cx, cy + 5, 2, C_BAD);
      canvas.drawFastHLine(cx + 4, cy - 5, 3, c);
      canvas.drawFastHLine(cx + 4, cy - 2, 3, c);
      break;
    case 10:  // Log
      canvas.drawRoundRect(cx - 7, cy - 8, 14, 17, 2, c);
      for (int k = 0; k < 4; k++) canvas.drawFastHLine(cx - 4, cy - 5 + k * 4, 8, c);
      break;
    case 12: {  // Direction - компас
      canvas.drawCircle(cx, cy, 8, c);
      float a = (millis() % 4000) / 4000.0f * 2 * PI;
      a = sinf(a) * 0.6f - PI / 2;
      float pa = a + PI / 2;
      canvas.fillTriangle(cx + cosf(a) * 7, cy + sinf(a) * 7, cx + cosf(pa) * 3, cy + sinf(pa) * 3,
                          cx - cosf(pa) * 3, cy - sinf(pa) * 3, C_BAD);
      canvas.fillTriangle(cx - cosf(a) * 7, cy - sinf(a) * 7, cx + cosf(pa) * 3, cy + sinf(pa) * 3,
                          cx - cosf(pa) * 3, cy - sinf(pa) * 3, c);
      break;
    }
    case 13:  // TV Remote - пульт
      canvas.drawRoundRect(cx - 4, cy - 8, 9, 17, 3, c);
      canvas.fillCircle(cx, cy - 4, 2, C_BAD);
      canvas.fillRect(cx - 2, cy + 1, 2, 2, c);
      canvas.fillRect(cx + 1, cy + 1, 2, 2, c);
      canvas.fillRect(cx - 2, cy + 4, 2, 2, c);
      canvas.fillRect(cx + 1, cy + 4, 2, 2, c);
      canvas.fillArc(cx, cy - 8, 6, 7, 230, 310, c);
      break;
    case 14:  // Find my TV - телевізор
      canvas.drawRoundRect(cx - 9, cy - 6, 18, 12, 2, c);
      canvas.drawLine(cx - 3, cy + 8, cx + 3, cy + 8, c);
      canvas.drawFastVLine(cx, cy + 6, 2, c);
      canvas.fillArc(cx, cy, 2, 3, -60, 240, c);
      canvas.drawFastVLine(cx, cy - 3, 3, c);
      break;
    case 15:  // Code - шістнадцяткові
      canvas.setFont(&fonts::Font0);
      canvas.setTextDatum(middle_center);
      canvas.setTextColor(c);
      canvas.drawString("0x", cx, cy - 3);
      canvas.drawFastHLine(cx - 7, cy + 5, 14, c);
      canvas.drawFastHLine(cx - 5, cy + 8, 10, c);
      break;
    case 16:  // Launcher - двері зі стрілкою
      canvas.drawRect(cx - 8, cy - 8, 10, 17, c);
      canvas.drawLine(cx - 2, cy, cx + 8, cy, c);
      canvas.fillTriangle(cx + 9, cy, cx + 5, cy - 4, cx + 5, cy + 4, c);
      break;
    case 17:  // Suspects - трикутник
      canvas.fillTriangle(cx, cy - 8, cx - 9, cy + 7, cx + 9, cy + 7, c);
      canvas.fillRect(cx - 1, cy - 3, 2, 6, bg);
      canvas.fillRect(cx - 1, cy + 4, 2, 2, bg);
      break;
    case 18:  // Deep monitor - лупа
      canvas.drawCircle(cx - 2, cy - 2, 6, c);
      canvas.drawCircle(cx - 2, cy - 2, 5, c);
      canvas.drawWideLine(cx + 2, cy + 2, cx + 8, cy + 8, 2, c);
      canvas.fillCircle(cx - 2, cy - 2, 2, C_BAD);
      break;
    case 19:  // Universal - промені
      canvas.fillCircle(cx - 5, cy + 3, 3, C_BAD);
      for (int k = 0; k < 3; k++) canvas.fillArc(cx - 5, cy + 3, 6 + k * 4, 7 + k * 4, 290, 350, c);
      break;
    case 20:  // SD-файли - картка
      canvas.drawLine(cx - 6, cy - 8, cx + 3, cy - 8, c);
      canvas.drawLine(cx + 3, cy - 8, cx + 7, cy - 4, c);
      canvas.drawFastVLine(cx + 7, cy - 4, 13, c);
      canvas.drawFastVLine(cx - 6, cy - 8, 17, c);
      canvas.drawFastHLine(cx - 6, cy + 8, 14, c);
      for (int k = 0; k < 4; k++) canvas.fillRect(cx - 4 + k * 3, cy - 6, 2, 4, C_ACCENT2);
      break;
    case 21:  // Sound - еквалайзер
      for (int k = 0; k < 5; k++) {
        int h = 4 + (int)(fabsf(sinf(millis() / 180.0f + k * 1.3f)) * 10);
        canvas.fillRect(cx - 9 + k * 4, cy + 8 - h, 3, h, k == 4 ? C_BAD : c);
      }
      break;
    case 22:  // Motion - бульбашковий рівень
      canvas.drawRoundRect(cx - 10, cy - 4, 20, 9, 4, c);
      canvas.fillCircle(cx + (int)(sinf(millis() / 500.0f) * 5), cy, 2, C_GOOD);
      canvas.drawFastVLine(cx - 3, cy - 4, 9, c);
      canvas.drawFastVLine(cx + 3, cy - 4, 9, c);
      break;
    case 23:  // GPS - супутник/мітка
      canvas.fillCircle(cx, cy - 3, 6, c);
      canvas.fillCircle(cx, cy - 3, 2, bg);
      canvas.fillTriangle(cx - 5, cy, cx + 5, cy, cx, cy + 9, c);
      break;
    case 24:  // Wardriving - карта з точками
      canvas.drawRect(cx - 9, cy - 7, 18, 14, c);
      canvas.drawLine(cx - 9, cy + 2, cx + 9, cy - 3, c);
      canvas.fillCircle(cx - 4, cy - 2, 2, C_GOOD);
      canvas.fillCircle(cx + 4, cy + 3, 2, C_WARN);
      break;
    case 25:  // LoRa chat - бульбашка повідомлення
      canvas.drawRoundRect(cx - 9, cy - 7, 18, 12, 3, c);
      canvas.fillTriangle(cx - 5, cy + 4, cx - 1, cy + 4, cx - 6, cy + 9, c);
      for (int k = -1; k <= 1; k++) canvas.fillCircle(cx + k * 5, cy - 1, 1, c);
      break;
    case 26:  // Sub-GHz - спектр
      for (int k = 0; k < 7; k++) {
        int h = 3 + (int)(6 * (1 + sinf(millis() / 300.0f + k * 1.3f)));
        canvas.fillRect(cx - 10 + k * 3, cy + 8 - h, 2, h, k == 3 ? C_WARN : c);
      }
      break;
    case 27:  // Environment - термометр
      canvas.drawRoundRect(cx - 2, cy - 9, 5, 13, 2, c);
      canvas.fillCircle(cx, cy + 5, 4, c);
      canvas.fillRect(cx - 1, cy - 3, 3, 6, C_WARN);
      canvas.drawFastHLine(cx + 4, cy - 6, 3, c);
      canvas.drawFastHLine(cx + 4, cy - 2, 3, c);
      break;
    case 28:  // ESP-NOW - два пристрої і хвилі
      canvas.drawRect(cx - 10, cy - 3, 5, 8, c);
      canvas.drawRect(cx + 6, cy - 3, 5, 8, c);
      canvas.drawArc(cx, cy + 1, 4, 3, 220, 320, C_ACCENT2);
      canvas.drawArc(cx, cy + 1, 8, 7, 230, 310, C_ACCENT2);
      break;
    default:  // Settings - шестерня
      for (int k = 0; k < 8; k++) canvas.fillArc(cx, cy, 5, 8, k * 45 - 12, k * 45 + 12, c);
      canvas.fillCircle(cx, cy, 6, c);
      canvas.fillCircle(cx, cy, 2, bg);
      break;
  }
}

// Великі іконки розділів (масштабовані)
void drawSectionIcon(int sec, int cx, int cy, float s, uint16_t c, uint16_t bg) {
  auto S = [&](float v) { return (int)lroundf(v * s); };
  switch (sec) {
    case 0: {  // WiFi
      int by = cy + S(14);
      for (int k = 0; k < 3; k++) canvas.fillArc(cx, by, S(9 + k * 9), S(14 + k * 9), 225, 315, c);
      canvas.fillCircle(cx, by - S(2), S(4), c);
      break;
    }
    case 1: {  // Bluetooth
      int w = max(2, S(3));
      canvas.drawWideLine(cx, cy - S(17), cx, cy + S(17), w, c);
      canvas.drawWideLine(cx, cy - S(17), cx + S(9), cy - S(8), w, c);
      canvas.drawWideLine(cx + S(9), cy - S(8), cx - S(9), cy + S(9), w, c);
      canvas.drawWideLine(cx, cy + S(17), cx + S(9), cy + S(8), w, c);
      canvas.drawWideLine(cx + S(9), cy + S(8), cx - S(9), cy - S(9), w, c);
      break;
    }
    case 2: {  // Infrared - пульт з хвилями
      canvas.fillRoundRect(cx - S(8), cy - S(6), S(16), S(26), S(4), c);
      canvas.fillCircle(cx, cy - S(1), S(3), bg);
      for (int r = 0; r < 2; r++)
        for (int q = 0; q < 2; q++) canvas.fillRect(cx - S(5) + q * S(7), cy + S(5) + r * S(6), S(3), S(3), bg);
      float t = (millis() % 1200) / 1200.0f;
      for (int k = 0; k < 3; k++) {
        float ph = fmodf(t + k / 3.0f, 1.0f);
        uint16_t wc = lerp565(c, bg, ph);
        int rr = S(6 + ph * 14);
        canvas.fillArc(cx, cy - S(8), rr, rr + max(1, S(2)), 235, 305, wc);
      }
      break;
    }
    case 4: {  // Alerts - трикутник з пульсом
      int r = S(19);
      canvas.fillTriangle(cx, cy - r, cx - r - S(3), cy + S(14), cx + r + S(3), cy + S(14), c);
      canvas.fillTriangle(cx, cy - r + S(6), cx - r + S(3), cy + S(10), cx + r - S(3), cy + S(10), bg);
      canvas.fillRoundRect(cx - S(2), cy - S(6), max(2, S(4)), S(11), S(2), c);
      canvas.fillCircle(cx, cy + S(7), max(1, S(2)), c);
      if ((millis() / 500) % 2 && suspectCount()) canvas.drawCircle(cx, cy, S(26), lerp565(c, bg, 0.5f));
      break;
    }
    case 5: {  // Radio - щогла з хвилями
      canvas.fillTriangle(cx, cy - S(8), cx - S(9), cy + S(18), cx + S(9), cy + S(18), c);
      canvas.fillTriangle(cx, cy - S(1), cx - S(4), cy + S(16), cx + S(4), cy + S(16), bg);
      canvas.fillCircle(cx, cy - S(10), max(2, S(4)), c);
      for (int k = 0; k < 2; k++) {
        canvas.fillArc(cx, cy - S(10), S(9 + k * 7), S(11 + k * 7), 300, 360 + 60, c);
        canvas.fillArc(cx, cy - S(10), S(9 + k * 7), S(11 + k * 7), 120, 240, c);
      }
      break;
    }
    case 6: {  // Sensors - хвиля звуку
      int w = S(22);
      for (int x = -w; x < w; x++) {
        float a = sinf(x * 0.35f / max(0.3f, s) + millis() / 200.0f) * S(12) * (1 - fabsf((float)x / w));
        canvas.fillRect(cx + x, cy - (int)fabsf(a), 1, max(1, (int)fabsf(a) * 2), c);
      }
      break;
    }
    default: {  // System - шестерня
      for (int k = 0; k < 8; k++) canvas.fillArc(cx, cy, S(11), S(17), k * 45 - 11 + millis() / 40 % 45, k * 45 + 11 + millis() / 40 % 45, c);
      canvas.fillCircle(cx, cy, S(12), c);
      canvas.fillCircle(cx, cy, S(5), bg);
      break;
    }
  }
}
