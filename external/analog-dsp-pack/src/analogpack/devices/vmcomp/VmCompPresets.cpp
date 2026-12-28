#include "analogpack/devices/vmcomp/VmCompEffect.h"

namespace analogpack {
std::vector<FactoryPreset> VmCompEffect::factoryPresets() {
  return {
      {"Vocals", "Lead vocal tracking",
       {{"input", "-6.0 dB"}, {"vernier", "-1.7 dB"}, {"output", "-11.2 dB"}, {"ratio", "4 : 1"}, {"attack", "4.9"},
        {"release", "5.9"}, {"mix", "100 %"}},
       "Single channel: lead vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Lead vocal fast release",
       {{"input", "-4.0 dB"}, {"vernier", "-1.8 dB"}, {"output", "-12.0 dB"}, {"ratio", "4 : 1"}, {"attack", "4.9"},
        {"release", "6.6"}, {"mix", "100 %"}},
       "Single channel: lead vocal, stereo linked | not for the master | starting point"},

      {"Vocals", "Choir together",
       {{"input", "-6.0 dB"}, {"vernier", "-0.2 dB"}, {"output", "-11.6 dB"}, {"ratio", "4 : 1"}, {"attack", "3.4"},
        {"release", "5.2"}, {"mix", "100 %"}},
       "Group: several voices together | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocal bite parallel",
       {{"input", "0.0 dB"}, {"vernier", "0.0 dB"}, {"output", "-13.8 dB"}, {"ratio", "8 : 1"}, {"attack", "6.9"},
        {"release", "6.6"}, {"mix", "15 %"}},
       "Single channel: lead vocal in parallel | not for the master | needs a strong signal"},

      {"Vocals", "Vocal aggressive",
       {{"input", "0.0 dB"}, {"vernier", "0.0 dB"}, {"output", "-14.1 dB"}, {"ratio", "12 : 1"}, {"attack", "7.0"},
        {"release", "7.0"}, {"mix", "100 %"}},
       "Single channel: loud vocal, audibly distorted | not for the master | strong signal"},

      {"Drums", "Kick and snare parallel",
       {{"input", "0.0 dB"}, {"vernier", "0.0 dB"}, {"output", "-13.8 dB"}, {"ratio", "8 : 1"}, {"attack", "5.6"},
        {"release", "6.6"}, {"mix", "20 %"}},
       "Kick and snare, single or group, in parallel | not for the master | strong signal"},

      {"Drums", "Drum loop crushed",
       {{"input", "0.0 dB"}, {"vernier", "0.0 dB"}, {"output", "-14.1 dB"}, {"ratio", "12 : 1"}, {"attack", "7.0"},
        {"release", "7.0"}, {"mix", "100 %"}},
       "Single channel: drum loop, heavily colored | not for the master | needs a strong signal"},

      {"Bass", "Bass rough",
       {{"input", "0.0 dB"}, {"vernier", "0.0 dB"}, {"output", "-14.1 dB"}, {"ratio", "8 : 1"}, {"attack", "7.0"},
        {"release", "7.0"}, {"mix", "100 %"}},
       "Single channel: bass, rough from fast gain control | not for the master | strong signal"},

      {"Groups and bus", "Rhythm section parallel",
       {{"input", "0.0 dB"}, {"vernier", "0.0 dB"}, {"output", "-13.4 dB"}, {"ratio", "4 : 1"}, {"attack", "4.2"},
        {"release", "5.9"}, {"mix", "25 %"}, {"link", "Gekoppelt"}},
       "Group: drums, bass, percussion in parallel, linked | not for the master | strong signal"},

      {"Groups and bus", "Bus glue",
       {{"input", "-12.0 dB"}, {"vernier", "0.0 dB"}, {"output", "-8.1 dB"}, {"ratio", "2 : 1"}, {"attack", "3.4"},
        {"release", "5.4"}, {"mix", "100 %"}, {"link", "Gekoppelt"}},
       "Group or bus, linked | master only with care | starting point, adjust to the signal"},

      {"Leveling", "Leveling strong 2:1",
       {{"input", "-4.0 dB"}, {"vernier", "-1.0 dB"}, {"output", "-11.8 dB"}, {"ratio", "2 : 1"}, {"attack", "3.4"},
        {"release", "4.9"}, {"mix", "100 %"}},
       "Single channel or group: audibly working leveling | not for the master | starting point"},

      {"Leveling", "Leveling light 2:1",
       {{"input", "-8.0 dB"}, {"vernier", "-1.5 dB"}, {"output", "-9.5 dB"}, {"ratio", "2 : 1"}, {"attack", "3.4"},
        {"release", "5.2"}, {"mix", "100 %"}},
       "Single channel or group: gentle leveling | not for the master | starting point"},

      {"Leveling", "Leveling 4:1",
       {{"input", "-6.0 dB"}, {"vernier", "-1.8 dB"}, {"output", "-11.2 dB"}, {"ratio", "4 : 1"}, {"attack", "4.9"},
        {"release", "5.5"}, {"mix", "100 %"}},
       "Single channel or group: leveling | not for the master | starting point, adjust to the signal"},

      {"Coloration", "Tube tone without compression",
       {{"input", "-24.0 dB"}, {"vernier", "0.0 dB"}, {"output", "-0.2 dB"}, {"ratio", "4 : 1"}, {"attack", "Off"},
        {"release", "4.0"}, {"mix", "100 %"}},
       "Single channel, group or master: color only, no compression | more input = more color"},
  };
}

}
