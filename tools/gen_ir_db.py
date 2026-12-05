#!/usr/bin/env python3
"""Generate src/ir_db.h from Flipper-IRDB (CC0) .ir files.

usage: tools/gen_ir_db.py <Flipper-IRDB checkout> [src/ir_db.h]
Only TV remotes are embedded. Every remote becomes a "code set"
(brand + one code per key); duplicate sets are merged.
"""
import os, re, sys, collections

KEYS = ["POWER", "VOL+", "VOL-", "MUTE", "CH+", "CH-", "INPUT", "UP", "DOWN", "LEFT", "RIGHT", "OK", "MENU",
        "HOME", "BACK", "EXIT", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "INFO", "GUIDE", "PLAY",
        "PAUSE", "STOP", "REW", "FF", "NETFLIX", "YOUTUBE", "SETTINGS", "RED", "GREEN", "YELLOW", "BLUE",
        "SLEEP", "SUBS"]
ALIAS = {
    "POWER": ["power", "pwr", "power_on_off", "on_off", "power_toggle"],
    "VOL+": ["vol_up", "volume_up", "vol+", "volup"], "VOL-": ["vol_dn", "vol_down", "volume_down", "vol-", "voldown"],
    "MUTE": ["mute"], "CH+": ["ch_next", "ch_up", "channel_up", "ch+", "chup"],
    "CH-": ["ch_prev", "ch_down", "channel_down", "ch-", "chdown", "ch_dn"],
    "INPUT": ["source", "input", "src", "tv_av", "av", "hdmi", "inputs"],
    "UP": ["up"], "DOWN": ["down"], "LEFT": ["left"], "RIGHT": ["right"],
    "OK": ["ok", "enter", "select", "center"], "MENU": ["menu", "settings_menu"], "HOME": ["home", "smart_hub", "smart"],
    "BACK": ["back", "return", "ret"], "EXIT": ["exit"],
    **{d: [d, "num_" + d, "key_" + d, "digit_" + d, "number_" + d] for d in "0123456789"},
    "INFO": ["info", "display"], "GUIDE": ["guide", "epg"], "PLAY": ["play", "play_pause"], "PAUSE": ["pause"],
    "STOP": ["stop"], "REW": ["rewind", "rew", "fast_ba", "fast_back", "rw"], "FF": ["fast_forward", "fast_fo", "ff", "forward", "fwd"],
    "NETFLIX": ["netflix"], "YOUTUBE": ["youtube"], "SETTINGS": ["settings", "setup", "tools", "options", "option"],
    "RED": ["red"], "GREEN": ["green"], "YELLOW": ["yellow"], "BLUE": ["blue"], "SLEEP": ["sleep"],
    "SUBS": ["subtitle", "subtitles", "cc", "sub"],
}
NAME2KEY = {a: k for k, al in ALIAS.items() for a in al}
PROTOS = ["NEC", "NECext", "NEC42", "NEC42ext", "Samsung32", "SIRC", "SIRC15", "SIRC20", "RC5", "RC5X", "RC6",
          "Kaseikyo", "RCA", "Pioneer"]
RAW = 255
BRAND_FIX = {"ContinentalEdison": "Continental Edison", "Syntax-Brillian": "Syntax"}


def parse(path):
    sigs, cur = [], None
    for line in open(path, encoding="utf-8", errors="replace"):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        k, _, v = line.partition(":")
        k, v = k.strip().lower(), v.strip()
        if k == "name":
            cur = {"name": v}
            sigs.append(cur)
        elif cur is not None:
            cur[k] = v
    return sigs


def le(hexbytes):
    b = [int(x, 16) for x in hexbytes.split()]
    return sum(v << (8 * i) for i, v in enumerate(b))


def code_of(s):
    if s.get("type") == "parsed":
        p = s.get("protocol")
        if p not in PROTOS:
            return None
        return (PROTOS.index(p), le(s.get("address", "0")), le(s.get("command", "0")) & 0xFFFF)
    if s.get("type") == "raw":
        try:
            d = [min(65000, max(1, int(float(x)))) for x in s.get("data", "").split()]
            f = int(float(s.get("frequency", "38000")))
        except ValueError:
            return None
        if len(d) < 4 or len(d) > 400:
            return None
        return (RAW, round(f / 1000), tuple(d))
    return None


def main():
    root = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(__file__), "..", "src", "ir_db.h")
    sets = []
    for dp, _, fs in os.walk(os.path.join(root, "TVs")):
        for f in sorted(fs):
            if not f.endswith(".ir"):
                continue
            rel = os.path.relpath(os.path.join(dp, f), os.path.join(root, "TVs"))
            brand = rel.split(os.sep)[0]
            brand = BRAND_FIX.get(brand, brand)
            m = {}
            for s in parse(os.path.join(dp, f)):
                k = NAME2KEY.get(re.sub(r"[\s\-]+", "_", s["name"].strip().lower()))
                if not k or k in m:
                    continue
                c = code_of(s)
                if c:
                    m[k] = c
            if "POWER" in m:
                sets.append((brand, m))
    # дедуплікація однакових наборів
    seen, uniq = set(), []
    for b, m in sets:
        sig = (b, tuple(sorted(m.items())))
        if sig in seen:
            continue
        seen.add(sig)
        uniq.append((b, m))
    # бренди за популярністю, у бренді — повніші набори першими
    pop = collections.Counter(b for b, _ in uniq)
    uniq.sort(key=lambda x: (-pop[x[0]], x[0].lower(), -len(x[1])))
    codes, cidx, raw = [], {}, []

    def cid(c):
        if c not in cidx:
            cidx[c] = len(codes)
            codes.append(c)
        return cidx[c]

    rows = []
    for b, m in uniq:
        rows.append((b, [cid(m[k]) if k in m else 0xFFFF for k in KEYS]))
    # універсальний список POWER: унікальні, популярні першими
    cnt = collections.Counter(r[1][0] for r in rows)
    order, uni = [], set()
    for b, r in rows:
        if r[0] not in uni:
            uni.add(r[0])
            order.append(r[0])
    order.sort(key=lambda i: -cnt[i])
    brands = []
    for b, _ in rows:
        if b not in brands:
            brands.append(b)

    L = []
    L.append("// Згенеровано tools/gen_ir_db.py з Flipper-IRDB (CC0-1.0, github.com/Lucaslhm/Flipper-IRDB). Не редагувати.")
    L.append("#pragma once")
    L.append("#include <stdint.h>")
    L.append(f"#define IRDB_KEYS {len(KEYS)}")
    L.append("static const char *const IRDB_KEY_NAME[IRDB_KEYS] = {" + ", ".join(f'"{k}"' for k in KEYS) + "};")
    L.append("// proto: індекс у списку протоколів Flipper; 255 = raw (addr = зсув у IRDB_RAW, cmd = кількість тривалостей, khz)")
    L.append("// IRDB_RAW: байт v<255 -> v*10 мкс; 255 -> далі 2 байти (LE) *10 мкс")
    L.append("struct IrdbCode { uint8_t proto; uint8_t khz; uint16_t cmd; uint32_t addr; };")
    craw = []
    out_codes = []
    for c in codes:
        if c[0] == RAW:
            out_codes.append(f"{{255,{c[1]},{len(c[2])},{len(craw)}}}")
            for d in c[2]:
                q = min(65535, (d + 5) // 10)
                if q < 255:
                    craw.append(q)
                else:
                    craw.extend([255, q & 255, q >> 8])
        else:
            out_codes.append(f"{{{c[0]},0,0x{c[2]:X},0x{c[1]:X}}}")
    L.append(f"static const uint8_t IRDB_RAW[{max(1, len(craw))}] = {{")
    for i in range(0, len(craw), 32):
        L.append("  " + ",".join(map(str, craw[i:i + 32])) + ",")
    L.append("};")
    L.append(f"static const IrdbCode IRDB_CODES[{len(codes)}] = {{")
    for i in range(0, len(out_codes), 6):
        L.append("  " + ",".join(out_codes[i:i + 6]) + ",")
    L.append("};")
    L.append(f"static const char *const IRDB_BRANDS[{len(brands)}] = {{" + ", ".join(f'"{b}"' for b in brands) + "};")
    L.append("struct IrdbSet { uint8_t brand; uint16_t key[IRDB_KEYS]; };")
    L.append(f"static const IrdbSet IRDB_SETS[{len(rows)}] = {{")
    for b, r in rows:
        L.append(f"  {{{brands.index(b)},{{" + ",".join(str(x) for x in r) + "}},")
    L.append("};")
    L.append(f"static const uint16_t IRDB_POWER[{len(order)}] = {{" + ",".join(map(str, order)) + "};")
    L.append(f"#define IRDB_NSETS {len(rows)}")
    L.append(f"#define IRDB_NBRANDS {len(brands)}")
    L.append(f"#define IRDB_NPOWER {len(order)}")
    open(out, "w").write("\n".join(L) + "\n")
    nraw = sum(1 for c in codes if c[0] == RAW)
    print(f"sets={len(rows)} brands={len(brands)} codes={len(codes)} (raw {nraw}, {len(craw)} durations) "
          f"universal power={len(order)} -> {out}")


main()
