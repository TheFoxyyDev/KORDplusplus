# Analog DSP Pack

Fourteen analog-modelled dynamics processors and equalisers as a plain C++20 library, plus a ready-made adapter that
registers all of them as stock plugins in KORD.

| Dynamics | EQ |
|---|---|
| RE76, RE78 (FET limiters) | Tube EQ (passive, tube make-up) |
| LA Compressor (optical) | Class A 73, Class A 81 |
| VM Compressor, VM Limiter (variable mu) | Console E Brown, Console E Black, Console G |
| 3630 (VCA, gate, sidechain) | Discrete 550, Console 32 |

- No dependencies besides the standard library. No JUCE in the library itself; only the adapter uses it.
- Realtime safe: `process()` does not allocate, lock or touch files.
- Latency 31 to 37 samples (oversampling), reported per device.
- 87 factory presets for RE76, RE78, LA Compressor, VM Compressor and the Tube EQ. The console EQs, VM Limiter and 3630 have none.

**Integrating into KORD: see [INTEGRATION.md](INTEGRATION.md).** With Claude Code, open KORD and say:
*"Integrate the Analog DSP Pack from external/analog-dsp-pack, follow its INTEGRATION.md."*

All parameters and presets: [DEVICES.md](DEVICES.md). The whole API: [`include/analogpack/AnalogPack.h`](include/analogpack/AnalogPack.h).

## What it is, and what it isn't

The circuits are calculated from schematics and component values, not from recordings. They have **not** been compared
with the original hardware. The names are neutral on purpose; please don't market the devices under the names of the
manufacturers whose circuits inspired them.

## Tested

| | |
|---|---|
| GCC 13, Linux | builds, self test passes |
| MinGW, Windows | builds, not run |
| Compilers without vector extensions (MSVC) | that code path is tested with GCC (`ANALOGPACK_PORTABLE_VECTORS`), MSVC itself is untested |
| Clang / Xcode, Apple Silicon | untested |
| KORD adapter | compiled against KORD's `Source/Kord` and JUCE 8.0.4 on Linux, outside the full app: audio, save/reload, presets and editor windows of all 14 devices pass |

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build
```

## Licence

GNU General Public License, version 3 (see [LICENSE](LICENSE)). GPLv3 code may be combined with AGPLv3 programs such as
KORD (section 13 of both licences).
