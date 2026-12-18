# 32to64 by DSK

**English** · [Español](README.es.md)

A Windows **VST3 plugin and standalone app** that lets any 64-bit DAW play **32-bit and 64-bit VST instruments**.
Each instrument runs in an external process, so if a plugin hangs or crashes your DAW keeps running.

![Main window](docs/screenshots/main.png)

A 32-bit VST2 instrument (Synth1) running inside 32to64:

![VST2 32-bit](docs/screenshots/vst2_32bit.png)

**How it works:** you add one plugin (32to64) to your DAW, pick any instrument from its searchable list - 32-bit or 64-bit, VST2 or VST3 - and it loads right away. No bridged copy to create for each instrument, no extra files to manage, nothing to rescan in your DAW.

## Features
- Open a `.vst3` or VST2 `.dll` from the menu or by drag & drop; 32/64-bit detected automatically from the file header.
- Instrument output, MIDI input, all parameters exposed to the DAW (up to 512), preset state saved in the DAW project, latency reported.
- Plugin GUI embedded in the window (resizable), or moved to a **separate window**.
- Folder manager with **on-demand** scanning, searchable instrument list, removal always asks for confirmation.
- **On-screen keyboard** that always fits the window width, **hold keys** mode, PC-keyboard playing (works with any focus in the standalone) and automatic MIDI controller input.
- **Recording** (WAV 24-bit or MP3) of the instrument only, in-app playback and export. **Metronome** (tempo, time signature, count-in, DAW sync) that never leaks into recordings.
- English / Spanish (automatic or **View ▸ Language**), light / dark theme, built-in illustrated manual (**Help**).
- **Portable**: the 32/64-bit helper processes are embedded in the plugin and the standalone and extract themselves when missing.
- **Preset selector** for the loaded instrument (even if the plugin has none of its own); the chosen preset is saved in the DAW project.
- **Up to 8 stereo outputs** (VST3): stereo by default, enable more from your DAW.
- **Favorites, filters (32/64-bit, VST2/VST3) and duplicate hiding** in the instrument list.
- **MIDI CC mapping**: learn mode plus a list of the instrument's parameters.
- **Update notice**: checks GitHub for a new version at most once a day (anonymous request; can be switched off in Help).
- Standalone remembers if it was closed maximised and fits its window to each instrument.
- If the external process hangs: silence and a warning, never a DAW crash.

Built-in manual (Help menu):

![Manual](docs/screenshots/help.png)

## Download
See [Releases](https://github.com/dskmusic/32to64-by-DSK/releases/latest) (always the latest release): installer, or portable ZIP (VST3 + standalone).
The installer puts the VST3 in `C:\Program Files\Common Files\VST3` and the standalone in `C:\Program Files\DSK\32to64`.

## Build
Visual Studio 2022 (C++ x64 + x86), CMake, Inno Setup 6, and [JUCE 9.0.7](https://github.com/juce-framework/JUCE) in `external/JUCE`:

```powershell
git clone --depth 1 --branch 9.0.7 https://github.com/juce-framework/JUCE.git external/JUCE
./build.ps1        # output in dist/
```

GitHub Actions builds and publishes releases automatically on version tags (see [docs/RELEASING.md](docs/RELEASING.md)).

## Status / roadmap
- VST2 (`.dll`) instruments (32 and 64 bit) are loaded with an own minimal host (no Steinberg SDK). Effects are not supported yet.
- Windows only for now; platform-specific code is isolated for a future macOS/Linux port.

## License
AGPL-3.0 (see [LICENSE](LICENSE)); built with [JUCE](https://juce.com) (AGPLv3 / commercial). © DSK Music.
