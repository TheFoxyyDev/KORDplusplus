#pragma once

#include "Views.h"

namespace mixchive
{
    // The right side of the MASTER page: loudness (LUFS) and true peak with a one-minute graph,
    // the clip guard (safety limiter), reference A/B at matched loudness, and export checks
    // for Spotify, Apple Music, YouTube and SoundCloud.
    class MasterMeters : public juce::Component
    {
    public:
        explicit MasterMeters (AppContext&);
        ~MasterMeters() override;
        void resized() override;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
