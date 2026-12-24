#pragma once

#include "Views.h"

namespace mixchive
{
    // Opens (or brings to front) the manual pitch editor for an audio clip.
    void openPitchEditor (AppContext&, te::Clip&);
    void closeAllPitchEditors();
}
