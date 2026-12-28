# Analog DSP Pack - notes for Claude

- Task "integrate this": follow `INTEGRATION.md` step by step. Don't rewrite the DSP and don't port it to JUCE classes; the
  adapter in `adapters/kord/KordAnalogPack.cpp` already does the mapping.
- Public API: `include/analogpack/AnalogPack.h`. Everything under `src/` is internal.
- `src/analogpack/AnalogPack.cpp`: device list and the wrapper. `devices/`: dynamics and Tube EQ. `eq/`: console EQs
  (`models/` one file per EQ, `parts/` shared circuit solvers). `core/`: oversampling, smoothing, vector types.
- Realtime rules for `process()`: no allocation, no locks, no I/O. `prepare()` allocates.
- Parameter and device ids are stable, saved sessions depend on them.
- After any change: build and run `analogpack_selftest`. It must end with "all passed".
- If MSVC or Clang reports an error in `core/Vec.h`, fix it there. Defining `ANALOGPACK_PORTABLE_VECTORS` forces the plain
  struct version on every compiler and is a quick way to isolate the problem.
