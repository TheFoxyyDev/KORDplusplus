#include "PresetLibrary.h"

namespace kord::presets
{
    using namespace juce;

    namespace
    {
        using Lib = std::map<String, std::vector<Entry>>;

        const Lib& all()
        {
            static const Lib lib
            {
                { "kompressor", {
                    { "Vocal: fast catch (1176-style, 4:1)",   "thr=-22 ratio=4 att=0.8 rel=60 knee=2 char=1 makeup=5 schpf=100" },
                    { "Vocal: smooth leveling (LA-2A-style)",   "thr=-28 ratio=3 att=10 rel=300 autorel=1 knee=10 char=2 makeup=6 schpf=80" },
                    { "Vocal: backing vocals tucked",           "thr=-30 ratio=6 att=5 rel=100 knee=6 char=2 makeup=6 schpf=150" },
                    { "Vocal: adlibs aggressive (8:1)",         "thr=-30 ratio=8 att=1 rel=50 knee=2 char=1 makeup=9 schpf=150" },
                    { "Drums: kick punch",                      "thr=-18 ratio=4 att=30 rel=60 knee=4 char=1 makeup=3" },
                    { "Drums: snare crack",                     "thr=-20 ratio=5 att=15 rel=80 knee=4 char=1 makeup=4" },
                    { "Drums: room smash (40% parallel)",       "thr=-40 ratio=20 att=0.5 rel=120 knee=0 char=1 makeup=12 mix=40" },
                    { "808 & Bass: even level",                 "thr=-20 ratio=4 att=20 rel=150 knee=6 char=0 makeup=4" },
                    { "808 & Bass: bass guitar steady",         "thr=-22 ratio=4 att=15 rel=200 knee=8 char=2 makeup=4" },
                    { "Instruments: keys and guitar smooth",    "thr=-20 ratio=3 att=15 rel=150 knee=8 char=2 makeup=3" },
                    { "Mix bus: gentle 2:1",                    "thr=-16 ratio=2 att=30 rel=200 autorel=1 knee=8 char=2 makeup=1.5" },
                    { "Sidechain: duck the beat under the vocal", "key=1 thr=-30 ratio=3 att=10 rel=150 knee=6 schpf=150 char=0" },
                    { "Sidechain: 808 under the kick",          "key=1 thr=-24 ratio=8 att=0.5 rel=90 knee=2 char=0" },
                } },
                { "glue", {
                    { "Mix bus: classic bus glue (4:1, 10 ms, auto)", "thr=-14 ratio=1 att=4 rel=4 makeup=2" },
                    { "Mix bus: gentle glue (2:1)",              "thr=-10 ratio=0 att=4 rel=4 makeup=1 schpf=2" },
                    { "Drums: drum bus punch (4:1, 10 ms, 0.1 s)", "thr=-16 ratio=1 att=4 rel=0 makeup=3 schpf=1" },
                    { "Drums: drum bus smash (40% parallel)",    "thr=-28 ratio=2 att=0 rel=1 makeup=10 mix=40" },
                    { "Vocal: vocal bus hold together",          "thr=-12 ratio=0 att=3 rel=2 makeup=2 schpf=2" },
                    { "Mix bus: beat bus tame peaks",            "thr=-10 ratio=1 att=4 rel=4 makeup=1 schpf=3" },
                    { "Master: 1 dB of glue",                    "thr=-8 ratio=0 att=5 rel=4 makeup=0.5 schpf=2" },
                } },
                { "deesser", {
                    { "Vocal: male (5.5 kHz)",                   "freq=5500 thr=-32 range=6 mode=0" },
                    { "Vocal: female (7.5 kHz)",                 "freq=7500 thr=-32 range=6 mode=0" },
                    { "Vocal: heavy S sounds",                   "freq=6500 thr=-38 range=10 mode=0" },
                    { "Vocal: gentle",                           "freq=7000 thr=-28 range=4 mode=0" },
                    { "Vocal: rap, crisp but not harsh",         "freq=6000 thr=-34 range=7 mode=0" },
                    { "Vocal: backing vocals, dull the esses",   "freq=6500 thr=-40 range=12 mode=1" },
                    { "Drums: hi-hats and cymbals tamed",        "freq=9000 thr=-30 range=6 mode=0" },
                    { "Master: light de-ess (wide)",             "freq=8000 thr=-24 range=3 mode=1" },
                } },
                { "limiter", {
                    { "Master: streaming (-1 dB true peak)",     "gain=4 ceil=-1 rel=80 tp=1" },
                    { "Master: loud rap / trap",                 "gain=9 ceil=-0.8 rel=40 tp=1" },
                    { "Master: club loud",                       "gain=11 ceil=-0.3 rel=30 tp=1" },
                    { "Master: transparent (+2 dB)",             "gain=2 ceil=-1 rel=200 tp=1" },
                    { "Master: demo / SoundCloud",               "gain=6 ceil=-1 rel=60 tp=1" },
                    { "Mix bus: catch peaks only",               "gain=0 ceil=-3 rel=50 tp=0" },
                    { "Vocal: safety limiter",                   "gain=0 ceil=-1 rel=30 tp=0" },
                } },
                { "klipper", {
                    { "808 & Bass: clip it loud",                "drive=6 ceil=-0.3 soft=15 os=2" },
                    { "Drums: clip the transients",              "drive=3 ceil=-1 soft=30 os=1" },
                    { "Drums: snare crack",                      "drive=5 ceil=-1 soft=10 os=1" },
                    { "Master: before the limiter",              "drive=2 ceil=-0.5 soft=20 os=2" },
                    { "Master: hard (trap)",                     "drive=4 ceil=-0.3 soft=5 os=2" },
                    { "Color: soft saturation",                  "drive=4 ceil=-3 soft=80 os=1" },
                } },
                { "saturator", {
                    { "Vocal: subtle tape",                      "mode=0 drive=4 tone=-1" },
                    { "Vocal: tube presence (50%)",              "mode=1 drive=7 tone=1.5 mix=50" },
                    { "Vocal: rap grit (30% parallel)",          "mode=1 drive=18 tone=2 mix=30" },
                    { "Drums: tape glue",                        "mode=0 drive=8 tone=0" },
                    { "Drums: crunchy (50%)",                    "mode=1 drive=16 tone=1.5 mix=50" },
                    { "808 & Bass: harmonics for phone speakers", "mode=1 drive=12 tone=2" },
                    { "808 & Bass: warm bass",                   "mode=2 drive=8 tone=-1" },
                    { "Mix bus: subtle tape",                    "mode=0 drive=3 tone=-0.5" },
                    { "Master: analog warmth",                   "mode=2 drive=2 tone=0" },
                    { "Lo-fi: tape keys and pads",               "mode=0 drive=14 tone=-4" },
                } },
                { "distortion", {
                    { "Vocal: distorted adlib (60%)",            "mode=0 drive=18 tone=6000 mix=60" },
                    { "Vocal: megaphone",                        "mode=0 drive=24 tone=3500" },
                    { "808 & Bass: heavy distorted 808 (70%)",   "mode=0 drive=20 tone=9000 mix=70" },
                    { "Drums: fuzz in parallel (30%)",           "mode=1 drive=20 tone=7000 mix=30" },
                    { "Lo-fi: 12-bit sampler",                   "mode=3 bits=12 down=2 drive=0 tone=12000" },
                    { "Lo-fi: 8-bit crunch",                     "mode=3 bits=8 down=4 drive=6 tone=8000" },
                    { "FX: octave-up rectifier (50%)",           "mode=2 drive=10 tone=10000 mix=50" },
                    { "Instruments: guitar crunch",              "mode=0 drive=16 tone=5000" },
                } },
                { "exciter", {
                    { "Vocal: air (10 kHz)",                     "freq=10000 amount=20 drive=6 odd=20" },
                    { "Vocal: presence (4 kHz)",                 "freq=4000 amount=18 drive=8 odd=30" },
                    { "Vocal: rap, cut through the beat",        "freq=5000 amount=30 drive=10 odd=40" },
                    { "Vocal: dull recording, bring it back",    "freq=6000 amount=40 drive=10 odd=30" },
                    { "Drums: hi-hat sparkle",                   "freq=8000 amount=25 drive=6 odd=20" },
                    { "808 & Bass: audible on phones",           "freq=1000 amount=35 drive=14 odd=60" },
                    { "Master: gentle shine",                    "freq=9000 amount=10 drive=4 odd=20" },
                } },
                { "filter", {
                    { "Transitions: muffled intro (low pass)",   "type=0 cutoff=600 res=15 slope=1" },
                    { "Transitions: underwater",                 "type=0 cutoff=350 res=30 slope=1" },
                    { "Transitions: build-up sweep (4 bars)",    "type=1 cutoff=300 res=35 depth=2 rate=6 wave=1" },
                    { "Transitions: low pass sweep (1 bar)",     "type=0 cutoff=1200 res=40 depth=3 rate=4 wave=0" },
                    { "FX: wobble (1/8)",                        "type=0 cutoff=500 res=55 depth=3 rate=1 wave=0 drive=6" },
                    { "FX: wobble (1/4)",                        "type=0 cutoff=400 res=50 depth=3 rate=2 wave=0 drive=4" },
                    { "FX: telephone / radio",                   "type=2 cutoff=1500 res=30 slope=0" },
                    { "Cleanup: high pass at 150 Hz",            "type=1 cutoff=150 res=10 slope=1" },
                    { "Vocal: thin out backing vocals",          "type=1 cutoff=400 res=10 slope=0" },
                } },
                { "transient", {
                    { "Drums: more punch",                       "attack=6 sustain=-2 speed=50" },
                    { "Drums: tighter, less room",               "attack=2 sustain=-6 speed=60" },
                    { "Drums: fatter, more body",                "attack=-2 sustain=5 speed=40" },
                    { "Drums: snare crack",                      "attack=8 sustain=0 speed=70" },
                    { "Drums: kick click",                       "attack=7 sustain=-3 speed=80" },
                    { "808 & Bass: shorter tail",                "attack=0 sustain=-6 speed=40" },
                    { "Instruments: softer guitar picking",      "attack=-5 sustain=0 speed=60" },
                    { "Vocal: less mouth click",                 "attack=-4 sustain=0 speed=80" },
                } },
                { "reverb", {
                    { "Vocal: short room",                       "size=30 decay=0.7 predelay=10 damp=50 width=80 lowcut=250 highcut=9000 mod=15 mix=15" },
                    { "Vocal: plate (classic)",                  "size=55 decay=1.8 predelay=30 damp=40 width=100 lowcut=300 highcut=10000 mod=25 mix=18" },
                    { "Vocal: big hall (ballad)",                "size=85 decay=3.2 predelay=60 damp=50 width=100 lowcut=300 highcut=8000 mod=30 mix=20" },
                    { "Vocal: rap, tight space",                 "size=20 decay=0.5 predelay=0 damp=60 width=70 lowcut=400 highcut=7000 mod=10 mix=10" },
                    { "Vocal: adlibs wide wash",                 "size=75 decay=2.6 predelay=40 damp=45 width=100 lowcut=350 highcut=9000 mod=40 mix=35" },
                    { "Send: 100% wet (put it on a bus)",        "size=60 decay=2.0 predelay=25 damp=45 width=100 lowcut=300 highcut=10000 mod=25 mix=100" },
                    { "Drums: snare plate",                      "size=45 decay=1.2 predelay=5 damp=35 width=100 lowcut=400 highcut=11000 mod=15 mix=20" },
                    { "Instruments: keys and pads lush",         "size=70 decay=3 predelay=20 damp=50 width=100 lowcut=200 highcut=9000 mod=45 mix=30" },
                    { "FX: huge ambient",                        "size=100 decay=9 predelay=80 damp=30 width=100 lowcut=200 highcut=7000 mod=60 mix=45" },
                } },
                { "delay", {
                    { "Vocal: slapback (90 ms)",                 "sync=0 ms=90 fb=0 hp=300 lp=6000 mix=15" },
                    { "Vocal: 1/4 ducked",                       "sync=1 time=6 fb=25 hp=300 lp=6000 duck=60 mix=20" },
                    { "Vocal: 1/8 dotted ping-pong",             "sync=1 time=5 fb=30 pp=1 hp=300 lp=7000 duck=50 mix=18" },
                    { "Vocal: rap 1/8 echo tail",                "sync=1 time=3 fb=20 hp=400 lp=5000 duck=70 mix=15" },
                    { "Vocal: end-of-line throw (1/2)",          "sync=1 time=8 fb=50 hp=400 lp=5000 duck=30 mix=40" },
                    { "Vocal: wide doubler (20 ms)",             "sync=0 ms=20 fb=0 pp=1 hp=200 lp=12000 width=100 mix=25" },
                    { "Send: 1/4, 100% wet (put it on a bus)",   "sync=1 time=6 fb=30 hp=300 lp=7000 mix=100" },
                    { "Lo-fi: tape echo",                        "sync=1 time=5 fb=45 hp=600 lp=2500 mix=30" },
                    { "FX: dub, long feedback",                  "sync=1 time=7 fb=70 pp=1 hp=500 lp=3000 mix=35" },
                } },
                { "imager", {
                    { "Master: mono below 120 Hz",               "width=100 monobass=1 bassHz=120" },
                    { "Master: a bit wider",                     "width=115 monobass=1 bassHz=120" },
                    { "Mix bus: beat wider, safe lows",          "width=130 monobass=1 bassHz=150" },
                    { "Vocal: backing vocals wide",              "width=150" },
                    { "Vocal: lead centred (mono)",              "width=0" },
                    { "Instruments: pads and synths extra wide", "width=170 monobass=1 bassHz=200" },
                    { "808 & Bass: mono",                        "width=0 monobass=1 bassHz=400" },
                } },
                { "autopan", {
                    { "Drums: hi-hats gentle movement",          "rate=2 depth=30 wave=0" },
                    { "Vocal: adlibs bounce L/R (1/8)",          "rate=1 depth=70 wave=2" },
                    { "Vocal: echoes subtle drift",              "rate=3 depth=25 wave=0" },
                    { "Instruments: pads slow sweep (2 bars)",   "rate=5 depth=60 wave=0" },
                    { "Instruments: guitar rotary-ish",          "rate=0 depth=40 wave=1" },
                    { "FX: trance gate (1/16)",                  "rate=0 depth=100 wave=2" },
                } },
                { "autotune", {
                    { "Style: hard tune (robot, 0 ms)",          "speed=0 amount=100 humanize=0" },
                    { "Style: trap / melodic rap (10 ms)",       "speed=10 amount=100 humanize=0" },
                    { "Style: pop, tight but natural (25 ms)",   "speed=25 amount=100 humanize=15" },
                    { "Style: R&B natural (50 ms)",              "speed=50 amount=100 humanize=30" },
                    { "Style: subtle, just the edges (100 ms)",  "speed=100 amount=80 humanize=40" },
                    { "Vocal: backing vocals tight (15 ms)",     "speed=15 amount=100 humanize=10" },
                    { "Recording: low latency (20 ms)",          "speed=20 amount=100 humanize=0 mode=1" },
                    { "Style: tuned, but keeps your vibrato",    "speed=10 amount=100 held=30 vibrato=65" },
                    { "Style: quick runs stay natural",          "speed=20 amount=100 runs=70" },
                    { "Style: dead straight long notes",         "speed=20 amount=100 vibrato=-100" },
                    { "Vocal: doubles, a touch deeper",          "speed=15 amount=100 formant=-1.5" },
                    { "FX: deep voice, same notes",              "speed=20 formant=-5" },
                    { "FX: small voice, same notes",             "speed=20 formant=5" },
                    { "FX: octave down",                         "speed=20 transpose=-12" },
                    { "FX: octave up",                           "speed=20 transpose=12" },
                } },
                { "vocoder", {
                    { "Robot: classic",                          "carrier=0 octave=1 release=30 clarity=30" },
                    { "Robot: bright",                           "carrier=0 octave=1 formant=4 release=30 clarity=50" },
                    { "Chords: minor choir",                     "carrier=1 chord=1 octave=1 release=50 clarity=25" },
                    { "Chords: minor 7 (R&B)",                   "carrier=1 chord=2 octave=1 release=60 clarity=30" },
                    { "Chords: dark power chord",                "carrier=1 chord=4 octave=0 formant=-3 release=40 clarity=25" },
                    { "Chords: sus pad",                         "carrier=1 chord=3 octave=2 release=120 clarity=25" },
                    { "FX: whisper",                             "carrier=2 release=30 clarity=40" },
                } },
                { "konvolver", {
                    { "Vocal: booth (almost dry)",               "space=0 length=100 predelay=0 lowcut=200 highcut=12000 mix=12" },
                    { "Vocal: studio room",                      "space=1 length=100 predelay=10 lowcut=250 highcut=12000 mix=15" },
                    { "Vocal: plate",                            "space=2 length=100 predelay=25 lowcut=300 highcut=10000 mix=18" },
                    { "Vocal: hall (ballad)",                    "space=4 length=100 predelay=50 lowcut=300 highcut=9000 mix=20" },
                    { "Drums: room",                             "space=1 length=80 predelay=0 lowcut=150 highcut=14000 mix=20" },
                    { "Instruments: strings and keys, wood hall", "space=3 length=100 predelay=20 lowcut=150 highcut=12000 mix=25" },
                    { "Send: plate, 100% wet",                   "space=2 length=100 predelay=25 lowcut=300 highcut=10000 mix=100" },
                    { "FX: cathedral",                           "space=5 length=150 predelay=60 lowcut=250 highcut=9000 mix=40" },
                } },
                { "denoise", {
                    { "Vocal: light hiss",                       "mode=1 amount=40 floor=-10 smooth=60" },
                    { "Vocal: room noise",                       "mode=1 amount=60 floor=-15 smooth=50" },
                    { "Vocal: gentle, keep the air",             "mode=1 amount=25 floor=-6 smooth=70" },
                    { "Cleanup: phone recording",                "mode=1 amount=70 floor=-20 smooth=70" },
                    { "Cleanup: AC or fan (press Learn first)",  "mode=0 amount=80 floor=-25 smooth=50" },
                } },
                { "multiband", {
                    { "Master: gentle 3-band glue",              "x1=120 x2=4000 t1=-20 r1=2 t2=-20 r2=1.5 t3=-22 r3=2 att=20 rel=150" },
                    { "Master: tame harsh highs",                "x1=150 x2=5000 r1=1 r2=1 t3=-28 r3=3 att=5 rel=100" },
                    { "808 & Bass: control the lows",            "x1=150 x2=3000 t1=-24 r1=4 r2=1 r3=1 att=20 rel=120" },
                    { "Vocal: smooth, de-harsh",                 "x1=200 x2=3500 r1=1 t2=-22 r2=2 t3=-30 r3=3 att=5 rel=80" },
                    { "Drums: drum bus tight",                   "x1=100 x2=5000 t1=-22 r1=4 t2=-20 r2=3 t3=-22 r3=2 att=15 rel=100" },
                    { "Mix bus: beat punchy (50%)",              "t1=-24 r1=3 g1=1 t2=-24 r2=3 t3=-24 r3=3 g3=2 att=10 rel=100 mix=50" },
                } },
                { "ekualizer", {
                    { "Vocal: high pass and mud cut",            "b1=LC,90,0,0.71 b3=Bell,300,-3,1.2" },
                    { "Vocal: rap upfront",                      "b1=LC,100,0,0.71 b3=Bell,250,-3,1.0 b4=Bell,3500,3,1.0 b5=HS,10000,2,0.7" },
                    { "Vocal: R&B silky (dynamic 5 kHz)",        "b1=LC,80,0,0.71 b2=LS,200,-1.5,0.7 b4=Bell,5000,-1,2,-4,-30 b5=HS,12000,3,0.6" },
                    { "Vocal: nasal fix (1 kHz)",                "b1=LC,90,0,0.71 b3=Bell,1000,-3,2.0" },
                    { "Vocal: boxy fix (500 Hz)",                "b1=LC,90,0,0.71 b3=Bell,500,-3,1.5" },
                    { "Vocal: dynamic de-harsh (3.5 kHz)",       "b1=LC,80,0,0.71 b4=Bell,3500,0,2,-6,-30" },
                    { "Vocal: backing vocals thin and bright",   "b1=LC,250,0,0.71 b5=HS,8000,2,0.7" },
                    { "Drums: kick punch",                       "b1=LC,30,0,0.71 b2=Bell,60,3,1.2 b3=Bell,350,-4,1.5 b4=Bell,4000,3,1.5" },
                    { "Drums: snare crack",                      "b1=LC,100,0,0.71 b2=Bell,200,2,1.2 b3=Bell,800,-2,1.5 b4=Bell,5000,3,1.0" },
                    { "Drums: hi-hats clean",                    "b1=LC,400,0,0.71 b5=HS,10000,2,0.7" },
                    { "808 & Bass: sub focus",                   "b1=LC,25,0,0.71 b2=Bell,55,2,1.0 b3=Bell,300,-3,1.0 b6=HC,5000,0,0.71" },
                    { "Mix bus: beat, dip mids when loud",       "b4=Bell,2500,0,1.0,-4,-30" },
                    { "Mix bus: subtle smile",                   "b2=LS,80,1.5,0.7 b5=HS,12000,1.5,0.7" },
                    { "Master: clean low end (48 dB)",           "b1=LC,25,0,0.71 b1_slope=2 b3=Bell,250,-1,0.8" },
                    { "Master: air",                             "b5=HS,14000,1.5,0.7" },
                    { "Lo-fi: muffled",                          "b1=LC,200,0,0.71 b6=HC,4000,0,0.71" },
                } },
                { "synth", {
                    { "Piano: Dark Lo-Fi Keys",                  "mode=0 tone=22 detune=34 sub=30 cutoff=2600 res=6 fenv=12 attack=8 decay=900 sustain=22 release=480 drive=18 chorus=24 space=35 mono=0" },
                    { "Keys: Vintage Wurli",                     "mode=1 tone=64 detune=14 sub=18 cutoff=5400 res=14 fenv=30 attack=2 decay=880 sustain=32 release=280 drive=24 chorus=28 space=22 mono=0" },
                    { "Synth: Wide Detuned Saw",                 "mode=2 wave=2 tone=66 detune=76 sub=30 cutoff=5800 res=22 fenv=42 attack=10 decay=380 sustain=75 release=260 drive=18 chorus=50 space=28 mono=0" },
                    { "Pad: Dark Ambient Swell",                 "mode=3 wave=1 tone=36 detune=62 sub=45 cutoff=1800 res=16 fenv=28 attack=520 decay=1400 sustain=86 release=1600 drive=10 chorus=68 space=62 mono=0" },
                    { "Pluck: Melodic Mallet",                   "mode=4 wave=0 tone=62 detune=24 sub=12 cutoff=8200 res=12 fenv=48 attack=1 decay=360 sustain=8 release=420 drive=8 chorus=30 space=42 mono=0" },
                    { "808 & Bass: Punchy Sub",                  "mode=5 wave=0 tone=60 detune=0 sub=85 cutoff=1100 res=10 fenv=18 attack=1 decay=1100 sustain=35 release=180 drive=36 chorus=0 space=0 glide=40 mono=1" },
                } },
            };
            return lib;
        }

        int bandType (const String& t)
        {
            static const StringArray names { "LC", "LS", "Bell", "Notch", "HS", "HC" };
            return names.indexOf (t, true);
        }
    }

    const std::vector<Entry>& library (const String& pluginId)
    {
        static const std::vector<Entry> none;
        auto it = all().find (pluginId);
        return it != all().end() ? it->second : none;
    }

    StringArray keptParameters (const String& pluginId)
    {
        if (pluginId == "autotune") return { "key", "scale", "note0", "note1", "note2", "note3", "note4", "note5",
                                                "note6", "note7", "note8", "note9", "note10", "note11" };
        if (pluginId == "vocoder")  return { "root" };
        return {};
    }

    void resetToDefaults (KordProcessor& p)
    {
        auto keep = keptParameters (p.pluginId);
        for (auto* ap : p.getParameters())
            if (auto* rp = dynamic_cast<RangedAudioParameter*> (ap))
                if (! keep.contains (rp->getParameterID()))
                    rp->setValueNotifyingHost (rp->getDefaultValue());
    }

    StringArray apply (KordProcessor& p, const String& spec)
    {
        StringArray problems;
        resetToDefaults (p);

        auto set = [&] (const String& id, float v)
        {
            auto* x = p.param (id.toRawUTF8());
            if (x == nullptr) { problems.add ("unknown parameter " + id); return; }
            auto norm = x->convertTo0to1 (v);
            if (std::abs (x->convertFrom0to1 (norm) - v) > 0.02f * jmax (1.0f, std::abs (v)))
                problems.add (id + "=" + String (v) + " is outside its range");
            x->setValueNotifyingHost (norm);
        };

        for (auto& token : StringArray::fromTokens (spec, " ", {}))
        {
            if (token.isEmpty()) continue;
            auto id = token.upToFirstOccurrenceOf ("=", false, false);
            auto value = token.fromFirstOccurrenceOf ("=", false, false);
            if (id.isEmpty() || value.isEmpty()) { problems.add ("can't read " + token); continue; }

            // Ekualizer band: bN=Type,freq,gain,q[,dynamic,threshold]
            if (id.length() == 2 && id[0] == 'b' && value.containsChar (','))
            {
                auto f = StringArray::fromTokens (value, ",", {});
                auto t = bandType (f[0]);
                if (t < 0 || f.size() < 4) { problems.add ("bad band " + token); continue; }
                set (id + "_on", 1.0f);
                set (id + "_type", (float) t);
                set (id + "_freq", f[1].getFloatValue());
                set (id + "_gain", f[2].getFloatValue());
                set (id + "_q", f[3].getFloatValue());
                if (f.size() >= 6) { set (id + "_dyn", f[4].getFloatValue()); set (id + "_thr", f[5].getFloatValue()); }
                continue;
            }
            set (id, value.getFloatValue());
        }
        return problems;
    }

    bool applyByName (KordProcessor& p, const String& name)
    {
        for (auto& f : p.factoryPresets())
            if (f.first == name) { resetToDefaults (p); f.second (p); return true; }
        for (auto& e : library (p.pluginId))
            if (e.name == name) { apply (p, e.spec); return true; }
        return false;
    }

    const std::vector<VocalChain>& vocalChains()
    {
        static const std::vector<VocalChain> chains
        {
            { "Lead vocal: rap / trap", "Upfront and tuned fast: EQ, Autotune 10 ms, two compressors, de-esser, tape, air",
              { { "ekualizer", "Vocal: rap upfront" }, { "autotune", "Style: trap / melodic rap (10 ms)" },
                { "kompressor", "Vocal: fast catch (1176-style, 4:1)" }, { "deesser", "Vocal: rap, crisp but not harsh" },
                { "kompressor", "Vocal: smooth leveling (LA-2A-style)" }, { "saturator", "Vocal: subtle tape" },
                { "exciter", "Vocal: air (10 kHz)" } }, -24.0f, -22.0f, 0.0f },
            { "Lead vocal: melodic / R&B", "Smooth and silky: dynamic EQ, Autotune 50 ms, leveling, tube, air",
              { { "ekualizer", "Vocal: R&B silky (dynamic 5 kHz)" }, { "autotune", "Style: R&B natural (50 ms)" },
                { "kompressor", "Vocal: smooth leveling (LA-2A-style)" }, { "deesser", "Vocal: gentle" },
                { "saturator", "Vocal: tube presence (50%)" }, { "exciter", "Vocal: air (10 kHz)" } }, -18.0f, -22.0f, 0.0f },
            { "Lead vocal: pop", "Tight and bright: EQ, Autotune 25 ms, fast + slow compression, presence",
              { { "ekualizer", "Vocal: high pass and mud cut" }, { "autotune", "Style: pop, tight but natural (25 ms)" },
                { "kompressor", "Vocal: fast catch (1176-style, 4:1)" }, { "kompressor", "Vocal: smooth leveling (LA-2A-style)" },
                { "deesser", "Vocal: female (7.5 kHz)" }, { "exciter", "Vocal: presence (4 kHz)" } }, -18.0f, -24.0f, 0.0f },
            { "Lead vocal: hard tune", "The robotic tuned sound: EQ, Autotune 0 ms, fast compressor, de-esser, tape",
              { { "ekualizer", "Vocal: rap upfront" }, { "autotune", "Style: hard tune (robot, 0 ms)" },
                { "kompressor", "Vocal: fast catch (1176-style, 4:1)" }, { "deesser", "Vocal: heavy S sounds" },
                { "saturator", "Vocal: subtle tape" } }, -22.0f, -18.0f, 0.0f },
            { "Lead vocal: natural (no tuning)", "Untouched pitch: EQ, leveling, de-esser, subtle tape",
              { { "ekualizer", "Vocal: high pass and mud cut" }, { "kompressor", "Vocal: smooth leveling (LA-2A-style)" },
                { "deesser", "Vocal: gentle" }, { "saturator", "Vocal: subtle tape" } }, -20.0f, -100.0f, 0.0f },
            { "Doubles", "Sit behind the lead: thin and bright, tight tuning, squashed, wide, 6 dB down",
              { { "ekualizer", "Vocal: backing vocals thin and bright" }, { "autotune", "Vocal: backing vocals tight (15 ms)" },
                { "kompressor", "Vocal: backing vocals tucked" }, { "deesser", "Vocal: backing vocals, dull the esses" },
                { "imager", "Vocal: backing vocals wide" } }, -20.0f, -100.0f, -6.0f },
            { "Adlibs", "Hype and space: thin EQ, fast tuning, aggressive compression, bounce, more delay",
              { { "ekualizer", "Vocal: backing vocals thin and bright" }, { "autotune", "Style: trap / melodic rap (10 ms)" },
                { "kompressor", "Vocal: adlibs aggressive (8:1)" }, { "deesser", "Vocal: rap, crisp but not harsh" },
                { "autopan", "Vocal: adlibs bounce L/R (1/8)" } }, -18.0f, -14.0f, -4.0f },
            { "Adlibs: distorted / FX", "Gritty and thin: distortion, squashed, high-passed, lots of delay",
              { { "ekualizer", "Vocal: backing vocals thin and bright" }, { "distortion", "Vocal: distorted adlib (60%)" },
                { "kompressor", "Vocal: adlibs aggressive (8:1)" }, { "filter", "Vocal: thin out backing vocals" } }, -20.0f, -12.0f, -5.0f },
            { "Harmonies / backing vocals", "A soft wide pad: thin EQ, tight tuning, leveling, wide, more reverb",
              { { "ekualizer", "Vocal: backing vocals thin and bright" }, { "autotune", "Vocal: backing vocals tight (15 ms)" },
                { "kompressor", "Vocal: smooth leveling (LA-2A-style)" }, { "deesser", "Vocal: backing vocals, dull the esses" },
                { "imager", "Vocal: backing vocals wide" } }, -14.0f, -100.0f, -8.0f },
            { "Telephone / intro vocal", "Lo-fi radio voice for intros and bridges",
              { { "ekualizer", "Telephone" }, { "distortion", "Vocal: megaphone" }, { "kompressor", "Vocal: fast catch (1176-style, 4:1)" } },
              -100.0f, -20.0f, -2.0f },
            { "Vocal bus", "Glues all vocals together: bus compression, gentle de-harsh, light de-ess",
              { { "glue", "Vocal: vocal bus hold together" }, { "multiband", "Vocal: smooth, de-harsh" },
                { "deesser", "Vocal: gentle" } }, -100.0f, -100.0f, 0.0f },
        };
        return chains;
    }
}
