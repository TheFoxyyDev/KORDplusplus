#pragma once

#include "Views.h"

namespace mixchive
{
    // Psychoacoustic Zoom: opens a window that shows how an audio clip is *perceived* over time
    // (loudness, transient sharpness, brightness, density, apparent distance, stereo width,
    // vocal prominence, harshness), zoomable down to single syllables. Harsher-than-usual passages
    // are marked red even where the peak level stays the same.
    void openPsychoacousticZoom (AppContext&, te::Clip&);
    void openPsychoacousticZoomForMaster (AppContext&);   // the whole song as you hear it (rendered through the master)
    void closeAllPsychoacousticZooms();
}
