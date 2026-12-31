# Arch Linux packaging for KORD

Builds KORD from source and installs it as a `pacman`-managed package (`kord-git`).

## Install

Make sure `base-devel` is installed (`sudo pacman -S --needed base-devel`), then run:

```bash
cd packaging/arch
makepkg -si
```

`makepkg -si` will install build dependencies, compile KORD and `MixchiveScanner`, build the
`.pkg.tar.zst` package, and install it with `pacman`.

### Optional features

Install any of these optional runtime packages as needed:

- `pipewire-jack` or `jack2` — JACK / PipeWire-JACK audio backend (ALSA works out of the box)
- `ffmpeg` — M4A import/export and Reel video export
- `lame` — MP3 bounce/export

## What gets installed

- `/usr/bin/kord` — launcher symlink on `PATH`
- `/usr/lib/kord/KORD` — main application binary
- `/usr/lib/kord/MixchiveScanner` — out-of-process VST3 plugin scanner
- `/usr/lib/kord/Resources/` — CMU Pronouncing Dictionary for the lyrics rhyme finder
- `/usr/share/applications/kord.desktop` — desktop launcher
- `/usr/share/mime/packages/kord.xml` — `.kdp` and `.mixchive` project file association
- `/usr/share/pixmaps/kord.png` — application icon

## Uninstall

```bash
sudo pacman -R kord-git
```
