// Кольори, примітиви малювання, введення
#pragma once
#include <Arduino.h>
#include <M5Cardputer.h>

extern M5Canvas canvas;
constexpr int W = 240, H = 135, HEAD_H = 13, HINT_Y = 124;

constexpr uint16_t C_BG = 0x0000;
constexpr uint16_t C_PANEL = 0x10A2;
constexpr uint16_t C_PANEL2 = 0x2124;
constexpr uint16_t C_LINE = 0x39E7;
constexpr uint16_t C_TEXT = 0xFFFF;
constexpr uint16_t C_DIM = 0x8C51;
constexpr uint16_t C_ACCENT = 0x05BF;
constexpr uint16_t C_ACCENT2 = 0xFD20;
constexpr uint16_t C_GOOD = 0x07E8;
constexpr uint16_t C_WARN = 0xFE60;
constexpr uint16_t C_BAD = 0xF8A2;
constexpr uint16_t C_SAVED = 0x47EA;
constexpr uint16_t C_KEY = 0xFFE0;

uint16_t lerp565(uint16_t a, uint16_t b, float t);
uint16_t rssiColor(float r);
String fit(const String &s, int maxW);
void drawHeader(const char *title);
void drawHint(const char *h);
void drawBars(int x, int y, int rssi, uint16_t col);
void drawScrollbar(int top, int visible, int total, int y0, int h);
void drawSpinner(int cx, int cy, int r, uint16_t col);
void drawSpark(int x, int y, int w, int h, const uint16_t *data, int n, int pos, uint16_t col, uint16_t maxv);
void drawToast();
void toast(const String &m, uint16_t col = C_ACCENT, uint32_t ms = 1800);
void beep(int f, int ms);
void alarmBeep();
void listScroll(int &sel, int &top, int count, int rows);
void drawEmpty(const char *msg, bool spin);
String fmtRate(float bps);
void drawMenuIcon(int idx, int cx, int cy, uint16_t c, uint16_t bg);
void drawSectionIcon(int sec, int cx, int cy, float scale, uint16_t c, uint16_t bg);
extern bool inputRepeatAll;  // автоповтор будь-якої клавіші (пульт)

struct Input {
  bool up = false, down = false, left = false, right = false;
  bool enter = false, back = false, tab = false, del = false, fn = false, any = false;
  String text;
};
Input readInput();
bool key(const Input &in, char c);  // нечутливо до регістру
