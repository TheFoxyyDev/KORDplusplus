#include "analogpack/devices/re78/Re78Effect.h"

namespace analogpack {
namespace {
using Values = std::vector<std::pair<const char*, const char*>>;

Values values(const char* in, const char* out, const char* attack, const char* release, const char* ratio, bool all,
              const char* mix) {
  return {{"input_a", in},   {"output_a", out},      {"input_b", in},  {"output_b", out},
          {"attack", attack}, {"release", release},  {"ratio", ratio}, {"all", all ? "All" : "Off"},
          {"stereo", "Stereo"}, {"meter", "GR"},     {"peak", "Avg"},  {"power", "On"},
          {"mix", mix}};
}

}

std::vector<FactoryPreset> Re78Effect::factoryPresets() {
  return {
      {"Vocals", "Vocals gentle", values("-23.4 dB", "-14.5 dB", "2.3", "4.7", "4:1", false, "100 %"),
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals dense", values("-15.1 dB", "-16.7 dB", "5.8", "7.0", "4:1", false, "100 %"),
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals fast release", values("-18.0 dB", "-16.9 dB", "2.3", "7.0", "4:1", false, "100 %"),
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals light tracking", values("-23.4 dB", "-15.5 dB", "0.0", "7.0", "4:1", false, "100 %"),
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals heavy", values("-22.0 dB", "-14.9 dB", "2.3", "5.8", "4:1", false, "100 %"),
       "Single channel: vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals peak catcher", values("-21.2 dB", "-17.1 dB", "5.8", "7.0", "8:1", false, "100 %"),
       "Single channel: vocals, before further compression | not for the master | starting point"},

      {"Vocals", "Vocals parallel limited", values("-11.5 dB", "-18.3 dB", "4.7", "7.0", "20:1", false, "20 %"),
       "Single channel: vocals, parallel | not for the master | starting point, adjust to the signal"},

      {"Bass", "Tight bass", values("-19.5 dB", "-15.3 dB", "2.3", "4.7", "4:1", false, "100 %"),
       "Single channel: bass guitar | not for the master | starting point, adjust to the signal"},

      {"Drums", "Overheads parallel", values("-12.4 dB", "-14.5 dB", "2.3", "7.0", "20:1", true, "20 %"),
       "Stereo group: overheads, parallel | not for the master | adjust starting point"},

      {"Drums", "Overheads catch peaks", values("-26.8 dB", "-14.1 dB", "0.0", "7.0", "4:1", false, "100 %"),
       "Stereo group: overheads, tracking | not for the master | adjust starting point"},

      {"Drums", "Drum group lively", values("-21.1 dB", "-16.2 dB", "0.0", "7.0", "4:1", false, "100 %"),
       "Stereo group: drums | not for the master | starting point, adjust to the signal"},

      {"Drums", "Drums parallel pumping", values("-15.5 dB", "-14.4 dB", "0.0", "7.0", "20:1", true, "25 %"),
       "Stereo group: drums, parallel | not for the master | adjust starting point"},

      {"Drums", "Drums parallel dense", values("-13.4 dB", "-18.4 dB", "2.3", "7.0", "8:1", false, "25 %"),
       "Stereo group: drums, parallel | uncertain source | not for the master"},

      {"Drums", "Drum loop fast release", values("-14.0 dB", "-17.8 dB", "2.3", "7.0", "4:1", false, "100 %"),
       "Stereo: drum loop | not for the master | starting point, adjust to the signal"},

      {"Drums", "Kick parallel", values("-19.3 dB", "-16.5 dB", "2.3", "7.0", "4:1", false, "25 %"),
       "Single channel: kick, parallel | not for the master | starting point, adjust to the signal"},

      {"Drums", "Snare tight", values("-17.9 dB", "-17.9 dB", "2.3", "7.0", "12:1", false, "100 %"),
       "Single channel: snare | uncertain source | not for the master | adjust starting point"},

      {"Drums", "Front room squeezed", values("-23.3 dB", "-14.6 dB", "2.3", "5.8", "4:1", false, "100 %"),
       "Single channel: front room mic | not for the master | adjust starting point"},

      {"Drums", "Room light", values("-26.1 dB", "-13.8 dB", "1.2", "4.7", "4:1", false, "100 %"),
       "Stereo group: room mics | not for the master | starting point, adjust to the signal"},

      {"Guitar", "Guitar straight", values("-22.3 dB", "-15.5 dB", "3.5", "7.0", "4:1", false, "100 %"),
       "Single channel: guitar | not for the master | starting point, adjust to the signal"},
  };
}

}
