# Integrating into KORD

Written so that Claude (or a human) can work through it top to bottom. Four edits, no changes to existing KORD classes.

## 1. Put the pack into the KORD repository

Copy this folder to `external/analog-dsp-pack` (without its `.git`). Don't use a submodule: this repository is private,
KORD's is public, so GitHub Actions and other people could not fetch it.

## 2. CMakeLists.txt

After `target_sources(Mixchive PRIVATE ...)`:

```cmake
# Analog DSP Pack: 14 analog-modelled stock plugins (external/analog-dsp-pack)
add_subdirectory(external/analog-dsp-pack EXCLUDE_FROM_ALL)
target_sources(Mixchive PRIVATE external/analog-dsp-pack/adapters/kord/KordAnalogPack.cpp)
target_include_directories(Mixchive PRIVATE Source/Kord)   # the adapter includes KordPlugin.h etc.
target_link_libraries(Mixchive PRIVATE AnalogPack::AnalogPack)
```

The adapter registers everything itself (`kord::Registration`). It has to be compiled into the app target as above. In a
static library the linker would drop it and the plugins would not show up.

## 3. THIRD-PARTY.md

```
| Analog DSP Pack, `external/analog-dsp-pack` | becauseofreasons | GPL, version 3 |
```

## 4. Build and check

1. Build KORD as usual and run `--run-tests`. The test "Every stock plugin: listed as KORD, makes sound, survives
   save/reload, opens its window" covers the new plugins automatically.
2. The browser shows 14 new entries: 6 under Dynamics, 8 under EQ.
3. Load "KRD - RE76" on a vocal, turn Input up: the gain reduction graph moves. Load "KRD - Console E Black", turn
   HMF: the curve bends.

## Good to know

- **Names and colours** are at the top of `adapters/kord/KordAnalogPack.cpp` (`namePrefix`, `accentFor`) and in the
  `entries()` list of `src/analogpack/AnalogPack.cpp`. Change display names freely. **Never change ids** once sessions
  have been saved (plugin ids are `analog_<device id>`).
- **Mix:** the seven outboard devices have their own, latency-compensated Mix, so KORD's is off for them and the footer
  knob controls the device's. The console EQs use KORD's input, output and mix.
- **Default level:** compressors start with their knobs in a typical position, so they compress and change the level
  right away. That is how the hardware behaves. If KORD should start neutral, change the defaults in the adapter.
- **Typing a value into a knob:** KORD's `Knob::Dial` reads the typed text as a plain number of the parameter's range,
  which is 0..1 here. To make "-12" work, in `Source/Kord/KordUI.cpp`, inside `finish`, use the parameter's own parser:

  ```cpp
  auto* prm = owner.parameter;
  if (prm != nullptr && dynamic_cast<AudioParameterFloat*> (prm) == nullptr)
      setValue (prm->convertFrom0to1 (prm->getValueForText (safe->getText())), sendNotificationSync);
  else
      setValue (jlimit (getMinimum(), getMaximum(), v), sendNotificationSync);
  ```

- **CPU:** roughly 3 to 20 % of one server core per instance at 48 kHz stereo, measured on a busy machine. The VM pair
  and RE76 are the heaviest. Visual Studio's own compiler takes a portable path that is up to about 2.5 times slower for
  the console EQs; `clang-cl` (`-T ClangCL`) avoids that. The library must be built optimised, also in Debug.
- **Own editors:** `createEditor()` builds a generic editor for all devices. For a custom panel, give the device its own
  `kord::ui::KordEditor` there; parameter ids are in `DEVICES.md`.
- **Presets** come through `factoryPresets()`. Nothing was added to `PresetLibrary.cpp`.

## Using it without KORD

```cpp
#include "analogpack/AnalogPack.h"

auto dev = analogpack::create ("classa73");
dev->prepare (48000.0, 512);                       // allocates, not on the audio thread
dev->set (dev->indexOf ("hfGain"), 0.7f);          // normalised, any thread
dev->process (channels, 2, numFrames);             // in place, realtime safe
int latency = dev->latencySamples();
```
