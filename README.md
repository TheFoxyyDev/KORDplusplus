<p align="center"><img src="Resources/KORD-app-icon.png" width="160" alt="KORD"></p>

# KORD

A free, open source DAW made for recording and mixing vocals: loop-record takes and comp them,
doubles and harmonies, 37 built-in plugins, ten special vocal effects, lyrics with rhymes, a booth
remote on your phone, stem import, and a mix you can travel back in time through.

**KORD is in early testing.** Expect rough edges, and tell the person who sent you this link what breaks,
or open an issue here.

## Download

Go to **[Releases](../../releases/latest)** and download the file for your computer:

- **Windows 10 / 11 (64-bit):** `KORD-Windows.zip`
- **Mac (Apple Silicon and Intel, macOS 11 or newer):** `KORD-Mac.zip`

### Installing on Windows
1. Unzip the folder anywhere (for example Documents\KORD) and keep its files together.
2. Double-click **KORD.exe**.
3. Windows may say *"Windows protected your PC"* because KORD isn't signed yet:
   click **More info**, then **Run anyway**.

### Installing on a Mac
1. Unzip and drag **KORD** into your Applications folder.
2. Open it. macOS will say it can't check KORD for malicious software, because KORD isn't
   signed with an Apple developer ID yet. Click **Done**.
3. Open **System Settings → Privacy & Security**, scroll down, and click **Open Anyway** next to KORD.
   You only need to do this once.
4. Allow the microphone when KORD asks, or recordings stay silent.

KORD comes with 37 plugins of its own, and also uses your VST3 plugins (and Audio Units on Mac).

## Building it yourself

KORD is C++20, built with CMake on [Tracktion Engine](https://github.com/Tracktion/tracktion_engine) 3.2.0
and [JUCE](https://juce.com) 8. Its first name was Mixchive, which is why that name is still in the code
and in the settings folder.

**Mac:** install Apple's Command Line Tools (`xcode-select --install`) and CMake and Ninja
(`pip3 install --user cmake ninja`), then:

```bash
./scripts/build.sh
```

The first run fetches the engine and applies KORD's changes to it (`scripts/patches`). The app ends up in
`~/Developer/Mixchive-build/Mixchive_artefacts/Release/KORD.app`; set `MIXCHIVE_BUILD_DIR` to build
somewhere else. `scripts/build-universal.sh` builds for Apple Silicon and Intel in one app.
`scripts/build-lame.sh` is optional and adds MP3 export.

**Windows:** follow the steps in [.github/workflows/windows.yml](.github/workflows/windows.yml), which builds
and tests the Windows version on GitHub.

**Tests:** build the separate `MixchiveTests` target and run it with CTest:

```bash
cmake --build build --target MixchiveTests --parallel
ctest --test-dir build --output-on-failure --parallel
```

(On Mac, replace `build` with `~/Developer/Mixchive-build` or `$MIXCHIVE_BUILD_DIR`; on multi-config generators like Visual Studio, add `-C Release`.) They never open your audio device and keep out of your own templates.

## Where things are

| Folder | What's in it |
|---|---|
| `Source/App` | The app: session, playlist, mixer, takes, vocal tools, Special tools, templates |
| `Source/Kord` | The KRD plugins |
| `Source/Scanner` | A helper that scans plugins, so one that crashes can't take KORD down |
| `Source/Tests` | The test suite |
| `scripts` | Build scripts, and KORD's changes to Tracktion Engine |

## Licence

KORD is free software under the [GNU Affero General Public License, version 3](LICENSE).
You may use, share and change it. If you share a changed version, or let people use one over a network,
you must offer its source code under the same licence. It comes without any warranty.

Copyright (C) 2026 nielsrosbergen

See [THIRD-PARTY.md](THIRD-PARTY.md) for the work KORD is built on.
