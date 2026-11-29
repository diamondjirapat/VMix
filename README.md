# VMix

A virtual audio mixer for Linux (PipeWire). Programs play into virtual channels and
input devices come in as channels. Every channel has its own level in each of
several mixes, and each mix can go to a hardware output or appear as a virtual
microphone for OBS, Discord and other apps.

## Features

- **App channels**: each one is a virtual output device ("VMix Game", "VMix Music", …)
  that you pick in an app or in system sound settings. You can also route a running
  app from the channel's `•••` menu (**Route app here**). The channel shows which
  apps are playing into it.
- **Input channels**: any capture device (mic, interface, line-in). A mono device
  is sent to both sides.
- **Routing grid**: one row per channel, one column per mix (up to 8, e.g. *Monitor* and
  *Stream*). Every cell has its own mute, level fader and meter. Pointing at a cell shows an
  **×** at its top right: click it to take that channel out of that mix (it stops sending there)
  and leave an empty slot, which keeps the grid tidy. Click the empty slot to add it back with
  its previous level. Click **+ Add channel**
  at the bottom of the rows or **+ Add mix** at the end of the columns. Channel names
  stay on screen while the cells scroll. The **Mix level** row sets each mix's master volume.
  **Drag a channel or mix header** (by the grip or any empty spot) to reorder the rows or columns; the order is saved.
  Double-click a header to rename it.
- **Mix outputs**: each mix can feed a hardware output and/or be published as a
  virtual microphone ("VMix Stream Mix").
- **Monitoring**: the *Monitor Out* bar at the bottom plays one mix (picked with a mix's
  headphone button or *Listening to*) to your headphones or speakers, with its own volume and mute.
- **Per-channel controls** (row header): power switch (on/off in all mixes), input gain,
  effects, and an input meter. Faders: double-click for 0 dB, shift-drag for fine
  control, double-click the dB value to type one.
- **Effects** on every channel and every mix:
  - Built-in **parametric EQ** (HPF, low shelf, 3 peaks, high shelf) with a draggable curve
    over a live spectrum analyser (faint line: before the EQ, filled: after it).
  - Built-in **compressor** (threshold, ratio, knee, attack, release, makeup, mix) with a
    live dot on the transfer curve showing the current input level and gain reduction.
  - Built-in **limiter** (1.5 ms look-ahead brick-wall peak limiter).
  - Built-in **expander** (threshold, ratio, knee, range, attack, release): turns quiet passages
    down further, with the same live transfer-curve dot as the compressor.
  - Built-in **noise gate** (threshold, hysteresis, range, attack, hold, release) with a live
    graph of the input and output levels, the open/close thresholds, and where the gate was closed.
  - Built-in **noise suppression** ([RNNoise](https://github.com/xiph/rnnoise) 0.2): removes
    background noise (fans, keyboard, hum) from voice. *Reduction* blends in the original signal,
    and the optional *voice gate* mutes the channel while you're not talking, with a live
    voice-probability graph. Works at any sample rate (resampled around RNNoise's 48 kHz).
  - **VST3 plugins**: open **Plugins**, scan, then use **+ Add effect › VST3**.
- The dynamics and noise-suppression editors show IN / OUT meters (and GR where it applies)
  with a dB scale beside the bars and the peak level written above each one.
- The **FX** button on a channel or mix opens its effect list. Audio runs through it top to
  bottom: **drag** an effect (by its grip or name) to change the order. Each effect has a
  **power button** to turn it on or off (bypass); a turned-off effect shows *OFF*. Click a name
  to open its editor, or right-click for *Move up / down* and *Remove*. The order and on/off
  state are saved with the session.

## Running in the background

Closing the window does not stop the mixer: audio, routing and the virtual devices keep
working, and the UI is unloaded until you open it again. To reopen the window:

- click the **tray icon** (StatusNotifierItem: Waybar, quickshell, KDE, …; its menu has *Show* and *Quit*), or
- launch VMix again (one instance runs; the new launch only signals it), or
- run `VMix --toggle`, e.g. from a niri keybind:
  `Mod+M { spawn "/path/to/VMix" "--toggle"; }`

| Option | |
|---|---|
| `--background` | start without opening the window |
| `--show` / `--hide` / `--toggle` | control the running mixer's window |
| `--quit` | quit the running mixer (removes its virtual devices) |

The **•••** menu at the top right has *Keep running when the window is closed* (on by
default) and *Start on login*. *Start on login* writes `~/.config/autostart/vmix.desktop`,
which launches with `--background`. This needs a session that runs XDG autostart entries.
If yours doesn't, add `spawn-at-startup "/path/to/VMix" "--background"` to your niri config instead.
- The session (channels, mixes, levels, effects and plugin state) is saved to
  `~/.config/VMix/session.xml` (settings and the VST3 plugin list are in the same folder).

## Build

Requirements (Fedora package names): `gcc-c++ cmake ninja-build pipewire-jack-audio-connection-kit-devel
freetype-devel fontconfig-devel libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXext-devel mesa-libGL-devel`

RNNoise 0.2 (BSD-3-Clause, see `external/rnnoise/COPYING`) is bundled in `external/rnnoise` and built
into the app; if that folder is missing, CMake downloads the release tarball.

```sh
git clone --depth 1 --branch 8.0.12 https://github.com/juce-framework/JUCE.git external/JUCE   # or let CMake fetch it
./build.sh                 # configures on first use, then builds (Release, in build/)
./build/VMix_artefacts/Release/VMix
```

`build.sh` options (they combine, e.g. `./build.sh --clean --test`):

| Option | |
|---|---|
| `--test` | run the test suites after building |
| `--run` | (re)start VMix after building: a running VMix saves and quits, then the new build starts |
| `--debug` | Debug build in `build-debug/` |
| `--clean` | delete the build folder first |

Without the script: `cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build`.

Tests:

```sh
./build/EditorTest_artefacts/Release/EditorTest                               # effect windows open/close/reopen, effect list drag / power button
./build/VMixTests_artefacts/Release/VMixTests                                 # EQ / compressor / limiter / gate / expander / noise suppression checks
./build/HostTest_artefacts/Release/HostTest build/TestGain_artefacts/Release/VST3/TestGain.vst3   # VST3 hosting
```

## How it works

```
 apps ──▶ VMix <channel> (null sink) ──monitor──▶ ┐
 mic  ───────────────────────────────────────────▶ │  VMix (JACK client on PipeWire)
                                                    │   channel: gain → FX → meter → send per mix
                                                    │   mix:     sum → FX → fader → meter
                                                    ├─▶ mix outputs  ─▶ hardware / "VMix <mix> Mix" virtual mic
                                                    └─▶ Monitor Out  ─▶ headphones
```

- Audio runs in one realtime JACK process callback (PipeWire's JACK API) with no
  allocation. The audio thread only try-locks the channel list and the effect chains,
  so editing them never stalls audio. Levels are atomics with per-block gain ramps.
- Virtual devices are created with `pactl load-module module-null-sink`. They are removed
  on exit (including Ctrl+C or `kill`). Leftovers from a crash are removed at the next start.
- The mixer owns the links on its own ports and re-creates them when devices appear or
  change. Links you add by hand to its ports (e.g. in qpwgraph) are removed.
- The latency request defaults to `PIPEWIRE_LATENCY=256/48000`. Set the variable to override it.

## Notes / limitations

- No plugin delay compensation. The limiter adds 1.5 ms and noise suppression 30 ms
  (when monitoring your own mic through it, you hear that delay). VST3 latency is not compensated.
- VST3 plugins are scanned and run in-process, so a crashing plugin can take the mixer down.
  A plugin that crashes during a scan is skipped the next time.
- The mixer does not change your default system output by itself. To send all
  system sound through it, use **Make default system output** in a channel's menu.
- On first run the Mic channel is at −∞ in the Monitor mix, so you don't hear yourself.
