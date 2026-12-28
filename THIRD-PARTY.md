# What KORD is built on

| Part | Made by | Licence used here |
|---|---|---|
| [Tracktion Engine](https://github.com/Tracktion/tracktion_engine) 3.2.0, changed by `scripts/patches` | Tracktion Software Corporation | GPL, version 3 or later |
| [JUCE](https://github.com/juce-framework/JUCE) 8 | Raw Material Software Limited | AGPL, version 3 |
| Analog DSP Pack 1.0, in `external/analog-dsp-pack`: the circuit-modelled compressors and EQs | [becauseofreasons](https://github.com/becauseofreasons) | GPL, version 3 |
| [CMU Pronouncing Dictionary](http://www.speech.cs.cmu.edu/cgi-bin/cmudict) | Carnegie Mellon University | BSD, see `external/cmudict/LICENSE` |
| [LAME](https://lame.sourceforge.io) 3.100, optional, for MP3 export (not in the downloads) | The LAME Project | LGPL |

Tracktion Engine and JUCE include smaller libraries of their own. They are listed in the README of
Tracktion Engine and the LICENSE.md of JUCE, which `scripts/build.sh` fetches with the code.

KORD isn't made or endorsed by any of them. VST is a trademark of Steinberg Media Technologies GmbH.
