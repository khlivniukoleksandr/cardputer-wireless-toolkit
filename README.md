# Cardputer Wireless Toolkit

[![Build firmware](https://github.com/khlivniukoleksandr/cardputer-wireless-toolkit/actions/workflows/build.yml/badge.svg)](https://github.com/khlivniukoleksandr/cardputer-wireless-toolkit/actions/workflows/build.yml)

**Device Analyzer** — a pocket WiFi / Bluetooth / IR / LoRa toolkit for the **M5Stack Cardputer ADV** (ESP32-S3).
Find devices on your network, walk to them by signal strength, spot suspicious behaviour, watch the air for attacks, control your TV,
map WiFi with GPS, chat over Meshtastic LoRa and use the built-in microphone and motion sensor — all from the Cardputer screen.

> Detection and diagnostics only: the firmware never sends deauth, beacon spam or fake portals.
> Use it on networks and devices you own or are allowed to test.

## Install

**From an SD card (M5Launcher)**
1. Download `DeviceAnalyzer_v*.bin` from [Releases](../../releases) (or take it from [`release/`](release)).
2. Copy it to the SD card and install it from [M5Launcher](https://github.com/bmorcelli/Launcher).
3. To get back to the Launcher: *System → Launcher*, or hold **Enter** while powering on.

**From source**
```bash
pio run -t upload          # PlatformIO, env: cardputer-adv
```

Every push to `main` is built by GitHub Actions; the fresh binary appears in the **latest** pre-release.
Tags like `v3.2` create a normal release.

## Controls

| Key | Action |
|---|---|
| `;` `.` `,` `/` | up / down / left / right |
| `Enter` | open / select |
| `` ` `` | back |
| `Tab` | switch page / mode |
| `1`–`7` | jump to a menu section |

Hints for the current screen are always shown at the bottom. The same keys work over the USB serial port.

## Sections

The main menu is a carousel of sections — swipe with `,` `/`, open with `Enter`.

### WiFi
- **Networks** — scan, connect, saved passwords (saved networks are highlighted, auto-connect on boot).
- **Devices** — everyone on your network: IP, MAC, vendor and name (from ARP, DHCP, mDNS, SSDP, NetBIOS, UPnP). A blinking red dot marks devices with recent suspicious activity.
- **Tracker** — Geiger-style beeper: walk towards the device, see RSSI, estimated distance and hot/cold trend.
- **Direction** — gyro direction finder: turn around once and an arrow points to the device (your body blocks the signal from behind). *ON TARGET* lights up when you face it.
- **Air monitor** — channel analyzer with best-channel tip, deauth-flood, beacon-spam and Evil Twin detection, `.pcap` capture to SD.
- **Camera finder** — ranks devices that upload nonstop (likely hidden cameras).
- **Diagnostics** — router and internet ping, jitter, loss and DNS speed.

### Alerts
- **Suspects** — devices flagged by the network guard, with a plain-language reason: ARP scan, MITM / ARP spoofing, rogue DHCP, IP conflict, traffic flood or spikes, nonstop IoT upload, DHCP loop, stuck WiFi link.
- **Deep monitor** — watch one device as closely as possible: per-second traffic, packet sizes, frame types and retries, what it broadcasts, which IPs it looks for, periodic "phone home" bursts, open ports and an automatic verdict. Can record the device's frames to `.pcap`.
- **Guard** — live top talkers of the whole network.
- **Event log** — every event, also written to the SD card.

### Bluetooth
- **Scanner** — all BLE devices around, with filters (trackers, named, sensors).
- **Tracker / Direction** — the same beeper and direction finder for a BLE device.
- **BLE Guard** — warns about AirTag / SmartTag / Tile / Google Find My trackers following you, and about BLE popup spam (Apple, Fast Pair, Samsung, Swift Pair).
- **Sensors** — reads Xiaomi / pvvx / ATC / BTHome thermometers.

### Infrared
Built-in database of **366 TV remotes from 108 brands** (generated from [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB), CC0).
Protocols match Flipper Zero: NEC, NECext, NEC42, Samsung32, SIRC 12/15/20, RC5/RC5X, RC6, Kaseikyo (Panasonic), RCA, Pioneer and raw signals.
- **TV Remote** — power, volume, channels, D-pad, menu/home/back, digits; `Tab` opens extra keys (info, guide, play/pause, Netflix, YouTube, color keys…). `B` picks the brand, `N` the next remote of that brand.
- **Find my TV** — sends every known POWER code in turn; press `Enter` when the TV reacts and the matching remote is selected.
- **Universal** — fires every known code for POWER, MUTE, VOL±, CH± or INPUT (plus a Flipper `tv.ir` from the SD card, if present).
- **SD .ir files** — opens Flipper / Bruce `.ir` files from `/DeviceAnalyzer/ir/`, `/infrared/`, `/IR/` or `/BruceIR/`; `Tab` sends all signals with the same name. The Flipper universal library (`tv.ir`, `audio.ir`, `projector.ir`, `ac.ir` from `applications/main/infrared/resources/infrared/assets` of the Flipper firmware) can go to `/DeviceAnalyzer/ir/universal/`.
- **Code / Scan** — send any code (same address/command as in `.ir` files) or scan all commands for an address.

### Radio
Needs the **M5Stack Cap LoRa868** (SX1262 LoRa + ATGM336H GPS) on the EXT port; ESP-NOW works without it.
- **GPS** — fix, coordinates, altitude, speed, satellites with signal bars; `L` records a track to SD. Sets the clock when there is no internet time.
  `Tab` opens the **map**: your position with heading and accuracy circle, the trail of the last ~20 min and LoRa nodes that shared their position.
  `+`/`-` zoom (2–17), arrows pan, `F` follows GPS again. With WiFi the tiles load by themselves (OpenTopoMap) and stay on the SD card,
  so places you have seen also work offline. For an offline map of a whole area, run `tools/map_tiles.py` on a PC with the SD card inserted:

  ```
  python3 tools/map_tiles.py --sd /media/$USER/<card> --lat 50.45 --lon 30.52 --radius 3 --zoom 12-16
  ```
- **Wardriving** — logs every WiFi network you pass with its GPS position in WiGLE CSV format (upload to wigle.net or open in QGIS / Google Earth).
- **LoRa chat** — text chat compatible with **Meshtastic** (EU_868, default `LongFast` channel, 869.525 MHz). Shows nodes with RSSI/SNR, hops and distance; `N` announces the Cardputer, `P` shares your GPS position. Messages arrive in the background with a pop-up.
- **Sub-GHz** — spectrum and waterfall of 863–870 MHz (`B` switches to 433 MHz): finds what transmits nearby (sensors, alarms, LoRaWAN, wireless meters) and logs every burst with frequency and band name.
- **ESP-NOW chat** — talk to other Cardputers running this firmware without any router; motion-guard alarms from other units arrive here. Broadcast frames are not encrypted.

### Sensors
- **Sound** — sound level meter (dB, 30 s history), spectrum with waterfall, and an **ultrasonic beacon detector** (17–23.5 kHz) that flags tracking tones from TV ads and apps. It learns the constant background first; `R` re-learns.
- **Motion** — bubble level and edge inclinometer (`Z` zero), **vibration meter** (mg RMS, peak, main frequency at ~380 Hz sampling) and **motion guard**: leave the Cardputer on your bag or door, any movement triggers a siren, a log entry and an ESP-NOW alert; disarm with your PIN.
- **Environment** — auto-detects Grove port A sensors: SHT3x/SHT4x, BMP280/BME280, QMP6988 (ENV II/III/IV), SCD40/41 CO2, BH1750 light. Shows values, dew point and a graph, logs to SD every minute.

### System
- **Settings** — sound, brightness, ping rate, distance calibration, tracker alarm, screen flip, SD card, known devices, saved WiFi.
- **Launcher** — return to M5Launcher.

## SD card

FAT32 and exFAT cards are supported. Logs go to `/DeviceAnalyzer/`:

| File | Content |
|---|---|
| `events.csv` | every event with date and time |
| `alerts.csv` | warnings and alerts only |
| `suspects.csv` | why a device was flagged (MAC, IP, reason, details) |
| `presence.csv` | devices joining and leaving the network |
| `focus.csv` | deep-monitor verdicts every 20 s |
| `devices_now.csv` | snapshot of all devices, refreshed every 5 min |
| `sessions.csv` | boots (version, reset reason, card info) and time sync |
| `exports/` | device and BLE exports |
| `pcap/` | packet captures |
| `ir/` | your `.ir` remotes, `ir/universal/` for the Flipper universal library |
| `exports/wigle_*.csv` | wardriving logs (WiGLE format) |
| `exports/track_*.csv` | GPS tracks |
| `map/Z/X/Y.565` | map tiles (cache and offline map), 128 KB each |
| `lora_chat.csv`, `lora_nodes.csv` | Meshtastic messages and newly heard nodes |
| `subghz.csv` | sub-GHz bursts (frequency, level, band) |
| `espnow_chat.csv` | ESP-NOW messages |
| `ultrasound.csv` | ultrasonic beacon detections |
| `motion.csv` | motion guard alarms |
| `env.csv` | Grove sensor readings, every minute |

Logs rotate at 4 MB.

## Limitations

- WiFi and Bluetooth share one radio and not enough RAM for both: WiFi pauses while a Bluetooth screen is open and reconnects afterwards.
- The ESP32-S3 cannot decode WiFi 6 (802.11ax) data frames, so traffic of such clients is only partly visible.
- Payloads of other devices are WPA-encrypted; analysis uses frame metadata and broadcasts.
- Without a compass the direction finder drifts ~10° per turn — do a fresh sweep every few metres.
- Only 2.4 GHz networks.
- The LoRa radio and the SD card share one SPI bus; both work, access is serialized.
- LoRa chat uses the default public Meshtastic channel only (no private channels or direct-message encryption).
- ESP-NOW units must be on the same WiFi channel (same router, or none connected = channel 1).
- The built-in microphone rolls off above ~20 kHz, so very high ultrasonic tones may be missed.
- HTTPS does not fit into the app partition, so online tiles come only from OpenTopoMap over plain HTTP. Each new tile pauses the screen for about a second while it is unpacked. Map data © OpenStreetMap contributors, SRTM; style © OpenTopoMap (CC-BY-SA).

## Project layout

```
src/
  main.cpp      setup, main loop, screen switching
  scr_main.cpp  menu carousel, WiFi list, log, settings
  scr_net.cpp   devices, tracker, info, guard, camera finder, diagnostics
  netcore.cpp   sniffer, device table, ARP/DHCP/mDNS/SSDP/NetBIOS, guard rules
  focus.cpp     suspects and deep monitor
  air.cpp       air monitor and pcap
  ble.cpp       BLE scanner, BLE guard, sensors
  df.cpp        gyro direction finder
  ir.cpp        IR transmitter (RMT), protocol encoders, remotes, .ir files
  ir_db.h       built-in TV remote database (generated)
  audio.cpp     sound meter, spectrum, ultrasonic beacon detector, FFT
  motion.cpp    level, vibration meter, motion guard
  gps.cpp       NMEA parser, GPS screen, track log, WiGLE wardriving
  map.cpp       GPS map: tile download, PNG unpacking, SD tile cache
  lora.cpp      SX1262 on the shared SPI bus, Meshtastic chat, sub-GHz scanner
  espnow.cpp    ESP-NOW chat and alerts
  env.cpp       Grove I2C environment sensors
  probe.cpp     port scan and HTTP banner
  store.cpp     settings, saved WiFi, SD, event log
  ui.cpp        drawing helpers, icons, input
include/app.h   shared declarations
tools/gen_ir_db.py  regenerates src/ir_db.h from a Flipper-IRDB checkout
tools/map_tiles.py  downloads an offline map area to the SD card
```
