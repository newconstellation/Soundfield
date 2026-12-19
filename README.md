# SF2

An ambisonic plugin for tetrahedral (A-format) and B-format microphones: a free replacement for SoundField by RØDE.
See [docs/DESIGN.md](docs/DESIGN.md) for the research and design.

![SF2 window](docs/screenshot.png)

## Download

Ready-to-use macOS builds (VST3, AU, standalone app; Windows and Linux are paused for now) are on the
[Releases page](https://github.com/newconstellation/soundfield/releases). Unzip and follow `INSTALL.txt`. Builds are not code-signed yet.

## Status

v1.2: a redesigned window and a Live (low-latency) mode, on top of the v1.1 "quality" release.

Input
- A-format input for RØDE NT-SF1, SoundField SPS200, Sennheiser AMBEO VR, Core Sound TetraMic and Zoom H3-VR, or B-format in FuMa or AmbiX
- Capsule spacing correction (on by default): frequency-dependent A-to-B per mic model, designed by least squares against the ideal response, fading to diffuse-field gain above the array's aliasing frequency, capped at +6 dB. Adds 32 samples (0.7 ms) at 48 kHz. The capsule radii are estimates until we measure real units
- Per-capsule trim (±6 dB) and polarity, and a 4th-order high-pass filter, HPF (off, 10 to 200 Hz), against wind and handling noise
- Mic orientation (upright, inverted, end-fire) and scene rotate, tilt and tumble

Output
- Virtual mics from omni to figure-8 for mono, stereo and any surround or immersive host layout up to 16 channels (5.1, 7.1, 5.1.2, 7.1.4, ...), with LFE low-pass
- Stereo output types: coincident pair, spaced AB (5 to 100 cm), ORTF, NOS and DIN. Spaced pairs are parametric: per frequency bin the direction of arrival sets each mic's real time of arrival, so a source gets its true time difference. Adds 1024 samples (21 ms) at 48 kHz
- Binaural (headphones): a built-in spherical head model, or any measured HRTF set loaded from a SOFA file (diffuse-field equalised, any sample rate). Adds 48 samples (1 ms) at 48 kHz. Head tracking works by automating yaw, pitch and roll
- Shotgun mode on mono output (on/off, with a focus control). Adds 1024 samples at 48 kHz when on
- First-order B-format output in AmbiX or FuMa
- **Limiter** (optional, off by default): a linked true-peak limiter on every output channel, for every format including binaural and B-format. Ceiling -12 to 0 dBTP (default -1), release 10 to 1000 ms (default 100). Peaks are found with 8x oversampling at 44.1/48 kHz (4x at 88.2/96, 2x above), and a 1.5 ms look-ahead ramps the gain down smoothly before each peak, so there are no clicks. All channels share one gain, so the image and B-format directions stay put. While on it adds 88 samples (1.8 ms) at 48 kHz, or 40 samples (0.8 ms) in Live mode, where the look-ahead is 0.5 ms (faster attack, slightly more audible on heavy limiting). A gain-reduction readout sits beside the controls
- Latency is always reported to the host, which compensates it
- **Live mode** (the Studio / Live switch in the header) for monitoring and live sound: skips spacing correction, and uses a 256-point STFT for spaced pairs and shotgun and a 0.4 ms bulk delay for binaural. At 48 kHz that is 0 samples for coincident, surround and B-format, 19 samples (0.4 ms) for binaural, and 256 samples (5.3 ms) for spaced pairs and shotgun. Spaced pairs and shotgun have coarser frequency resolution in Live mode

Window
- Input, sound field and output panels in signal-flow order, with one look throughout (see "Visual system" in docs/DESIGN.md)
- Live sound-field heat map (colour-blind-safe palette) with markers where the outputs point. Drag the map to rotate the scene; double-click a spot to bring it to the front
- Rotary controls with typed entry, double-click to reset, Shift-drag for fine control and mouse wheel. The polar-pattern dial draws the virtual mic's pickup shape as you turn it
- Mounting picture under the Mounting menu: a drawn mic, side on with the front to the right, shown upright on a stand, hung upside down or end-fire on a boom, with an orange front mark. It swings to the new pose when the mounting changes; click it for the next mounting. The Mounting menu shows a small picture of each
- Polar pattern menu under the polar pattern dial: Omni, Wide cardioid, Cardioid, Supercardioid, Hypercardioid and Figure-8. Between the names it reads "Custom"
- Capsule and output level meters with a dB scale, peak hold and channel names; latency readout in the header

Presets and A/B compare (plug-ins and app)
- The header's preset strip: previous/next, the preset menu (12 factory presets, your own, Save, Save As, Delete, Open Preset File, Show Presets Folder) and **Save**. A star marks unsaved changes
- A preset holds the sound settings: rotate/tilt/tumble, polar pattern, stereo angle and type, AB spacing, HPF, spacing correction, gain, LFE cutoff, shotgun and the limiter. It leaves the mic setup (format, mic model, mounting, capsule trims and polarity) and Live mode, AmbiX/FuMa and the app's output format and devices alone, so a preset works on any rig. Preset files record the mic setup too; tick **Include Mic Setup When Loading** in the preset menu to load it
- User presets are `.sf2preset` files in `~/Library/Audio/Presets/SF2/SF2`, shared by the AU, VST3 and app. Files saved by v1.4's Save Preset As still open
- **A / B**: two sets of settings. The controls show the lit slot; click the other to hear it. The change is click-free: a 6 ms fade out, a pause as long as the new settings' latency (none for coincident, surround and B-format; 21 ms for spaced pairs), and a 6 ms fade in. **Copy A → B** copies the lit slot to the other. Loading a preset loads it into the lit slot. DAW sessions keep both slots; older sessions open with B as a copy of A

Standalone app (macOS)
- Runs SF2 without a DAW: plug the mic's interface in, pick it under **Input**, pick headphones or speakers under **Output**, and listen
- The strip under the window picks the input device and which four inputs carry the mic, the output device and the first output, and shows the sample rate and buffer size. **Audio Settings...** (Cmd+,) has the sample rate, buffer size and every channel
- The Output panel's **Output format** menu picks what SF2 decodes to (mono, stereo, binaural, surround up to 7.1.4, or B-format); its channels play from the first output in order
- **Audio > Routing...** (Cmd+R, or the Routing button in the bottom strip) shows where everything goes, on the device's own output numbers: the main output's first output, and the **Mic Direct Outs**, the four mic channels pinned to four outputs of their own so the raw mic can be recorded next to the decoded mix. Direct outs can be the raw inputs, untouched (before trims, mounting, rotation, HPF, decoding and the limiter), or B-format (AmbiX or FuMa) converted for the chosen mic. They are delayed by SF2's current latency, so they line up sample for sample with the main output, and they never move when the output format changes. A map shows what every output carries. If the main output and the direct outs want the same output, the direct outs keep it, the clash shows in red, and one click moves them to the nearest free outputs. Off by default; Audio > Mic Direct Outs turns them on or off. The direct outs can go to a different device from the main output (for example Dante Virtual Soundcard while you listen on another device): pick it under Device in their card and SF2 combines the devices itself (a private aggregate device only SF2 sees, clocked by the input device; macOS only). (The plug-in has no direct outs: the DAW already records the mic tracks feeding SF2)
- **File > Recorder...** (Cmd+Shift+R, or the Rec button in the bottom strip) records a take to WAV (Broadcast Wave) files: a 4-channel file of the mic (raw inputs, or B-format AmbiX/FuMa) and a file of the decoded output in the current format, exactly as heard (after A/B fades and the limiter). Both files start on the same sample and carry the same BWF timestamp; the mic file is delayed by SF2's latency so they line up in a DAW. 32-bit float (can't clip) or 24-bit. Takes go to ~/Music/SF2 Recordings/<date>/ by default and number themselves (`<name>_T01_Mic-Aformat.wav`, `<name>_T01_Out-Stereo.wav`). File > Start Recording (Ctrl+Option+Cmd+R, also a Stream Deck key) starts and stops with the last settings. Files are written on a background thread, so recording never holds up the audio; if the disk can't keep up the take is marked. A change of sample rate stops the take. (Standalone app only: in a DAW, the DAW records)
- **File > Player...** (Cmd+Shift+P, or the Play tab in the Recorder window) plays takes back through SF2: the take's 4-channel mic file stands in for the live input, so every setting (orientation, pattern, output format, presets, A/B, limiter) works on it as it plays. The bottom strip shows a teal Playback chip while it does; Back to Live Mic (or closing the window while paused) brings the input back. The playlist holds this session's takes, the last few recording folders and any 4-channel WAV you add or drop in (files SF2 can't decode show why). Click the waveform to jump, drag on it to mark a loop; Space plays and pauses, L loops, and File > Play Take (Ctrl+Option+Cmd+P, also a Stream Deck key) works from anywhere. New takes save the mic setup (mic model, mounting, capsule trims, format) in the mic file's BWF coding history, and the player puts it on the controls while the take is open, then gives the live setup back; older takes go by their file name. **As recorded** plays the take's output file instead, delayed to line up with the decode, to compare the day's sound with today's settings. **Export Decode** renders the take (or just the loop) to a new file in any output format, faster than real time, next to the take (`<take>_Export-7.1.4.wav`). Takes at another sample rate are resampled. (Standalone app only)
- The input starts live; **Mute input** (Cmd+Shift+M) silences it if speakers feed back. macOS asks for microphone access on first launch
- File menu: Save Preset (Cmd+S), Save Preset As (Cmd+Shift+S), Open Preset File (Cmd+O) and Reset to Default Settings. A Presets menu lists every preset. Settings and devices are remembered between launches
- Control menu: keyboard shortcuts for rotate, tilt, tumble, polar pattern, stereo angle, gain, HPF, mounting, formats, Live mode, the limiter, A/B and presets, with a ready-made Stream Deck + profile. See [docs/STREAMDECK.md](docs/STREAMDECK.md)

Formats: VST3 and Standalone on all platforms, AU on macOS. AAX later.

## Layout

| Path | What |
| --- | --- |
| `dsp/` | Host-independent DSP library (`sf2dsp`), plain C++20, no JUCE |
| `sofa/` | SOFA HRTF loader (`sf2sofa`), builds libmysofa and zlib |
| `packaging/` | Install notes shipped in the release zips |
| `tests/` | GoogleTest unit tests for the DSP, and `PluginTests.cpp` for presets and A/B |
| `plugin/` | JUCE 9 plugin: parameters, bus layouts, state, editor |
| `docs/DESIGN.md` | Research and design |

## Building

Requires CMake 3.22+ and a C++20 compiler. JUCE 9.0.5, GoogleTest, libmysofa 1.3.5 and zlib 1.3.1 are fetched automatically.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release
```

Options: `-DSF2_BUILD_PLUGIN=OFF` builds only the DSP library and tests; `-DSF2_WITH_SOFA=OFF` leaves out SOFA loading; `-DSF2_JUCE_PATH=/path/to/JUCE` uses a local JUCE checkout.

Every push to `main` builds, tests and validates on macOS and publishes the zip as the GitHub release for the version in `CMakeLists.txt`.

On Linux, install JUCE's dependencies first:

```sh
sudo apt-get install libasound2-dev libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev \
  libxcursor-dev libxext-dev libxi-dev libxinerama-dev libxrandr-dev libxrender-dev libglu1-mesa-dev
```

Plugins are written to `build/plugin/SF2_artefacts/Release/`.

## Conventions

AmbiX (ACN channel order, SN3D) internally. +x front, +y left, +z up; azimuth is positive to the left.
Positive yaw moves a front source to the left, positive pitch moves it up, positive roll moves a left source up.
