cmake_minimum_required(VERSION 3.22)

# Everyday builds target the Mac they're built on (fast). scripts/build-universal.sh passes
# -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" for a universal KORD.app (Apple Silicon + Intel).
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "${CMAKE_HOST_SYSTEM_PROCESSOR}" CACHE STRING "" FORCE)
endif()

project(Mixchive VERSION 0.2.2 LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJC OBJCXX)
    set(KORD_HOST_AU TRUE)    # Audio Units exist only on macOS
else()
    set(KORD_HOST_AU FALSE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_property(GLOBAL PROPERTY USE_FOLDERS YES)

set(TE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/tracktion_engine")
add_subdirectory("${TE_DIR}/modules/juce" juce EXCLUDE_FROM_ALL)
add_subdirectory("${TE_DIR}/modules" tracktion EXCLUDE_FROM_ALL)

set(MIXCHIVE_HOSTING_DEFS
    JUCE_PLUGINHOST_AU=$<BOOL:${KORD_HOST_AU}>
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_LADSPA=0
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    JUCE_DISPLAY_SPLASH_SCREEN=0)

#==============================================================================
# MixchiveScanner: separate helper process. Scans and stress-tests one plugin
# at a time, so a crashing or hanging plugin can never take Mixchive down.
juce_add_gui_app(MixchiveScanner
    PRODUCT_NAME "MixchiveScanner"
    BUNDLE_ID "local.mixchive.scanner"
    PLIST_TO_MERGE "<plist><dict><key>LSUIElement</key><true/></dict></plist>"
    PLUGINHOST_AU ${KORD_HOST_AU})

target_sources(MixchiveScanner PRIVATE Source/Scanner/ScannerMain.cpp)
target_include_directories(MixchiveScanner PRIVATE Source)
target_compile_definitions(MixchiveScanner PRIVATE ${MIXCHIVE_HOSTING_DEFS})
target_link_libraries(MixchiveScanner PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

#==============================================================================
# Mixchive: the app.
juce_add_gui_app(Mixchive
    PRODUCT_NAME "KORD"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/KORD-app-icon.png"
    BUNDLE_ID "local.mixchive.app"
    VERSION ${PROJECT_VERSION}
    DOCUMENT_EXTENSIONS kdp mixchive
    CAMERA_PERMISSION_ENABLED TRUE
    CAMERA_PERMISSION_TEXT "KORD films you singing for a Capture video, only when you switch the camera on there."
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "KORD records your vocals from your audio interface."
    PLUGINHOST_AU ${KORD_HOST_AU})

target_sources(Mixchive PRIVATE
    Source/App/Main.cpp
    Source/App/Theme.cpp
    Source/App/AppPaths.cpp
    Source/App/CrashJournal.cpp
    Source/App/PluginCatalog.cpp
    Source/App/ScanCoordinator.cpp
    Source/App/AcceptanceRunner.cpp
    Source/App/SessionController.cpp
    Source/App/SessionFeatures.cpp
    Source/App/SessionSections.cpp
    Source/App/FLPresetImport.cpp
    Source/App/GainStage.cpp
    Source/App/Loudness.cpp
    Source/App/MasterGuard.cpp
    Source/App/PitchEngine.cpp
    Source/App/PitchEditor.cpp
    Source/App/PianoSynth.cpp
    Source/App/PianoRollView.cpp
    Source/App/MainComponent.cpp
    Source/App/EditView.cpp
    Source/App/LyricsPanel.cpp
    Source/App/InputLevelCheck.cpp
    Source/App/VersionHistory.cpp
    Source/App/BeatSetup.cpp
    Source/App/ChannelStrip.cpp
    Source/App/MixView.cpp
    Source/App/MasterMeters.cpp
    Source/App/ThemeView.cpp
    Source/App/PluginBrowserView.cpp
    Source/App/AcceptanceView.cpp
    Source/App/AudioPreferences.cpp
    Source/App/AudioPrefsCommon.cpp
    Source/App/QrEncoder.cpp
    Source/App/PluginWindow.cpp
    Source/App/Booth.cpp
    Source/App/StartScreen.cpp
    Source/App/SpecialTools.cpp
    Source/App/SpecialToolsDsp.cpp
    Source/App/Reel.cpp
    Source/App/ReelWindow.cpp
    Source/App/TemplateManager.cpp
    Source/App/Psychoacoustics.cpp
    Source/App/PsychoacousticZoom.cpp
    Source/App/MixHistory.cpp
    Source/App/TimeMachine.cpp
    Source/App/AutomationShapes.cpp
    Source/App/TakeTools.cpp
    Source/App/VocalTools.cpp
    Source/App/StemImport.cpp
    Source/App/BounceWindow.cpp
    Source/App/MediaWindows.cpp
    Source/App/StemImportWindow.cpp
    Source/App/Rhymes.cpp
    Source/App/VocalSense.cpp
    Source/App/ListenShare.cpp
    Source/App/HelpCenter.cpp
    Source/Kord/KordPlugin.cpp
    Source/Kord/PresetLibrary.cpp
    Source/Kord/KordUI.cpp
    Source/Kord/Ekualizer.cpp
    Source/Kord/Dynamics.cpp
    Source/Kord/Color.cpp
    Source/Kord/Space.cpp
    Source/Kord/Analysis.cpp
    Source/Kord/Voice.cpp
    Source/Kord/Synth.cpp
    Source/Kord/AnalogPack.cpp
    Source/Tests/MixchiveTests.cpp)

# Analog DSP Pack: 14 circuit-modelled compressors and EQs. Source/Kord/AnalogPack.cpp makes KRD plugins of them.
add_subdirectory(external/analog-dsp-pack EXCLUDE_FROM_ALL)
target_link_libraries(Mixchive PRIVATE AnalogPack::AnalogPack)

# Local tools (Source/Local/): this machine's own build only. Release builds pass -DKORD_LOCAL_TOOLS=OFF.
option(KORD_LOCAL_TOOLS "Compile Source/Local/ (this machine's own extras)" ON)
if(KORD_LOCAL_TOOLS)
    file(GLOB KORD_LOCAL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/Local/*.cpp")
    list(FILTER KORD_LOCAL_SOURCES EXCLUDE REGEX "/\\._")   # macOS resource-fork files on the external drive
    if(KORD_LOCAL_SOURCES)
        target_sources(Mixchive PRIVATE ${KORD_LOCAL_SOURCES})
    endif()
endif()

# The parts that talk to the operating system directly.
if(APPLE)
    target_sources(Mixchive PRIVATE
        Source/App/AudioUnitInfo.mm
        Source/App/AudioPrefs.mm
        Source/App/TransportKeys.mm
        Source/App/QrCode.mm
        Source/App/VideoWriter.mm
        Source/App/Camera.mm)
else()
    target_sources(Mixchive PRIVATE Source/App/PlatformWindows.cpp Source/App/VideoWriterWindows.cpp)
endif()

target_include_directories(Mixchive PRIVATE Source)
set_source_files_properties(Source/App/Main.cpp PROPERTIES COMPILE_DEFINITIONS "KORD_VERSION=\"${PROJECT_VERSION}\"")
target_compile_definitions(Mixchive PRIVATE
    ${MIXCHIVE_HOSTING_DEFS}
    TRACKTION_ENABLE_TIMESTRETCH_SOUNDTOUCH=1)

# The boot screen's logo, compiled into the app (KordAssets::KORDicon_png).
juce_add_binary_data(KordAssets HEADER_NAME KordAssets.h NAMESPACE KordAssets SOURCES Resources/KORD-icon.png)

target_link_libraries(Mixchive PRIVATE
    KordAssets
    tracktion::tracktion_core
    tracktion::tracktion_engine
    tracktion::tracktion_graph
    juce::juce_dsp
    juce::juce_audio_devices
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

if(APPLE)
    target_link_libraries(Mixchive PRIVATE
        "-framework AudioToolbox"
        "-framework IOKit"
        "-framework CoreAudio"
        "-framework CoreImage"
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework CoreVideo")
    target_compile_options(Mixchive PRIVATE -fno-aligned-allocation)
    target_compile_options(MixchiveScanner PRIVATE -fno-aligned-allocation)
endif()

if(MSVC)
    # Big source files (tests, the edit view) need more sections than MSVC allows by default.
    target_compile_options(Mixchive PRIVATE /bigobj /utf-8 /Zi)
    target_link_options(Mixchive PRIVATE /DEBUG /OPT:REF /OPT:ICF)   # a .pdb, so crash stacks show function names
    target_compile_options(MixchiveScanner PRIVATE /utf-8)
    # Reels: Windows' own video encoder, loaded only when it's used (Windows "N" editions come without it).
    target_link_libraries(Mixchive PRIVATE mfplat mfreadwrite mfuuid ole32 delayimp)
    target_link_options(Mixchive PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll)
endif()

# Windows: ASIO (low-latency drivers like Focusrite's) needs Steinberg's ASIO SDK.
# Pass -DKORD_ASIO_SDK=<folder with common/iasiodrv.h> to turn it on.
if(WIN32 AND KORD_ASIO_SDK)
    target_compile_definitions(Mixchive PRIVATE JUCE_ASIO=1)
    target_include_directories(Mixchive PRIVATE "${KORD_ASIO_SDK}/common")
endif()

# Linux: enable JACK (including PipeWire's JACK layer) alongside ALSA when libjack dev headers are installed.
if(UNIX AND NOT APPLE)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(KORD_JACK QUIET jack)
        if(KORD_JACK_FOUND)
            target_compile_definitions(Mixchive PRIVATE JUCE_JACK=1)
        endif()
    endif()
endif()

add_dependencies(Mixchive MixchiveScanner)

if(WIN32)
    # Windows: everything sits next to KORD.exe (the scanner, and the rhyme dictionary in Resources\).
    add_custom_command(TARGET Mixchive POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:MixchiveScanner>" "$<TARGET_FILE_DIR:Mixchive>/MixchiveScanner.exe"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Mixchive>/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/cmudict.dict" "$<TARGET_FILE_DIR:Mixchive>/Resources/cmudict.dict"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/common-words.txt" "$<TARGET_FILE_DIR:Mixchive>/Resources/common-words.txt"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/LICENSE" "$<TARGET_FILE_DIR:Mixchive>/Resources/cmudict-LICENSE.txt"
        VERBATIM)
endif()

if(UNIX AND NOT APPLE)
    # Linux: sit the scanner and rhyme dictionary next to the KORD executable.
    add_custom_command(TARGET Mixchive POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:MixchiveScanner>" "$<TARGET_FILE_DIR:Mixchive>/MixchiveScanner"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Mixchive>/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/cmudict.dict" "$<TARGET_FILE_DIR:Mixchive>/Resources/cmudict.dict"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/common-words.txt" "$<TARGET_FILE_DIR:Mixchive>/Resources/common-words.txt"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/LICENSE" "$<TARGET_FILE_DIR:Mixchive>/Resources/cmudict-LICENSE.txt"
        VERBATIM)
endif()

if(APPLE)
# Ship the scanner inside the app bundle: KORD.app/Contents/Helpers/
add_custom_command(TARGET Mixchive POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:Mixchive>/Helpers"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "$<TARGET_BUNDLE_DIR:MixchiveScanner>"
            "$<TARGET_BUNDLE_CONTENT_DIR:Mixchive>/Helpers/MixchiveScanner.app"
    VERBATIM)

# Bundle the MP3 encoder if it has been built (scripts/build-lame.sh)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/lame/bin/lame")
    add_custom_command(TARGET Mixchive POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/lame/bin/lame"
                "$<TARGET_BUNDLE_CONTENT_DIR:Mixchive>/Helpers/lame"
        VERBATIM)
endif()

# Bundle the rhyme dictionary if it's there (external/cmudict/cmudict.dict, CMU Pronouncing Dictionary)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/cmudict.dict")
    add_custom_command(TARGET Mixchive POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:Mixchive>/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/cmudict.dict"
                "$<TARGET_BUNDLE_CONTENT_DIR:Mixchive>/Resources/cmudict.dict"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/common-words.txt"
                "$<TARGET_BUNDLE_CONTENT_DIR:Mixchive>/Resources/common-words.txt"
        COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_CURRENT_SOURCE_DIR}/external/cmudict/LICENSE"
                "$<TARGET_BUNDLE_CONTENT_DIR:Mixchive>/Resources/cmudict-LICENSE.txt"
        VERBATIM)
endif()

# Last, once everything is in the bundle: sign it, or macOS refuses KORD the microphone.
add_custom_command(TARGET Mixchive POST_BUILD
    COMMAND /bin/bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/sign-app.sh" "$<TARGET_BUNDLE_DIR:Mixchive>"
    VERBATIM)

endif()   # APPLE

#==============================================================================
enable_testing()
add_test(NAME mixchive_unit_tests COMMAND $<TARGET_FILE:Mixchive> --run-tests)
