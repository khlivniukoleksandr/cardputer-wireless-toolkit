# Cardputer Wireless Toolkit

[![Build firmware](https://github.com/khlivniukoleksandr/cardputer-wireless-toolkit/actions/workflows/build.yml/badge.svg)](https://github.com/khlivniukoleksandr/cardputer-wireless-toolkit/actions/workflows/build.yml)

**Device Analyzer** — a pocket WiFi / Bluetooth / IR toolkit for the **M5Stack Cardputer ADV** (ESP32-S3).
Find devices on your network, walk to them by signal strength, spot suspicious behaviour, watch the air for attacks and control your TV — all from the Cardputer screen.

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
| `1`–`5` | jump to a menu section |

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

Logs rotate at 4 MB.

## Limitations

- WiFi and Bluetooth share one radio and not enough RAM for both: WiFi pauses while a Bluetooth screen is open and reconnects afterwards.
- The ESP32-S3 cannot decode WiFi 6 (802.11ax) data frames, so traffic of such clients is only partly visible.
- Payloads of other devices are WPA-encrypted; analysis uses frame metadata and broadcasts.
- Without a compass the direction finder drifts ~10° per turn — do a fresh sweep every few metres.
- Only 2.4 GHz networks.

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
  probe.cpp     port scan and HTTP banner
  store.cpp     settings, saved WiFi, SD, event log
  ui.cpp        drawing helpers, icons, input
include/app.h   shared declarations
tools/gen_ir_db.py  regenerates src/ir_db.h from a Flipper-IRDB checkout
```
