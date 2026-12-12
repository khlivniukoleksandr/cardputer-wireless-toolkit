// Спільне для модулів ІЧ: ir.cpp, ir_remote.cpp, ir_files.cpp
#pragma once
#include "app.h"
#include "ir_db.h"

enum Proto : uint8_t {
  P_NEC, P_NECX, P_NEC42, P_NEC42X, P_SAMSUNG, P_SIRC, P_SIRC15, P_SIRC20, P_RC5, P_RC5X, P_RC6, P_KASEIKYO,
  P_RCA, P_PIONEER, P_COUNT, P_RAW = 255
};
inline const char *const PROTO_NAME[P_COUNT] = {"NEC",    "NECext", "NEC42", "NEC42ext", "Samsung32",
                                                "SIRC",   "SIRC15", "SIRC20", "RC5",     "RC5X",
                                                "RC6",    "Kaseikyo", "RCA", "Pioneer"};

inline const uint8_t PROTO_KHZ[P_COUNT] = {38, 38, 38, 38, 38, 40, 40, 40, 36, 36, 36, 38, 38, 40};

enum IrKey : uint8_t {
  K_POWER, K_VOLUP, K_VOLDN, K_MUTE, K_CHUP, K_CHDN, K_INPUT, K_UP, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_MENU, K_HOME,
  K_BACK, K_EXIT, K_D0, K_D9 = K_D0 + 9, K_INFO, K_GUIDE, K_PLAY, K_PAUSE, K_STOP, K_REW, K_FF, K_NETFLIX,
  K_YOUTUBE, K_SETTINGS, K_RED, K_GREEN, K_YELLOW, K_BLUE, K_SLEEP, K_SUBS, K_COUNT
};
constexpr uint16_t IR_NO_CODE = 0xFFFF;

extern std::vector<uint32_t> irPulses;  // мітка, пауза, мітка, ... (мкс)
void irPut(bool isMark, uint32_t us);
int irProtoByName(const char *n);

bool irSendCode(uint8_t p, uint32_t a, uint32_t c);
bool irSendPulses(uint32_t freq, float duty);
bool irSendDb(uint16_t ci);
bool irSendKey(int s, int k);
String irCodeDesc(uint16_t ci);

int irCurSet();
const char *irSetBrand(int s);
void irSetPos(int s, int &idx, int &cnt);
uint16_t irKeyCode(int s, int k);

extern String irLastTx;
extern uint32_t irLastTxMs;
extern int irFlashKey;
