# Cardputer Wireless Toolkit

[![Build firmware](https://github.com/khlivniukoleksandr/cardputer-wireless-toolkit/actions/workflows/build.yml/badge.svg)](https://github.com/khlivniukoleksandr/cardputer-wireless-toolkit/actions/workflows/build.yml)
![Platform](https://img.shields.io/badge/board-Cardputer%20ADV-orange)
![MCU](https://img.shields.io/badge/MCU-ESP32--S3-blue)
![PlatformIO](https://img.shields.io/badge/built%20with-PlatformIO-f5822a)

**Device Analyzer** is a firmware for the M5Stack Cardputer ADV that turns it into a pocket tool for everything wireless: WiFi, Bluetooth LE, infrared, LoRa and GPS.

It shows who is on your network, helps you walk up to a device by its signal, warns about attacks and trackers, works as a TV remote, draws your position on a map and talks to Meshtastic nodes.

> Detection and diagnostics only. There is no deauth, beacon spam or fake portals here.
> Use it on networks and devices that are yours or that you are allowed to test.

## Contents

- [Features](#features)
- [Hardware](#hardware)
- [Install](#install)
- [Controls](#controls)
- [Sections in detail](#sections-in-detail)
- [Offline map](#offline-map)
- [SD card](#sd-card)
- [Limitations](#limitations)
- [Development](#development)
- [Credits](#credits)

## Features

| Section | What it does |
|---|---|
| **WiFi** | scan and connect, device list, signal tracker, direction finder, air monitor with pcap, camera finder, network diagnostics |
| **Alerts** | suspicious devices with the reason, deep monitor of one device, live traffic, event log |
| **Bluetooth** | BLE scanner, tracker, direction finder, AirTag and BLE spam alarm, thermometers |
| **Infrared** | 366 TV remotes from 108 brands, "find my TV", universal remote, Flipper `.ir` files, code scanner |
| **Radio** | GPS with a map, WiGLE wardriving, Meshtastic chat, sub-GHz spectrum, ESP-NOW chat |
| **Sensors** | sound level and spectrum, ultrasonic beacon detector, level, vibration meter, motion guard, Grove sensors |

## Hardware

| Part | Needed for |
|---|---|
| M5Stack Cardputer ADV | everything |
| microSD card, FAT32 or exFAT | logs, pcap, `.ir` files, map (optional, but worth having) |
| M5Stack Cap LoRa868 (SX1262 + ATGM336H) | GPS, wardriving, LoRa chat, sub-GHz |
| Grove sensor: SHT3x/SHT4x, BMP280/BME280, QMP6988, SCD40/41 or BH1750 | Environment screen |

The WiFi, Bluetooth, IR, sound and motion screens need nothing extra.

## Install

### With M5Launcher (recommended)

1. Download `DeviceAnalyzer_v*.bin` from [Releases](../../releases) or from [`release/`](release).
2. Copy it to the SD card.
3. Open the file in [M5Launcher](https://github.com/bmorcelli/Launcher) and install it.

To go back to the Launcher, choose *System > Launcher* or hold **Enter** while powering on.

### From source

```bash
git clone https://github.com/khlivniukoleksandr/cardputer-wireless-toolkit.git
cd cardputer-wireless-toolkit
pio run
```

The firmware is written to `.pio/build/cardputer-adv/firmware.bin`. Copy it to the SD card and install it from the Launcher.

`pio run -t upload` flashes it directly over USB, but this overwrites the Launcher if you have it installed.

## Controls

| Key | Action |
|---|---|
| `;` `.` `,` `/` | up / down / left / right |
| `Enter` | open, select |
| `` ` `` | back |
| `Tab` | next page or mode |
| `1` to `7` | jump to a menu section |

The bottom line always shows the keys of the current screen. The same keys also work over USB serial at 115200.

## Sections in detail

### WiFi

- **Networks**: scan, connect, remember passwords. The last network is joined on boot.
- **Devices**: everyone on your network with IP, MAC, vendor and name. Names come from DHCP, mDNS, SSDP/UPnP and NetBIOS. A blinking red dot means recent suspicious activity.
- **Tracker**: works like a Geiger counter. Beeps faster as you get closer and shows RSSI, estimated distance and the trend.
- **Direction**: turn around once and an arrow points to the device. Your body blocks the signal from behind, the gyro remembers the angle.
- **Air monitor**: channel load and the best channel, deauth floods, beacon spam, Evil Twin networks, `.pcap` capture to SD.
- **Camera finder**: lists devices that upload all the time, which is how hidden WiFi cameras behave.
- **Diagnostics**: ping to the router and the internet, jitter, loss, DNS speed.

### Alerts

- **Suspects**: who was flagged and why. Detects ARP scans, ARP spoofing, rogue DHCP servers, IP conflicts, traffic floods, IoT devices that upload nonstop, DHCP loops and stuck WiFi links.
- **Deep monitor**: watches one device. Traffic per second, packet sizes, retries, what it broadcasts, which IPs it looks for, regular "phone home" bursts and open ports, with a verdict at the end. Can save its frames to `.pcap`.
- **Guard**: top talkers of the network, live.
- **Event log**: all events, also saved to SD.

### Bluetooth

- **Scanner**: all BLE devices around, with filters for trackers, named devices and sensors.
- **Tracker** and **Direction**: the same as for WiFi, but for a BLE device.
- **BLE Guard**: warns when an AirTag, SmartTag, Tile or Google Find My tag keeps following you, and when someone spams BLE pop-ups.
- **Sensors**: Xiaomi thermometers with pvvx, ATC or BTHome firmware.

### Infrared

- **TV Remote**: power, volume, channels, arrows, digits. `Tab` opens extra keys, `B` picks the brand, `N` switches to the next remote of the same brand.
- **Find my TV**: sends POWER codes one by one. Press `Enter` when the TV reacts and that remote is selected.
- **Universal**: sends every known code for POWER, MUTE, VOL, CH or INPUT.
- **SD .ir files**: opens Flipper and Bruce remotes from `/DeviceAnalyzer/ir/`, `/infrared/`, `/IR/` or `/BruceIR/`. `Tab` sends all signals with the same name.
- **Code / Scan**: send any code, or go through all commands of an address.

Supported protocols: NEC, NECext, NEC42, Samsung32, SIRC 12/15/20, RC5, RC5X, RC6, Kaseikyo, RCA, Pioneer and raw. Addresses and commands are written the same way as on Flipper Zero.

The Flipper universal library (`tv.ir`, `audio.ir`, `projector.ir`, `ac.ir`) goes to `/DeviceAnalyzer/ir/universal/`.

### Radio

- **GPS**: coordinates, altitude, speed, satellites. `L` records a track. The clock is set from GPS when there is no internet.
- **Map**: press `Tab` on the GPS screen. Shows your position, heading, accuracy, recent trail and LoRa nodes. `+` `-` zoom, arrows move the map, `F` follows you again.
- **Wardriving**: logs WiFi networks with coordinates in WiGLE CSV, ready for wigle.net or QGIS.
- **LoRa chat**: text chat compatible with Meshtastic (EU_868, default `LongFast` channel). Shows nodes with RSSI, SNR, hops and distance. `N` announces the Cardputer, `P` sends your position.
- **Sub-GHz**: spectrum and waterfall for 863-870 MHz, `B` switches to 433 MHz. Every burst is logged with its frequency.
- **ESP-NOW chat**: talk to other Cardputers with this firmware without a router. Motion guard alarms arrive here too.

### Sensors

- **Sound**: level in dB, spectrum with a waterfall and a detector of ultrasonic beacons (17-23.5 kHz) used by some ads and apps. `R` learns the background again.
- **Motion**: bubble level, vibration meter with the main frequency, and motion guard. Leave the Cardputer on a bag or a door, and any movement starts a siren until you enter the PIN.
- **Environment**: finds Grove sensors by itself, shows values with a graph and logs them every minute.

### System

- **Settings**: sound, brightness, ping rate, distance calibration, screen flip, SD card, known devices, saved networks.
- **Launcher**: exit to M5Launcher.

## Offline map

With WiFi the map downloads tiles by itself and keeps them on the SD card, so places you have already seen work offline.

To prepare a whole area in advance, put the SD card into a computer and run:

```bash
python3 tools/map_tiles.py --sd /media/$USER/SDCARD --lat 50.45 --lon 30.52 --radius 3 --zoom 12-16
```

The script needs only Python 3. Run it with `--help` to see the other options.

## SD card

Everything is stored in `/DeviceAnalyzer/`. Logs are rotated at 4 MB.

<details>
<summary>List of files</summary>

| File | Content |
|---|---|
| `events.csv` | all events with date and time |
| `alerts.csv` | warnings and alerts only |
| `suspects.csv` | flagged devices: MAC, IP, reason, details |
| `presence.csv` | devices joining and leaving the network |
| `focus.csv` | deep monitor verdicts |
| `devices_now.csv` | snapshot of all devices, every 5 min |
| `sessions.csv` | boots and time sync |
| `lora_chat.csv`, `lora_nodes.csv` | Meshtastic messages and nodes |
| `subghz.csv` | sub-GHz bursts |
| `espnow_chat.csv` | ESP-NOW messages |
| `ultrasound.csv` | ultrasonic beacons |
| `motion.csv` | motion guard alarms |
| `env.csv` | Grove sensor values |
| `exports/` | device lists, `wigle_*.csv`, `track_*.csv` |
| `pcap/` | packet captures |
| `ir/` | your `.ir` files |
| `map/Z/X/Y.565` | map tiles, 128 KB each |

</details>

## Limitations

- 2.4 GHz only, the ESP32-S3 has no 5 GHz radio.
- WiFi is paused while a Bluetooth screen is open, there is not enough RAM for both.
- WiFi 6 data frames can't be decoded, so traffic of such clients is only partly visible.
- Traffic of other devices is encrypted. The analysis is based on frame sizes, timing and broadcasts.
- There is no compass. The direction finder drifts by about 10 degrees per turn, so repeat the sweep every few metres.
- LoRa chat works only with the default public Meshtastic channel.
- ESP-NOW units must be on the same WiFi channel, and the messages are not encrypted.
- The microphone gets weak above 20 kHz.
- HTTPS does not fit into the Launcher partition, so map tiles are loaded from OpenTopoMap over HTTP.

## Development

The project uses PlatformIO with the Arduino core. Library versions are pinned in `platformio.ini`.

```
src/
  main.cpp        setup, main loop, screen table
  scr_main.cpp    menu, WiFi list, log, settings
  scr_net.cpp     devices, tracker, guard, camera finder, diagnostics
  netcore.cpp     sniffer, device table, names, guard rules
  focus.cpp       suspects and deep monitor
  probe.cpp       port scan, HTTP banner
  air.cpp         air monitor, pcap
  df.cpp          direction finder
  ble.cpp         BLE scanner, guard, thermometers
  ir.cpp          IR transmitter and protocols
  ir_remote.cpp   TV remote, find my TV, code scanner
  ir_files.cpp    .ir files, universal remote
  ir_db.h         TV remote database (generated)
  gps.cpp         NMEA, GPS screen, tracks
  map.cpp         map tiles
  wardrive.cpp    WiGLE logging
  lora.cpp        Meshtastic chat
  subghz.cpp      sub-GHz scanner
  espnow.cpp      ESP-NOW chat
  audio.cpp       sound meter, spectrum, ultrasound
  motion.cpp      level, vibration, motion guard
  env.cpp         Grove sensors
  store.cpp       settings, SD card, event log
  ui.cpp          drawing and input
  icons.cpp       menu icons
include/          shared headers
tools/
  gen_ir_db.py    builds src/ir_db.h from Flipper-IRDB
  map_tiles.py    downloads an offline map
```

To add a screen, add it to `enum Screen` in `include/screens.h`, to the table in `src/main.cpp` and to the menu in `src/scr_main.cpp`.

The app has to stay under 2,031,616 bytes to fit into the Launcher partition. Add `-DHW_DIAG` to `build_flags` to get extra diagnostics over serial.

GitHub Actions builds every code push to `main` and updates the `latest` pre-release. A `v*` tag creates a normal release.

Bug reports and ideas are welcome in [Issues](../../issues).

## Credits

- [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB) for the IR codes (CC0)
- [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors and [OpenTopoMap](https://opentopomap.org) for the map (CC-BY-SA)
- [M5Unified](https://github.com/m5stack/M5Unified), [M5GFX](https://github.com/m5stack/M5GFX), [RadioLib](https://github.com/jgromes/RadioLib) and [SdFat](https://github.com/greiman/SdFat)
- [M5Launcher](https://github.com/bmorcelli/Launcher) by bmorcelli
