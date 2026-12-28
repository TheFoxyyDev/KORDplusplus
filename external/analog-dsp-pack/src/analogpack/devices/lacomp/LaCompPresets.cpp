#include "analogpack/devices/lacomp/LaCompEffect.h"

namespace analogpack {
std::vector<FactoryPreset> LaCompEffect::factoryPresets() {
  return {
      {"Vocals", "Vocals light",
       {{"peakReduction", "39"}, {"gain", "57"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: vocals, light | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals tracking",
       {{"peakReduction", "48"}, {"gain", "62"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: vocals while tracking | not for the master | starting point"},

      {"Vocals", "Vocals firm",
       {{"peakReduction", "51"}, {"gain", "64"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: lead vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals heavy",
       {{"peakReduction", "66"}, {"gain", "74"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: thin or harsh voice | not for the master | starting point"},

      {"Vocals", "Vocals after limiter",
       {{"peakReduction", "39"}, {"gain", "57"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: vocals after a fast limiter, remaining dynamics | not for the master | starting point"},

      {"Bass", "Bass smooth",
       {{"peakReduction", "48"}, {"gain", "62"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: electric bass | not for the master | starting point, hot input: less peak reduction"},

      {"Guitar", "Guitar even",
       {{"peakReduction", "55"}, {"gain", "66"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: melody or arpeggio guitar | not for the master | starting point"},

      {"Guitar", "Acoustic mild",
       {{"peakReduction", "35"}, {"gain", "55"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: acoustic guitar or bass | not for the master | starting point"},

      {"Drums", "Drums room",
       {{"peakReduction", "46"}, {"gain", "61"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel: drum track, brings out room and body | not for the master | starting point"},

      {"Drums", "Kick parallel",
       {{"peakReduction", "59"}, {"gain", "69"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "20 %"}},
       "Single channel: kick or drums, 20 % parallel | not for the master | starting point"},

      {"Bus and reverb", "Reverb thicken",
       {{"peakReduction", "48"}, {"gain", "62"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Reverb return (aux) | not for the master | starting point, adjust to the signal"},

      {"Bus and reverb", "Bass group",
       {{"peakReduction", "46"}, {"gain", "61"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Group: bass bus | not for the master | starting point, adjust to the signal"},

      {"Bus and reverb", "Stereo bus gentle",
       {{"peakReduction", "35"}, {"gain", "55"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"link", "On"},
        {"mix", "100 %"}},
       "Stereo bus, linked | also for the master, check the stereo image | starting point"},

      {"Coloration", "Color only",
       {{"peakReduction", "0"}, {"gain", "50"}, {"limit", "Compress"}, {"meter", "Gain Reduction"}, {"mix", "100 %"}},
       "Single channel, e.g. electric guitar: no gain reduction | not for the master | starting point"},
  };
}

}
