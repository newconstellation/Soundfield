# Controlling SF2 from a Stream Deck +

SF2's standalone app has a **Control** menu whose commands all have keyboard shortcuts. A Stream Deck +
plays them with its built-in **Hotkey** action, so no third-party Stream Deck plug-ins are needed.

![Stream Deck + layout](streamdeck-layout.png)

## Setting it up

1. Double-click `SF2.streamDeckProfile` (or Stream Deck app > Preferences > Profiles > Import).
2. Optional: in the profile list, set the **SF2** profile to switch automatically when SF2 is the front app
   (profile drop-down > Edit... > "Switch to this profile when SF2 is active" / pick the SF2 app).
3. Keep SF2 the front app while you use the deck: Stream Deck sends keystrokes to whichever app is in front.

Turn a dial for small steps; spin it quickly and the step grows five-fold, so the whole range is a turn
or two away. Press a dial for its reset (shown on the touch strip).

## Standalone app vs. a DAW

The shortcuts work in the **standalone app**. In a DAW the host owns the keyboard and most hosts keep
these keystrokes for themselves, so the profile does not control the VST3 or AU. In a DAW, map the
Stream Deck to SF2's parameters through the host instead: every SF2 control is an automatable
parameter, so a MIDI plug-in for Stream Deck sending CCs to the host's MIDI learn (Logic Smart Controls,
Ableton MIDI Map, Reaper Learn, ...) works with the plug-in.

## Shortcuts

⌃ Control, ⌥ Option, ⌘ Command, ⇧ Shift.

| Control | Down / left | Up / right | Press (reset) |
| --- | --- | --- | --- |
| Rotate (yaw), 1° | ⌃⌥Q | ⌃⌥W | ⌃⌥E: 0° |
| Tilt (pitch), 1° | ⌃⌥A | ⌃⌥S | ⌃⌥D: 0° |
| Tumble (roll), 1° | ⌃⌥Z | ⌃⌥X | ⌃⌥C: 0° |
| Polar pattern, 0.01 | ⌃⌥R (towards omni) | ⌃⌥T (towards figure-8) | ⌃⌥Y: next named pattern |
| Stereo angle, 1° | ⌃⌥F | ⌃⌥G | ⌃⌥H: 90° |
| Output gain, 0.5 dB | ⌃⌥V | ⌃⌥B | ⌃⌥N: 0 dB |
| HPF, 5 Hz | ⌃⌥U | ⌃⌥I | ⌃⌥O: off |
| Limiter ceiling, 0.5 dB | ⌃⌥L | ⌃⌥P | |
| Stereo output type | ⌃⌥J | ⌃⌥K | |

| Command | Shortcut |
| --- | --- |
| Mounting: Upright / Inverted / End-fire | ⌃⌥1 / ⌃⌥2 / ⌃⌥3 |
| Next input format | ⌃⌥4 |
| Next output format (only those the device has outputs for) | ⌃⌥5 |
| Live / Studio mode | ⌃⌥6 |
| Output limiter on/off | ⌃⌥7 |
| Next microphone (A-format) | ⌃⌥8 |
| Polar pattern: Omni, Wide cardioid, Cardioid, Supercardioid, Hypercardioid, Figure-8 | ⌃⌥⌘1 to ⌃⌥⌘6 |
| Mute input | ⌘⇧M |
| A/B: switch | ⌃⌥M |
| A/B: recall A / recall B | ⌃⌥⌘A / ⌃⌥⌘B |
| A/B: copy the lit slot to the other | ⌃⌥⌘C |
| Previous / next preset | ⌃⌥9 / ⌃⌥0 |
| Save preset | ⌘S |
| Start / stop recording (Recorder) | ⌃⌥⌘R |
| Play / pause the take in the Player (the newest take if none is open) | ⌃⌥⌘P |

The main page has a **Switch A/B** key (second row, first key), so comparing is one press away, and a
**Record** key next to it that starts and stops a take in the Recorder (Next output format moved to the
third page to make room, in place of Save preset, which stays on ⌘S).
The third page, **SF2 A/B**, has the other compare and preset keys (and Next input format, which
moved there to make room); its first dial steps through presets
and its press switches A/B, and the other dials repeat gain, polar pattern and stereo angle for
level-matching and tweaking while you compare. Its **Play / pause take** key plays takes in the
Player (it took the place of Copy to other slot, which stays on ⌃⌥⌘C).

The limiter commands stay greyed out until the output limiter is in the build.

## Rebuilding the profile

`tools/streamdeck/make_profile.py` writes `SF2.streamDeckProfile` and the layout picture above (needs
Pillow). The shortcuts live in `plugin/Source/standalone/ControlCommands.cpp`; change both together.

Elgato does not publish the profile file format. The script writes what Stream Deck 7 exports (profile
version 3.0, Stream Deck + model `20GBD9901`). If a key or dial imports with the wrong keystroke, set
that one Hotkey by hand in the Stream Deck app and re-export.
