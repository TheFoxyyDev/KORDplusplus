#include "analogpack/devices/tubeeq/TubeEqEffect.h"

namespace analogpack {
namespace {
using Values = std::vector<std::pair<const char*, const char*>>;

Values plate(const char* lowFreq, const char* lowBoost, const char* lowAtten, const char* highFreq,
             const char* highBoost, const char* bandwidth, const char* attenFreq, const char* highAtten) {
  return {{"lowFreq", lowFreq},     {"lowBoost", lowBoost},   {"lowAtten", lowAtten},
          {"highFreq", highFreq},   {"highBoost", highBoost}, {"bandwidth", bandwidth},
          {"highAttenFreq", attenFreq}, {"highAtten", highAtten}, {"eqIn", "On"}};
}

}

std::vector<FactoryPreset> TubeEqEffect::factoryPresets() {
  return {
      {"Vocals", "Vocals body and sheen",
       plate("100 Hz", "1.5", "0.0", "12 kHz", "2.0", "7.0", "10 kHz", "0.0"),
       "Single channel: lead vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals air",
       plate("60 Hz", "0.0", "0.0", "12 kHz", "2.5", "7.0", "10 kHz", "0.0"),
       "Single channel: lead vocals | not for the master | starting point, weakly sourced"},

      {"Vocals", "Vocals lean and open",
       plate("100 Hz", "0.0", "1.5", "8 kHz", "2.0", "10.0", "10 kHz", "1.0"),
       "Single channel: vocals after compression | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocals wide top",
       plate("100 Hz", "1.5", "0.0", "16 kHz", "3.0", "8.0", "10 kHz", "0.0"),
       "Single channel: lead vocals | not for the master | starting point, adjust to the signal"},

      {"Vocals", "Vocal group forward",
       plate("60 Hz", "0.0", "0.0", "8 kHz", "1.5", "7.0", "10 kHz", "0.0"),
       "Group: vocal bus | not for the master | starting point, weakly sourced"},

      {"Vocals", "Air chain 1 before compressor",
       plate("100 Hz", "0.0", "6.0", "10 kHz", "6.0", "7.0", "10 kHz", "0.0"),
       "Vocal aux, two instances: part 1 before the compressor | not for the master | starting point"},

      {"Vocals", "Air chain 2 after compressor",
       plate("100 Hz", "6.0", "0.0", "10 kHz", "0.0", "5.0", "10 kHz", "0.0"),
       "Vocal aux, two instances: part 2 after the compressor | not for the master | starting point"},

      {"Drums", "Snare gentle",
       plate("100 Hz", "2.0", "1.0", "8 kHz", "3.0", "5.0", "10 kHz", "0.0"),
       "Single channel: snare | not for the master | starting point, weakly sourced"},

      {"Drums", "Snare body and bite",
       plate("100 Hz", "3.0", "1.5", "8 kHz", "3.0", "5.0", "10 kHz", "0.0"),
       "Single channel: snare | not for the master | starting point, adjust to the signal"},

      {"Drums", "Kick depth and click",
       plate("60 Hz", "4.0", "2.0", "5 kHz", "2.0", "5.0", "10 kHz", "0.0"),
       "Single channel: kick | not for the master | starting point, adjust to the signal"},

      {"Drums", "Drum loop low-end trick",
       plate("60 Hz", "5.5", "2.8", "10 kHz", "0.0", "5.0", "10 kHz", "0.0"),
       "Single channel: drum loop, mono | not for the master | starting point, adjust to the signal"},

      {"Bass", "Bass full and lean",
       plate("100 Hz", "4.0", "4.2", "3 kHz", "2.0", "6.0", "10 kHz", "0.0"),
       "Single channel: bass guitar | not for the master | starting point, adjust to the signal"},

      {"Piano", "Piano shimmer",
       plate("60 Hz", "0.0", "0.0", "10 kHz", "2.5", "7.0", "10 kHz", "0.0"),
       "Single channel: piano | not for the master | starting point, weakly sourced"},

      {"Mix and bus", "Group gentle",
       plate("100 Hz", "1.8", "0.0", "8 kHz", "2.8", "7.0", "10 kHz", "0.0"),
       "Stereo group or mix bus, after compression | also for the master | starting point"},

      {"Mix and bus", "Mix sheen",
       plate("60 Hz", "1.0", "0.0", "12 kHz", "1.5", "7.0", "10 kHz", "0.0"),
       "Stereo mix | also for the master | starting point, weakly sourced"},

      {"Mix and bus", "Mix punch",
       plate("60 Hz", "1.5", "1.0", "8 kHz", "2.0", "7.0", "10 kHz", "0.0"),
       "Stereo mix | also for the master | starting point, weakly sourced"},

      {"Mix and bus", "Mastering open",
       plate("100 Hz", "2.5", "0.0", "8 kHz", "4.3", "3.0", "10 kHz", "0.0"),
       "Stereo mix, at the end of the chain | also for the master | starting point, adjust to the signal"},

      {"Mix and bus", "Mid sheen",
       plate("60 Hz", "2.0", "2.0", "12 kHz", "3.0", "7.0", "10 kHz", "0.0"),
       "Stereo mix, mid only (M/S before and after) | also for the master | starting point"},

      {"Coloration", "Tube only",
       plate("60 Hz", "0.0", "0.0", "10 kHz", "0.0", "5.0", "10 kHz", "0.0"),
       "Single channel or mix: no EQ, tube only | also for the master | starting point"},
  };
}

}
