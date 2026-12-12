// Список екранів і їхні функції
#pragma once
#include "ui.h"

enum Screen : uint8_t {
  S_MENU, S_WIFI, S_PASS, S_CONNECT, S_DEVICES, S_TRACK, S_INFO, S_GUARD, S_AIR, S_CAM,
  S_DIAG, S_BLE, S_BLEGUARD, S_SENSORS, S_LOG, S_SETTINGS, S_DF, S_IR, S_IRFIND, S_IRCUSTOM, S_ALERTS, S_FOCUS,
  S_IRUNI, S_IRFILES, S_SOUND, S_MOTION, S_ENV, S_GPS, S_WARDRIVE, S_LORA, S_SUBGHZ, S_NOW,
  S_COUNT
};
extern Screen scr;
void go(Screen s);

void drawMenu();      void menuInput(const Input &in);
void drawWifiList();  void wifiInput(const Input &in);
void drawPassword();  void passInput(const Input &in);
void drawConnect();   void connectInput(const Input &in);  void connectPoll();
void drawDevices();   void devicesInput(const Input &in);
void drawTrack();     void trackInput(const Input &in);
void drawInfo();      void infoInput(const Input &in);
void drawGuard();     void guardInput(const Input &in);
void drawAir();       void airInput(const Input &in);
void drawCam();       void camInput(const Input &in);
void drawDiag();      void diagInput(const Input &in);
void drawBle();       void bleInput(const Input &in);
void drawBleGuard();  void bleGuardInput(const Input &in);
void drawSensors();   void sensorsInput(const Input &in);
void drawLog();       void logInput(const Input &in);
void drawSettings();  void settingsInput(const Input &in);
void drawDF();        void dfInput(const Input &in);
void drawAlerts();    void alertsInput(const Input &in);
void drawFocus();     void focusInput(const Input &in);
void drawIR();        void irInput(const Input &in);
void drawIRFind();    void irFindInput(const Input &in);
void drawIRCustom();  void irCustomInput(const Input &in);
void drawIRUni();     void irUniInput(const Input &in);
void drawIRFiles();   void irFilesInput(const Input &in);
void drawSound();     void soundInput(const Input &in);
void drawMotion();    void motionInput(const Input &in);
void drawGps();       void gpsInput(const Input &in);
void drawWardrive();  void wardriveInput(const Input &in);
void drawLora();      void loraInput(const Input &in);
void drawSubghz();    void subghzInput(const Input &in);
void drawEnv();       void envInput(const Input &in);
void drawNow();       void nowInput(const Input &in);
