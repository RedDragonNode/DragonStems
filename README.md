![DragonStems](media/banner-2400.png)

# DragonStems

**Record every source of OBS Studio 33 (Windows) into its own file:** each audio source as a separate audio stem, and single video sources, scenes or canvases as separate video files in their own resolution. All files of a run start together and stay in sync.

> Unofficial third-party plugin by RedDragonNode. It is not made or endorsed by the OBS Project.

**[⬇ Download](https://github.com/RedDragonNode/DragonStems/releases/latest)** · [Report a bug](https://github.com/RedDragonNode/DragonStems/issues)

## What it does

- **Audio stems**: every audio source you tick (microphone, desktop audio, game, music, media sources …) goes into its own file.
  - Formats: WAV 16-bit, 24-bit or 32-bit float (turns into RF64 past 4 GB), FLAC 16/24-bit, MP3, AAC, Opus.
  - Per source: **Pre-fader** (after the source's filters, without volume fader and mute) or **As in the mixer** (with volume and mute), and stereo as OBS or mono.
- **Video sources**: every source, scene or canvas you tick is recorded into its own video file in its own resolution, no matter what the program output shows.
  - Encoder per source: x264, NVENC (H.264, HEVC, AV1), AMF, QSV, with their full settings.
  - Container: MKV, MP4 or MOV.
  - Sound in the video: none (a silent track), the source's own sound (pre-fader or as in the mixer), or the OBS mix (track 1).
- **In sync**: all video stems start on the same frame, and the audio stems start on that frame's timestamp, sample-exact.
- **Start and stop**: with the OBS recording, with the OBS stream, with DragonCast recordings, or by hand (button in the dock or hotkeys). You can combine them. A run ends when everything that started it has ended.
- **Status dock**: every track in its own card with state and file size, skipped frames, errors, and a button to open the folder.
- **Markers**: note moments of a run (a highlight, a mistake …). Set them from the dock, with a hotkey per marker kind, from Streamer.bot (obs-websocket) or from other plugins, and rename them in the dock, also after the run (their time and colour stay as set). They are saved as cue points in the WAV stems (REAPER, Audition, Cubase read them), as `markers.csv` (REAPER) and `markers-audacity.txt` (Audacity), in `dragonstems-run.json`, and as chapters in MP4 video stems. Details: [docs/integration.md](docs/integration.md).
- **Folders and names as in OBS**: the output folder is the OBS recording folder unless you choose another one. Every run gets its own subfolder (`%CCYY-%MM-%DD %hh-%mm-%ss` by default) and every file is named after its source (`{source}`). A `dragonstems-run.json` next to the files lists what was recorded.

Open **Tools → DragonStems Settings** to choose the sources. The dock is under **Docks → DragonStems**.

## Good to know

- **Load**: every video source is rendered and encoded once more. Hardware encoders (NVENC, AMF, QSV) take load off the CPU. The settings warn from a number of video sources you choose (4 by default), and when the NVENC sessions of your graphics card may run out (usually 8, OBS' own stream and recording included). DragonStems warns but does not block.
- **Sync accuracy**: in tests the audio stems were within 1 ms of the OBS recording, and the video stems showed the same frame as the OBS recording. A media source keeps the same small audio/video offset that OBS itself gives it.
- **NVENC is one frame later**: a stem encoded with NVENC starts one frame later than one encoded with x264 or AMF. OBS' own recording with NVENC does the same, so this comes from OBS, not from DragonStems. If you need frame-exact video between stems, use the same encoder for them.
- **"No sound" is a silent track**: OBS' file outputs always need an audio track, so a video without sound gets a silent one.
- **Changing the scene collection** stops a running run; afterwards it starts again if what started it is still on.
- Sources are found by name. If you rename a source, its settings follow it.

## Installation

Download the newest release from [Releases](https://github.com/RedDragonNode/DragonStems/releases).

**Installer (recommended for a normal OBS install):** run `dragonstems-<version>-windows-x64-installer.exe`. It installs into `C:\ProgramData\obs-studio\plugins\dragonstems\`; for a portable OBS choose `<OBS folder>\plugins\dragonstems` instead. It asks for admin rights, warns while OBS is running, and DragonStems can be removed again in Windows' "Apps & features". The installer is not code-signed, so Windows SmartScreen may warn ("More info" → "Run anyway"). If you prefer, use the ZIP.

**ZIP:** copy the folder `dragonstems` from the ZIP into the OBS plugins folder:

- Normal install: `C:\ProgramData\obs-studio\plugins\dragonstems\` (`dragonstems.dll` and `data\`)
- Portable OBS: `<OBS>\plugins\dragonstems\`

## Other Dragon plugins

DragonStems works on its own. When they are installed, it also works with:

- **DragonCast**: its canvases (for example a vertical canvas) and their scenes can be recorded as video stems, and runs can start and stop with DragonCast recordings.
- **DragonDock**: the status dock registers with DragonDock.
- **DragonNest** shows DragonStems with its updates.

Other plugins and scripts can start and stop DragonStems through procs; see [docs/integration.md](docs/integration.md).

## Building

DragonStems uses the [obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate) build system (OBS 33.0.3, Qt 6). It links against FFmpeg from obs-deps (libavcodec, libavformat, libavutil, libswresample), which OBS ships.

```
cmake --preset windows-x64
cmake --build build_x64 --config RelWithDebInfo
```

`src/properties-view.cpp/.hpp` is adapted from DragonCast. The audio tap (`src/audio-tap.cpp/.hpp`) is adapted from DragonCast's audio tap.

The installer is built with [Inno Setup 6](https://jrsoftware.org/isinfo.php) from `installer/dragonstems.iss`; it lands in `release/`:

```
ISCC.exe /DVersion=1.0.0 installer\dragonstems.iss
```

## Use of AI

This plugin was developed with the help of Claude Code (Anthropic), an AI coding assistant, which wrote large parts of the source code according to RedDragonNode's specifications. RedDragonNode defined the features, tested every version in OBS and decides what goes into a release.

## License

GPL v2 or later, see [LICENSE](LICENSE).

---

## Deutsch

**Jede Quelle von OBS Studio 33 (Windows) in eine eigene Datei aufnehmen:** jede Audioquelle als eigene Audiospur (Stem) und einzelne Videoquellen, Szenen oder Canvases als eigene Videodateien in eigener Auflösung. Alle Dateien eines Durchgangs starten gemeinsam und bleiben synchron.

> DragonStems ist ein inoffizielles Drittanbieter-Plugin von RedDragonNode. Es stammt nicht vom OBS Project und wird von dort weder unterstützt noch empfohlen.

- **Audio-Stems** in WAV 16/24/32 Bit (ab 4 GB automatisch RF64), FLAC, MP3, AAC oder Opus – pro Quelle Pre-Fader oder „Wie im Mixer“, Stereo oder Mono.
- **Videoquellen** mit eigenem Encoder (x264, NVENC, AMF, QSV) in MKV, MP4 oder MOV, auf Wunsch mit dem Ton der Quelle oder dem OBS-Ton.
- **Synchron**: alle Videos starten auf demselben Frame, die Audio-Stems samplegenau dazu.
- **Start und Stopp** mit der OBS-Aufnahme, dem Stream, DragonCast-Aufnahmen oder von Hand (Dock oder Hotkeys).
- **Status-Dock** mit Spuren, Dateigrößen, ausgelassenen Frames und Fehlern.
- **Marker** per Dock, Hotkey (je Marker-Art), Streamer.bot oder anderen Plugins setzen und im Dock umbenennen – gespeichert als Cue-Punkte in den WAV-Dateien, als REAPER-/Audacity-Markerliste und als Kapitel in MP4-Videos.

Einstellungen: **Werkzeuge → DragonStems-Einstellungen**, Dock: **Docks → DragonStems**. Installation wie oben beschrieben (Installer oder ZIP).
