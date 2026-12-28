#include "analogpack/devices/re76/Re76Effect.h"

namespace analogpack {
std::vector<FactoryPreset> Re76Effect::factoryPresets() {
  return {
      {"Vocals", "Vocals gentle",
       {{"input", "-25.2 dB"}, {"output", "-15.8 dB"}, {"attack", "3.0"}, {"release", "5.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals dense",
       {{"input", "-17.4 dB"}, {"output", "-17.6 dB"}, {"attack", "6.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals fast release",
       {{"input", "-20.8 dB"}, {"output", "-17.2 dB"}, {"attack", "3.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals light tracking",
       {{"input", "-25.8 dB"}, {"output", "-16.2 dB"}, {"attack", "1.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals medium tracking",
       {{"input", "-23.8 dB"}, {"output", "-16.2 dB"}, {"attack", "3.0"}, {"release", "6.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals peak catcher",
       {{"input", "-23.6 dB"}, {"output", "-17.9 dB"}, {"attack", "6.0"}, {"release", "7.0"}, {"ratio", "8 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals hard parallel",
       {{"input", "-13.1 dB"}, {"output", "-19.9 dB"}, {"attack", "5.0"}, {"release", "7.0"}, {"ratio", "20 : 1"},
        {"meter", "GR"}, {"mix", "20 %"}},
       "Single channel: vocals, parallel | not for the master | starting point, adjust to the signal"},

      {"Bass", "Tight bass",
       {{"input", "-21.4 dB"}, {"output", "-16.6 dB"}, {"attack", "3.0"}, {"release", "5.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: bass guitar | not for the master | starting point, adjust to the signal"},

      {"Drums", "Drums breathing",
       {{"input", "-23.8 dB"}, {"output", "-16.7 dB"}, {"attack", "1.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}, {"link", "Gekoppelt"}},
       "Group/bus: drums | not for the master | starting point, adjust to the signal"},

      {"Drums", "Drums pumping parallel",
       {{"input", "-19.5 dB"}, {"output", "-13.5 dB"}, {"attack", "1.0"}, {"release", "7.0"}, {"ratio", "All"},
        {"meter", "GR"}, {"mix", "25 %"}, {"link", "Gekoppelt"}},
       "Group/bus: drums, parallel | not for the master | starting point, adjust to the signal"},

      {"Drums", "Drums parallel 8:1",
       {{"input", "-16.1 dB"}, {"output", "-18.9 dB"}, {"attack", "3.0"}, {"release", "7.0"}, {"ratio", "8 : 1"},
        {"meter", "GR"}, {"mix", "25 %"}, {"link", "Gekoppelt"}},
       "Group/bus: drums, parallel | not for the master | uncertain source | starting point, adjust to the signal"},

      {"Drums", "Drum loop fast",
       {{"input", "-30.0 dB"}, {"output", "-14.6 dB"}, {"attack", "3.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}, {"link", "Gekoppelt"}},
       "Single channel (stereo): drum loop | not for the master | starting point, adjust to the signal"},

      {"Overheads", "Overheads parallel",
       {{"input", "-16.0 dB"}, {"output", "-14.0 dB"}, {"attack", "3.0"}, {"release", "7.0"}, {"ratio", "All"},
        {"meter", "GR"}, {"mix", "20 %"}, {"link", "Gekoppelt"}},
       "Group/bus: overheads, parallel | not for the master | starting point, adjust to the signal"},

      {"Overheads", "Overheads tracking",
       {{"input", "-28.8 dB"}, {"output", "-15.2 dB"}, {"attack", "1.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}, {"link", "Gekoppelt"}},
       "Group/bus: overheads | not for the master | starting point, adjust to the signal"},

      {"Drum room", "Room in front of the kit",
       {{"input", "-25.1 dB"}, {"output", "-15.9 dB"}, {"attack", "3.0"}, {"release", "6.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: room mic in front of the kit | not for the master | starting point, adjust to the signal"},

      {"Drum room", "Room decay",
       {{"input", "-27.8 dB"}, {"output", "-15.2 dB"}, {"attack", "2.0"}, {"release", "5.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}, {"link", "Gekoppelt"}},
       "Group/bus: room mics | not for the master | starting point, adjust to the signal"},

      {"Kick", "Kick parallel",
       {{"input", "-22.0 dB"}, {"output", "-17.0 dB"}, {"attack", "3.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "25 %"}},
       "Single channel: kick, parallel | not for the master | starting point, adjust to the signal"},

      {"Snare", "Snare punchy",
       {{"input", "-20.1 dB"}, {"output", "-18.9 dB"}, {"attack", "3.0"}, {"release", "7.0"}, {"ratio", "12 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: snare | not for the master | uncertain source | starting point, adjust to the signal"},

      {"Guitar", "Guitar tracking",
       {{"input", "-24.7 dB"}, {"output", "-16.3 dB"}, {"attack", "4.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: guitar | not for the master | starting point, adjust to the signal"},

      {"Guitar", "Guitar stage 1 (before stage 2)",
       {{"input", "-22.0 dB"}, {"output", "-17.0 dB"}, {"attack", "3.0"}, {"release", "7.0"}, {"ratio", "4 : 1"},
        {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: guitar | not for the master | starting point, adjust to the signal"},

      {"Guitar", "Guitar stage 2 (after stage 1)",
       {{"input", "-24.0 dB"}, {"output", "-21.0 dB"}, {"ratio", "None"}, {"meter", "GR"}, {"mix", "100 %"}},
       "Single channel: guitar, tone only | not for the master | starting point, adjust to the signal"},
  };
}

}
