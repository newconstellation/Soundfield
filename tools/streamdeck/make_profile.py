#!/usr/bin/env python3
"""Builds SF2.streamDeckProfile, a Stream Deck + profile that plays SF2's standalone app.

Every key and dial uses Stream Deck's built-in Hotkey action (no third-party plug-ins) to send
the Control menu's shortcuts (plugin/Source/standalone/ControlCommands.cpp). See docs/STREAMDECK.md.

    python3 tools/streamdeck/make_profile.py [output.streamDeckProfile]

Needs Pillow for the key and touch-strip images.

The profile format (Stream Deck 7, profile version 3.0) is not published by Elgato; it is a zip of
<profile>.sdProfile/manifest.json plus one folder per page, as the Stream Deck app exports it.
"""

from __future__ import annotations

import io
import json
import re
import sys
import uuid
import zipfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

# ---------------------------------------------------------------------------------------------
# Keys. NativeCode is the macOS virtual key code (kVK_ANSI_*), VKeyCode the Windows virtual key,
# QTKeyCode the Qt key. KeyModifiers: Shift 1, Control 2, Option/Alt 4, Command 8.

MAC_KEYCODES = {
    "a": 0, "s": 1, "d": 2, "f": 3, "h": 4, "g": 5, "z": 6, "x": 7, "c": 8, "v": 9, "b": 11,
    "q": 12, "w": 13, "e": 14, "r": 15, "y": 16, "t": 17, "1": 18, "2": 19, "3": 20, "4": 21,
    "6": 22, "5": 23, "7": 26, "8": 28, "o": 31, "u": 32, "i": 34, "p": 35, "l": 37, "j": 38, "k": 40, "n": 45, "m": 46,
    "9": 25, "0": 29,
}

SHIFT, CTRL, OPT, CMD = 1, 2, 4, 8
CTRL_OPT = CTRL | OPT
CTRL_OPT_CMD = CTRL | OPT | CMD

QT_KEY_UNKNOWN = 33554431  # Qt::Key_unknown: an empty hotkey slot


def hotkey(key: str, mods: int) -> dict:
    code = ord(key.upper())
    return {
        "KeyCmd": bool(mods & CMD),
        "KeyCtrl": bool(mods & CTRL),
        "KeyModifiers": mods,
        "KeyOption": bool(mods & OPT),
        "KeyShift": bool(mods & SHIFT),
        "NativeCode": MAC_KEYCODES[key],
        "QTKeyCode": code,
        "VKeyCode": code,
    }


def no_hotkey() -> dict:
    return {
        "KeyCmd": False, "KeyCtrl": False, "KeyModifiers": 0, "KeyOption": False, "KeyShift": False,
        "NativeCode": -1, "QTKeyCode": QT_KEY_UNKNOWN, "VKeyCode": -1,
    }


# ---------------------------------------------------------------------------------------------
# Layout. Keys are "column,row" on the 4 x 2 keypad; dials are "column,0".

KEYS = "keys"
DIALS = "dials"

PAGES = [
    {
        "name": "SF2",
        KEYS: [
            ("Mounting", "Upright",   ("1", CTRL_OPT)),
            ("Mounting", "Inverted",  ("2", CTRL_OPT)),
            ("Mounting", "End-fire",  ("3", CTRL_OPT)),
            ("Mode",     "Live / Studio", ("6", CTRL_OPT)),
            ("Compare",  "Switch A/B",    ("m", CTRL_OPT)),
            ("Record",   "Start / stop",  ("r", CTRL_OPT_CMD)),
            ("Output",   "Limiter",       ("7", CTRL_OPT)),
            ("Page",     "More", "next"),
        ],
        # (name, turn hint, press hint, counter-clockwise, clockwise, press)
        DIALS: [
            ("Rotate",       "yaw",            "Press: 0",          ("q", CTRL_OPT), ("w", CTRL_OPT), ("e", CTRL_OPT)),
            ("Tilt",         "pitch",          "Press: 0",          ("a", CTRL_OPT), ("s", CTRL_OPT), ("d", CTRL_OPT)),
            ("Polar pattern", "omni / fig-8",  "Press: next named", ("r", CTRL_OPT), ("t", CTRL_OPT), ("y", CTRL_OPT)),
            ("Stereo angle", "narrow / wide",  "Press: 90°",   ("f", CTRL_OPT), ("g", CTRL_OPT), ("h", CTRL_OPT)),
        ],
    },
    {
        "name": "SF2 More",
        KEYS: [
            ("Pattern", "Omni",          ("1", CTRL_OPT_CMD)),
            ("Pattern", "Wide cardioid", ("2", CTRL_OPT_CMD)),
            ("Pattern", "Cardioid",      ("3", CTRL_OPT_CMD)),
            ("Pattern", "Super-cardioid", ("4", CTRL_OPT_CMD)),
            ("Pattern", "Hyper-cardioid", ("5", CTRL_OPT_CMD)),
            ("Pattern", "Figure-8",      ("6", CTRL_OPT_CMD)),
            ("Input",   "Mute",          ("m", CMD | SHIFT)),
            ("Page",    "A/B", "next"),
        ],
        DIALS: [
            ("Tumble",          "roll",          "Press: 0",           ("z", CTRL_OPT), ("x", CTRL_OPT), ("c", CTRL_OPT)),
            ("Output gain",     "0.5 dB steps",  "Press: 0 dB",        ("v", CTRL_OPT), ("b", CTRL_OPT), ("n", CTRL_OPT)),
            ("HPF",             "5 Hz steps",    "Press: off",         ("u", CTRL_OPT), ("i", CTRL_OPT), ("o", CTRL_OPT)),
            ("Limiter ceiling", "0.5 dB steps",  "Press: limiter on/off", ("l", CTRL_OPT), ("p", CTRL_OPT), ("7", CTRL_OPT)),
        ],
    },
    {
        "name": "SF2 A/B",
        KEYS: [
            ("Input",   "Next format",   ("4", CTRL_OPT)),
            ("Compare", "A",             ("a", CTRL_OPT_CMD)),
            ("Compare", "B",             ("b", CTRL_OPT_CMD)),
            ("Play",    "Play / pause take", ("p", CTRL_OPT_CMD)),
            ("Preset",  "Previous",      ("9", CTRL_OPT)),
            ("Preset",  "Next",          ("0", CTRL_OPT)),
            ("Output",  "Next format",   ("5", CTRL_OPT)),
            ("Page",    "Back", "previous"),
        ],
        DIALS: [
            ("Presets",       "prev / next",    "Press: switch A/B", ("9", CTRL_OPT), ("0", CTRL_OPT), ("m", CTRL_OPT)),
            ("Output gain",   "0.5 dB steps",   "Press: 0 dB",       ("v", CTRL_OPT), ("b", CTRL_OPT), ("n", CTRL_OPT)),
            ("Polar pattern", "omni / fig-8",   "Press: next named", ("r", CTRL_OPT), ("t", CTRL_OPT), ("y", CTRL_OPT)),
            ("Stereo angle",  "narrow / wide",  "Press: 90°",        ("f", CTRL_OPT), ("g", CTRL_OPT), ("h", CTRL_OPT)),
        ],
    },
]

# ---------------------------------------------------------------------------------------------
# Images, in SF2's own colours (plugin/Source/Look.h).

PANEL = (22, 26, 32)
RAISED = (30, 35, 43)
LINE = (43, 49, 59)
TEXT = (231, 234, 239)
DIM = (152, 161, 174)
ACCENT = (242, 165, 65)

GROUP_COLOURS = {
    "Mounting": (79, 178, 134), "Mode": ACCENT, "Input": (110, 160, 230), "Output": (232, 197, 71),
    "Pattern": ACCENT, "Page": DIM, "Compare": (79, 178, 134), "Preset": (110, 160, 230),
    "Record": (239, 90, 76), "Play": (79, 193, 201),
}

FONT_DIRS = [Path("/usr/share/fonts/opentype/inter"), Path("/Library/Fonts"), Path.home() / "Library/Fonts"]


def font(size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    names = ["Inter-SemiBold.otf", "Inter-Bold.otf"] if bold else ["Inter-Regular.otf", "Inter-Medium.otf"]
    for d in FONT_DIRS:
        for n in names:
            if (d / n).exists():
                return ImageFont.truetype(str(d / n), size)
    for fallback in ["/System/Library/Fonts/Helvetica.ttc", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"]:
        if Path(fallback).exists():
            return ImageFont.truetype(fallback, size)
    return ImageFont.load_default()


def fit_lines(draw: ImageDraw.ImageDraw, text: str, width: int, start: int) -> tuple[list[str], ImageFont.FreeTypeFont]:
    for size in range(start, 23, -2):   # one line if it fits at a good size
        f = font(size, bold=True)
        if draw.textlength(text, font=f) <= width:
            return [text], f
    for size in range(start, 14, -2):
        f = font(size, bold=True)
        # Break at spaces, and after hyphens ("Super-" / "cardioid").
        words, lines, line = re.findall(r"[^\s-]+-?", text), [], ""
        for w in words:
            trial = line + w if (not line or line.endswith("-")) else line + " " + w
            if draw.textlength(trial, font=f) <= width:
                line = trial
            else:
                lines.append(line)
                line = w
        lines.append(line)
        lines = [l for l in lines if l]
        if len(lines) <= 2 and all(draw.textlength(l, font=f) <= width for l in lines):
            return lines, f
    return [text], font(14, bold=True)


def png(img: Image.Image) -> bytes:
    out = io.BytesIO()
    img.save(out, format="PNG")
    return out.getvalue()


def key_image(group: str, label: str) -> bytes:
    s = 144
    img = Image.new("RGB", (s, s), PANEL)
    d = ImageDraw.Draw(img)
    colour = GROUP_COLOURS.get(group, ACCENT)
    d.rounded_rectangle([6, 6, s - 7, s - 7], radius=18, fill=RAISED, outline=LINE, width=2)
    d.rectangle([22, 24, s - 23, 27], fill=colour)
    d.text((s / 2, 44), group.upper(), font=font(15), fill=DIM, anchor="mm")
    lines, f = fit_lines(d, label, s - 24, 30)
    y = 92 if len(lines) == 1 else 80
    for l in lines:
        d.text((s / 2, y), l, font=f, fill=TEXT, anchor="mm")
        y += f.size + 4
    return png(img)


def dial_strip(name: str, turn: str, press: str) -> bytes:
    w, h = 200, 100
    img = Image.new("RGB", (w, h), PANEL)
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, w - 1, 3], fill=ACCENT)
    lines, f = fit_lines(d, name, w - 20, 26)
    d.text((w / 2, 30), lines[0] if len(lines) == 1 else name, font=f if len(lines) == 1 else font(20, True), fill=TEXT, anchor="mm")
    d.text((w / 2, 58), turn, font=font(16), fill=DIM, anchor="mm")
    d.text((w / 2, 82), press, font=font(15), fill=ACCENT, anchor="mm")
    return png(img)


def dial_icon(name: str) -> bytes:
    s = 144
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse([22, 22, s - 23, s - 23], outline=ACCENT, width=8)
    d.line([s / 2, s / 2, s / 2, 30], fill=TEXT, width=8)
    return png(img)


# ---------------------------------------------------------------------------------------------
# Manifests.

def state(image: str | None = None, title: str = "", show_title: bool = False) -> dict:
    st = {
        "FontFamily": "", "FontSize": 12, "FontStyle": "", "FontUnderline": False,
        "OutlineThickness": 2, "ShowTitle": show_title, "Title": title,
        "TitleAlignment": "bottom", "TitleColor": "#ffffff",
    }
    if image:
        st["Image"] = image
    return st


def hotkey_action(name: str, hotkeys: list[dict], image: str | None) -> dict:
    return {
        "ActionID": str(uuid.uuid4()),
        "LinkedTitle": False,
        "Name": name,
        "Plugin": {"Name": "Hotkey", "UUID": "com.elgato.streamdeck.system.hotkey", "Version": "1.0"},
        "Settings": {"Coalesce": True, "Hotkeys": hotkeys},
        "State": 0,
        "States": [state(image)],
        "UUID": "com.elgato.streamdeck.system.hotkey",
    }


def page_action(direction: str, image: str) -> dict:
    return {
        "ActionID": str(uuid.uuid4()),
        "LinkedTitle": False,
        "Name": "Next Page" if direction == "next" else "Previous Page",
        "Plugin": {"Name": "Pages", "UUID": "com.elgato.streamdeck.page", "Version": "1.0"},
        "Settings": {},
        "State": 0,
        "States": [state(image)],
        "UUID": f"com.elgato.streamdeck.page.{direction}",
    }


def build(out_path: Path) -> None:
    profile_id = str(uuid.uuid4()).upper()
    root = f"{profile_id}.sdProfile"
    page_ids = [str(uuid.uuid4()) for _ in PAGES]
    files: dict[str, bytes] = {}

    for page, page_id in zip(PAGES, page_ids):
        folder = f"{root}/Profiles/{page_id.upper()}"
        keypad, encoders = {}, {}

        for i, (group, label, what) in enumerate(page[KEYS]):
            pos = f"{i % 4},{i // 4}"
            image = f"Images/key{i}.png"
            files[f"{folder}/{image}"] = key_image(group, label)
            if isinstance(what, str):
                keypad[pos] = page_action(what, image)
            else:
                keypad[pos] = hotkey_action(f"{group}: {label}", [hotkey(*what), no_hotkey(), no_hotkey(), no_hotkey()], image)

        for i, (name, turn, press, ccw, cw, push) in enumerate(page[DIALS]):
            icon, strip = f"Images/dial{i}.png", f"Images/strip{i}.png"
            files[f"{folder}/{icon}"] = dial_icon(name)
            files[f"{folder}/{strip}"] = dial_strip(name, turn, press)
            # Dial Hotkey slots: Rotate Counterclockwise, Rotate Clockwise, Press, (touch strip, unused).
            # Confirmed on J Rock's Stream Deck + (11 Dec 2026): with [press, cw, ccw] turning left
            # reset and pressing stepped down, so slots 0 and 2 are counterclockwise and press.
            action = hotkey_action(name, [hotkey(*ccw), hotkey(*cw), hotkey(*push), no_hotkey()], None)
            action["Encoder"] = {"Icon": icon, "background": strip}
            encoders[f"{i},0"] = action

        manifest = {
            "Controllers": [
                {"Actions": keypad, "Type": "Keypad"},
                {"Actions": encoders, "Type": "Encoder"},
            ],
            "Icon": "",
            "Name": page["name"],
        }
        files[f"{folder}/manifest.json"] = json.dumps(manifest, indent=2).encode()

    files[f"{root}/manifest.json"] = json.dumps({
        "Device": {"Model": "20GBD9901", "UUID": ""},
        "Name": "SF2",
        "Pages": {"Current": page_ids[0], "Default": page_ids[0], "Pages": page_ids},
        "Version": "3.0",
    }, indent=2).encode()

    with zipfile.ZipFile(out_path, "w", zipfile.ZIP_DEFLATED) as z:
        for name in sorted(files):
            z.writestr(name, files[name])


def contact_sheet(out_path: Path) -> None:
    """A picture of every page, for the docs."""
    pad, k, sw = 24, 144, 200
    width = pad * 2 + 4 * k + 3 * pad
    height = (pad + 2 * k + pad + 100 + pad) * len(PAGES) + pad
    sheet = Image.new("RGB", (width, height), (15, 18, 22))
    d = ImageDraw.Draw(sheet)
    y = pad
    for page in PAGES:
        d.text((pad, y), page["name"], font=font(18, True), fill=TEXT)
        y += 28
        for i, (group, label, _) in enumerate(page[KEYS]):
            img = Image.open(io.BytesIO(key_image(group, label)))
            sheet.paste(img, (pad + (i % 4) * (k + pad), y + (i // 4) * (k + 8)))
        y += 2 * k + 8 + pad
        for i, (name, turn, press, *_rest) in enumerate(page[DIALS]):
            img = Image.open(io.BytesIO(dial_strip(name, turn, press)))
            x = pad + i * (k + pad) + (k - sw) // 2
            sheet.paste(img.resize((k + pad - 8, int(100 * (k + pad - 8) / sw))), (pad + i * (k + pad) - pad // 2 + 4, y))
        y += 100 + pad
    sheet.save(out_path)


if __name__ == "__main__":
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("SF2.streamDeckProfile")
    build(out)
    contact_sheet(out.with_name("SF2-streamdeck-layout.png"))
    print(f"Wrote {out} and {out.with_name('SF2-streamdeck-layout.png')}")
