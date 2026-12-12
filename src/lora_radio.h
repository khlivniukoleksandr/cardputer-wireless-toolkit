// Радіомодуль SX1262, спільний для чату (lora.cpp) і сканера (subghz.cpp).
// Сидить на одній SPI-шині з SD-карткою, тому всі транзакції йдуть під м'ютексом SD.
#pragma once
#include "app.h"
#include <RadioLib.h>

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

// доступ до setRx() без перенастроювання пакета/IRQ - для швидкої розгортки
class Radio : public SX1262 {
 public:
  using SX1262::SX1262;
  int16_t rxRaw() { return setRx(RADIOLIB_SX126X_RX_TIMEOUT_INF); }
  Module *mod() { return getMod(); }
};

enum RMode : uint8_t { RM_OFF, RM_MESH, RM_SCAN };

extern Radio *radio;
extern bool loraOk;
extern RMode rmode;
bool loraMeshConfig();  // повернути радіо в режим чату
