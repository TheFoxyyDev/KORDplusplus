# Devices

All values as the devices print them. Every parameter is 0..1 inside; `steps` 0 means continuous. Generated from the code.

## RE76 (`re76`)

FET limiter: very fast, four ratios and all buttons. Category Dynamics, latency 37 samples at 48 kHz, gain reduction meter, own Mix.

| id | name | default | range | steps |
|---|---|---|---|---|
| `input` | Input | -24.0 dB | -∞ dB to 0.0 dB | 0 |
| `output` | Output | -24.0 dB | -∞ dB to 0.0 dB | 0 |
| `attack` | Attack | 3.0 | Off to 7.0 | 0 |
| `release` | Release | 5.5 | 1.0 to 7.0 | 0 |
| `ratio` | Ratio | 4 : 1 | None to All | 6 |
| `meter` | Meter (meter only) | GR | GR to Off | 4 |
| `link` | Stereo link | Linked | Separate to Linked | 2 |
| `mix` | Mix | 100 % | 0 % to 100 % | 0 |

Presets: Vocals gentle, Vocals dense, Vocals fast release, Vocals light tracking, Vocals medium tracking, Vocals peak catcher, Vocals hard parallel, Tight bass, Drums breathing, Drums pumping parallel, Drums parallel 8:1, Drum loop fast, Overheads parallel, Overheads tracking, Room in front of the kit, Room decay, Kick parallel, Snare punchy, Guitar tracking, Guitar stage 1 (before stage 2), Guitar stage 2 (after stage 1)

## RE78 (`re78`)

Stereo FET limiter with soft knee. Category Dynamics, latency 31 samples at 48 kHz, gain reduction meter, own Mix.

| id | name | default | range | steps |
|---|---|---|---|---|
| `input_a` | Input A | -24.0 dB | Off to 0.0 dB | 0 |
| `output_a` | Output A | -21.0 dB | Off to 0.0 dB | 0 |
| `input_b` | Input B | -24.0 dB | Off to 0.0 dB | 0 |
| `output_b` | Output B | -21.0 dB | Off to 0.0 dB | 0 |
| `attack` | Attack | 3.4 | OFF to 7.0 | 0 |
| `release` | Release | 3.5 | 0.0 to 7.0 | 0 |
| `ratio` | Ratio | 8:1 | 4:1 to 20:1 | 4 |
| `stereo` | Stereo | Stereo | A/B to Stereo | 2 |
| `meter` | Meter (meter only) | GR | GR to +4 | 3 |
| `peak` | Peak/Avg | Avg | Avg to Peak | 2 |
| `power` | Power | On | Off to On | 2 |
| `all` | All keys | Off | Off to All | 2 |
| `mix` | Mix | 100 % | 0 % to 100 % | 0 |

Presets: Vocals gentle, Vocals dense, Vocals fast release, Vocals light tracking, Vocals heavy, Vocals peak catcher, Vocals parallel limited, Tight bass, Overheads parallel, Overheads catch peaks, Drum group lively, Drums parallel pumping, Drums parallel dense, Drum loop fast release, Kick parallel, Snare tight, Front room squeezed, Room light, Guitar straight

## LA Compressor (`lacomp`)

Optical tube leveler with programme-dependent release. Category Dynamics, latency 37 samples at 48 kHz, gain reduction meter, own Mix.

| id | name | default | range | steps |
|---|---|---|---|---|
| `peakReduction` | Peak Reduction | 40 | 0 to 100 | 0 |
| `gain` | Gain | 50 | 0 to 100 | 0 |
| `limit` | Compress/Limit | Compress | Compress to Limit | 2 |
| `meter` | Meter (meter only) | Gain Reduction | Output +10 to Output +4 | 3 |
| `power` | On/off | On | Off to On | 2 |
| `emphasis` | Sidechain highs | flat | flat to +10.7 dB | 0 |
| `link` | Stereo link | On | Off to On | 2 |
| `mix` | Mix | 100 % | 0 % to 100 % | 0 |

Presets: Vocals light, Vocals tracking, Vocals firm, Vocals heavy, Vocals after limiter, Bass smooth, Guitar even, Acoustic mild, Drums room, Kick parallel, Reverb thicken, Bass group, Stereo bus gentle, Color only

## VM Compressor (`vmcomp`)

Variable-mu tube compressor. Category Dynamics, latency 37 samples at 48 kHz, gain reduction meter, own Mix.

| id | name | default | range | steps |
|---|---|---|---|---|
| `input` | Input | -12.0 dB | -40.0 dB to 0.0 dB | 21 |
| `vernier` | Fine | 0.0 dB | -1.9 dB to 0.0 dB | 0 |
| `output` | Output | -12.0 dB | -40.0 dB to 0.0 dB | 0 |
| `ratio` | Ratio | 4 : 1 | 2 : 1 to 12 : 1 | 4 |
| `attack` | Attack | 4.0 | Off to 7.0 | 0 |
| `release` | Release | 4.0 | 1.0 to 7.0 | 0 |
| `meter` | Meter (meter only) | GR | Input to Output | 3 |
| `power` | Mode | On | Off to On | 2 |
| `link` | Stereo link | Linked | Separate to Linked | 2 |
| `mix` | Mix | 100 % | 0 % to 100 % | 0 |
| `platebal` | Plate balance | +0 % | -100 % to +100 % | 0 |
| `cathodebal` | Cathode balance | +0 % | -100 % to +100 % | 0 |

Presets: Lead vocal tracking, Lead vocal fast release, Choir together, Vocal bite parallel, Vocal aggressive, Kick and snare parallel, Drum loop crushed, Bass rough, Rhythm section parallel, Bus glue, Leveling strong 2:1, Leveling light 2:1, Leveling 4:1, Tube tone without compression

## VM Limiter (`vmlimit`)

Variable-mu tube limiter. Category Dynamics, latency 37 samples at 48 kHz, gain reduction meter, own Mix.

| id | name | default | range | steps |
|---|---|---|---|---|
| `input` | Input | -12.0 dB | -40.0 dB to 0.0 dB | 21 |
| `vernier` | Fine | 0.0 dB | -1.9 dB to 0.0 dB | 0 |
| `output` | Output | -12.0 dB | -40.0 dB to 0.0 dB | 0 |
| `gain` | Gain | LO | LO to HI | 2 |
| `attack` | Attack | 4.0 | Off to 7.0 | 0 |
| `release` | Release | 4.0 | 1.0 to 7.0 | 0 |
| `meter` | Meter (meter only) | GR | Input to Output | 3 |
| `power` | Mode | On | Off to On | 2 |
| `link` | Stereo link | Linked | Separate to Linked | 2 |
| `mix` | Mix | 100 % | 0 % to 100 % | 0 |
| `platebal` | Plate balance | +0 % | -100 % to +100 % | 0 |
| `cathodebal` | Cathode balance | +0 % | -100 % to +100 % | 0 |

## 3630 (`comp3630`)

Dual VCA compressor with gate and sidechain input. Category Dynamics, latency 31 samples at 48 kHz, sidechain input, gain reduction meter, own Mix.

| id | name | default | range | steps |
|---|---|---|---|---|
| `threshold` | Threshold | -27.6 dB | -61.8 dB to +0.6 dB | 0 |
| `ratio` | Ratio | 3.1:1 | 1.0:1 to ∞:1 | 0 |
| `attack` | Attack | 2.17 ms | 0.02 ms to 47.0 ms | 0 |
| `release` | Release | 87.2 ms | 14.1 ms to 954 ms | 0 |
| `gain` | Gain | 0.0 dB | -21.9 dB to +21.9 dB | 0 |
| `gatethreshold` | Gate threshold | Off | Off to -25.7 dB | 0 |
| `gaterate` | Gate rate | 41.7 ms | 7.50 ms to 1.01 s | 0 |
| `peak` | Peak/RMS | RMS | RMS to Peak | 2 |
| `softknee` | Knee | Hard | Hard to Soft | 2 |
| `bypass` | Bypass | Effect | Effect to Bypass | 2 |
| `link` | Stereo link | Stereo | Dual to Stereo | 2 |
| `level` | Level | +4 dBu | -10 dBV to +4 dBu | 2 |
| `monitor` | Meter (meter only) | Output | Input to Output | 2 |
| `mix` | Mix | 100 % | 0 % to 100 % | 0 |

## Tube EQ (`tubeeq`)

Passive programme equaliser with tube make-up stage. Category EQ, latency 37 samples at 48 kHz, own Mix.

| id | name | default | range | steps |
|---|---|---|---|---|
| `lowFreq` | Low frequency | 60 Hz | 20 Hz to 100 Hz | 4 |
| `lowBoost` | Low boost | 0.0 | 0.0 to 10.0 | 0 |
| `lowAtten` | Low cut | 0.0 | 0.0 to 10.0 | 0 |
| `highFreq` | High frequency | 10 kHz | 3 kHz to 16 kHz | 7 |
| `highBoost` | High boost | 0.0 | 0.0 to 10.0 | 0 |
| `bandwidth` | Bandwidth | 5.0 | 0.0 to 10.0 | 0 |
| `highAttenFreq` | High cut frequency | 10 kHz | 5 kHz to 20 kHz | 3 |
| `highAtten` | High cut | 0.0 | 0.0 to 10.0 | 0 |
| `drive` | Tube | 0.0 dB | 0.0 dB to 24.0 dB | 0 |
| `output` | Output | 0.0 dB | -12.0 dB to +12.0 dB | 0 |
| `eqIn` | EQ | On | Off to On | 2 |
| `mix` | Mix | 100 % | 0 % to 100 % | 0 |

Presets: Vocals body and sheen, Vocals air, Vocals lean and open, Vocals wide top, Vocal group forward, Air chain 1 before compressor, Air chain 2 after compressor, Snare gentle, Snare body and bite, Kick depth and click, Drum loop low-end trick, Bass full and lean, Piano shimmer, Group gentle, Mix sheen, Mix punch, Mastering open, Mid sheen, Tube only

## Class A 73 (`classa73`)

Class A inductor EQ, transformer coupled. Category EQ, latency 36 samples at 48 kHz.

| id | name | default | range | steps |
|---|---|---|---|---|
| `trim` | Trim (preamp, 5 dB steps) | 0 dB | -10 dB to +20 dB | 7 |
| `hpFreq` | High-pass, 18 dB/octave | off | off to 300 Hz | 5 |
| `hfGain` | Highs (shelf, 12 kHz) | 0.0 dB | -18.1 dB to +16.9 dB | 0 |
| `mfGain` | Mids (active once a frequency is selected) | 0.0 dB | -19.3 dB to +18.7 dB | 0 |
| `mfFreq` | Mid band - frequency | off | off to 7.2 kHz | 7 |
| `lfGain` | Lows (shelf; active once a frequency is selected) | 0.0 dB | -19.3 dB to +16.5 dB | 0 |
| `lfFreq` | Lows - frequency | off | off to 220 Hz | 5 |
| `eql` | Bands and high-pass in the signal path (off: preamp and output stage only) | on | off to on | 2 |
| `phase` | Invert polarity | off | off to on | 2 |

## Class A 81 (`classa81`)

Class A four-band inductor EQ. Category EQ, latency 36 samples at 48 kHz.

| id | name | default | range | steps |
|---|---|---|---|---|
| `trim` | Trim (preamp, 5 dB steps) | 0 dB | -15 dB to +20 dB | 8 |
| `hpFreq` | High-pass, 18 dB/octave | off | off to 270 Hz | 6 |
| `lpFreq` | Low-pass, 18 dB/octave | off | 3.9 kHz to off | 6 |
| `hfGain` | Highs (active once a frequency is selected) | 0.0 dB | -19.8 dB to +19.8 dB | 0 |
| `hfFreq` | Highs - frequency | off | off to 15.0 kHz | 6 |
| `hfPeak` | Highs: bell instead of shelf | off | off to on | 2 |
| `hmGain` | High mids (active once a frequency is selected) | 0.0 dB | -11.4 dB to +11.4 dB | 0 |
| `hmFreq` | High mids - frequency | off | off to 8.2 kHz | 11 |
| `hmHiQ` | High mids: narrower and stronger | off | off to on | 2 |
| `lmGain` | Low mids (active once a frequency is selected) | 0.0 dB | -12.3 dB to +12.4 dB | 0 |
| `lmFreq` | Low mids - frequency | off | off to 1.2 kHz | 11 |
| `lmHiQ` | Low mids: narrower and stronger | off | off to on | 2 |
| `lfGain` | Lows (active once a frequency is selected) | 0.0 dB | -20.0 dB to +20.2 dB | 0 |
| `lfFreq` | Lows - frequency | off | off to 330 Hz | 6 |
| `lfPeak` | Lows: bell instead of shelf | off | off to on | 2 |
| `eql` | Bands and filters in the signal path (off: preamp and output stage only) | on | off to on | 2 |
| `phase` | Invert polarity | off | off to on | 2 |

## Console E Brown (`consolee02`)

Four-band console EQ, first generation. Category EQ, latency 36 samples at 48 kHz.

| id | name | default | range | steps |
|---|---|---|---|---|
| `trim` | Trim (line input) | 0.0 dB | -19.8 dB to +20.1 dB | 0 |
| `hp` | High-pass, 12 dB/octave | off | off to 328 Hz | 0 |
| `lp` | Low-pass, 12 dB/octave | off | 3.21 kHz to off | 0 |
| `hfGain` | Highs (HF) | 0.0 dB | -15.4 dB to +15.0 dB | 0 |
| `hfFreq` | Highs - frequency | 5.93 kHz | 1.32 kHz to 15.4 kHz | 0 |
| `hfBell` | Highs: bell instead of shelf | off | off to on | 2 |
| `hmfGain` | High mids | 0.0 dB | -15.0 dB to +14.7 dB | 0 |
| `hmfFreq` | High mids - frequency | 2.78 kHz | 619 Hz to 7.23 kHz | 0 |
| `hmfQ` | High mids - Q | Q 1.45 | Q 4.35 to Q 0.55 | 0 |
| `lmfGain` | Low mids | 0.0 dB | -14.9 dB to +14.9 dB | 0 |
| `lmfFreq` | Low mids - frequency | 870 Hz | 194 Hz to 2.27 kHz | 0 |
| `lmfQ` | Low mids - Q | Q 1.43 | Q 4.16 to Q 0.55 | 0 |
| `lfGain` | Lows (LF) | 0.0 dB | -14.8 dB to +14.8 dB | 0 |
| `lfFreq` | Lows - frequency | 163 Hz | 36 Hz to 425 Hz | 0 |
| `lfBell` | Lows: bell instead of shelf | off | off to on | 2 |

## Console E Black (`consolee242`)

Four-band console EQ, second generation. Category EQ, latency 36 samples at 48 kHz.

| id | name | default | range | steps |
|---|---|---|---|---|
| `trim` | Trim (line input) | 0.0 dB | -19.8 dB to +20.1 dB | 0 |
| `hp` | High-pass, 18 dB/octave | off | off to 402 Hz | 0 |
| `lp` | Low-pass, 12 dB/octave | off | 3.15 kHz to off | 0 |
| `hfGain` | Highs (HF) | 0.0 dB | -15.6 dB to +15.3 dB | 0 |
| `hfFreq` | Highs - frequency | 6.70 kHz | 1.36 kHz to 22.0 kHz | 0 |
| `hfBell` | Highs: bell instead of shelf | off | off to on | 2 |
| `hmfGain` | High mids | 0.0 dB | -15.9 dB to +15.6 dB | 0 |
| `hmfFreq` | High mids - frequency | 3.14 kHz | 635 Hz to 10.3 kHz | 0 |
| `hmfQ` | High mids - Q | Q 1.61 | Q 8.70 to Q 0.55 | 0 |
| `lmfGain` | Low mids | 0.0 dB | -15.7 dB to +15.7 dB | 0 |
| `lmfFreq` | Low mids - frequency | 670 Hz | 136 Hz to 2.20 kHz | 0 |
| `lmfQ` | Low mids - Q | Q 1.60 | Q 8.16 to Q 0.55 | 0 |
| `lfGain` | Lows (LF) | 0.0 dB | -16.6 dB to +16.6 dB | 0 |
| `lfFreq` | Lows - frequency | 166 Hz | 37 Hz to 443 Hz | 0 |
| `lfBell` | Lows: bell instead of shelf | off | off to on | 2 |

## Console G (`consoleg292`)

Four-band console EQ, mids with x3 and /3. Category EQ, latency 36 samples at 48 kHz.

| id | name | default | range | steps |
|---|---|---|---|---|
| `trim` | Trim (line input) | 0.0 dB | -19.8 dB to +20.1 dB | 0 |
| `hp` | High-pass, 18 dB/octave | off | off to 402 Hz | 0 |
| `lp` | Low-pass, 12 dB/octave | off | 3.21 kHz to off | 0 |
| `hfGain` | Highs (HF) | 0.0 dB | -19.0 dB to +19.4 dB | 0 |
| `hfFreq` | Highs - frequency | 8.30 kHz | 2.07 kHz to 17.8 kHz | 0 |
| `hmfTimes3` | High mids: frequency times three | off | off to on | 2 |
| `hmfGain` | High mids | 0.0 dB | -21.1 dB to +21.0 dB | 0 |
| `hmfFreq` | High mids - frequency | 2.61 kHz | 609 Hz to 6.22 kHz | 0 |
| `hmfQ` | High mids - Q | Q 1.79 | Q 3.04 to Q 0.73 | 0 |
| `lmfGain` | Low mids | 0.0 dB | -21.1 dB to +21.0 dB | 0 |
| `lmfFreq` | Low mids - frequency | 873 Hz | 204 Hz to 2.08 kHz | 0 |
| `lmfQ` | Low mids - Q | Q 1.79 | Q 3.05 to Q 0.73 | 0 |
| `lfGain` | Lows (LF) | 0.0 dB | -18.4 dB to +18.4 dB | 0 |
| `lfFreq` | Lows - frequency | 126 Hz | 28 Hz to 335 Hz | 0 |
| `lmfBy3` | Low mids: frequency divided by three | off | off to on | 2 |

## Discrete 550 (`discrete550`)

Three-band discrete op-amp EQ with proportional Q. Category EQ, latency 35 samples at 48 kHz.

| id | name | default | range | steps |
|---|---|---|---|---|
| `trim` | Trim (wiring of input, amplifier and output) | 0.0 dB | -8.5 dB to +21.0 dB | 15 |
| `hfGain` | High band - gain | 0.0 dB | -12.0 dB to +12.0 dB | 11 |
| `hfFreq` | Highs - frequency | 10.0 kHz | 5.00 kHz to 15.0 kHz | 5 |
| `hfShelf` | High band: shelf instead of bell | off | off to on | 2 |
| `mfGain` | Mid band - gain | 0.0 dB | -12.0 dB to +12.0 dB | 11 |
| `mfFreq` | Mid band - frequency | 1.50 kHz | 400 Hz to 5.00 kHz | 5 |
| `lfGain` | Low band - gain | 0.0 dB | -12.0 dB to +12.0 dB | 11 |
| `lfFreq` | Lows - frequency | 200 Hz | 50 Hz to 400 Hz | 5 |
| `lfShelf` | Low band: shelf instead of bell | off | off to on | 2 |
| `filter` | Band-pass filter: 50 Hz to 15 kHz | off | off to on | 2 |

## Console 32 (`console32`)

British console EQ with two swept mids. Category EQ, latency 36 samples at 48 kHz.

| id | name | default | range | steps |
|---|---|---|---|---|
| `trim` | Trim (line input) | 0.0 dB | -6.4 dB to +5.6 dB | 0 |
| `hp` | High-pass, 12 dB/octave | 32 Hz | 32 Hz to 4.08 kHz | 0 |
| `lp` | Low-pass, 12 dB/octave | 17.2 kHz | 133 Hz to 17.2 kHz | 0 |
| `filter` | High-pass and low-pass on | off | off to on | 2 |
| `hiGain` | High band - gain | 0.0 dB | -12.0 dB to +11.9 dB | 0 |
| `hiFreq` | Highs - frequency | 4.13 kHz | 781 Hz to 17.1 kHz | 0 |
| `hiMidGain` | High mids | 0.0 dB | -12.0 dB to +12.0 dB | 0 |
| `hiMidFreq` | High mids - frequency | 1.96 kHz | 371 Hz to 8.09 kHz | 0 |
| `loMidGain` | Low mids | 0.0 dB | -11.3 dB to +11.2 dB | 0 |
| `loMidFreq` | Low mids - frequency | 989 Hz | 187 Hz to 4.08 kHz | 0 |
| `loGain` | Low band - gain | 0.0 dB | -15.9 dB to +15.9 dB | 0 |
| `loFreq` | Lows - frequency | 196 Hz | 37 Hz to 809 Hz | 0 |
| `loBell` | Lows: bell instead of shelf | off | off to on | 2 |
