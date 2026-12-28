#pragma once
// Analog DSP Pack - public interface. This is the only header a host needs.
//
//   auto dev = analogpack::create("re76");
//   dev->prepare(sampleRate, maxBlock);              // allocates: never on the audio thread
//   dev->process(channels, 2, frames);               // in place, realtime safe
//   dev->set(0, 0.7f);                               // normalised 0..1, any thread
//   dev->text(0, 0.7f);                              // "-12.0 dB", message thread
//
// Threads: prepare() and reset() while audio is stopped (or from the audio thread for reset()). process() on the audio
// thread: no allocation, no locks, no I/O. set()/get()/gainReductionDb() from any thread. Everything that returns
// a string or a vector allocates: message thread only.

#include <memory>
#include <string>
#include <vector>

namespace analogpack {

struct Param {
  std::string id;     // stable, use it for saved sessions; [a-zA-Z0-9_]
  std::string name;   // full name: "High mids - frequency"
  std::string label;  // short name for a knob: "HMF Freq"
  std::string unit;
  float def = 0.0f;   // normalised default
  int steps = 0;      // 0 = continuous, 2 = switch, n = n positions evenly spread over 0..1
  bool bipolar = false;    // zero sits in the middle (EQ gain)
  bool display = false;    // only changes what a meter shows, never the sound
  bool isMix = false;      // the device's own dry/wet, already latency compensated
};

struct Preset {
  std::string group, name, note;
  std::vector<float> values;  // normalised, one per parameter
};

class Device {
public:
  virtual ~Device() = default;

  virtual const std::string& id() const = 0;
  virtual const std::string& name() const = 0;

  virtual void prepare(double sampleRate, int maxBlockFrames) = 0;
  virtual void reset() = 0;
  // In place, 1 or 2 channels, any number of frames. sidechain: optional key input with the same number of channels.
  virtual void process(float* const* channels, int numChannels, int frames,
                       const float* const* sidechain = nullptr) = 0;
  virtual int latencySamples() const = 0;  // valid after prepare(), constant until the next prepare()
  virtual double tailSeconds() const = 0;
  virtual bool hasSidechain() const = 0;

  const std::vector<Param>& params() const { return params_; }
  int indexOf(const std::string& paramId) const;  // -1 = unknown
  virtual void set(int param, float normalised) = 0;
  virtual float get(int param) const = 0;
  virtual std::string text(int param, float normalised) const = 0;
  // Text back to a normalised value. Accepts what text() prints and plain numbers in the same unit. false = no match.
  bool parse(int param, const std::string& text, float& normalised) const;

  std::vector<Preset> presets() const;  // may be empty

  virtual bool hasGainReduction() const = 0;
  virtual float gainReductionDb() const = 0;  // >= 0, the louder of both channels

  // Magnitude response in dB at the current settings, without saturation. false = the device has no curve.
  virtual bool response(const double* hz, double* db, int count) const = 0;

protected:
  struct TextPreset {
    std::string group, name, note;
    std::vector<std::pair<std::string, std::string>> values;
  };
  virtual std::vector<TextPreset> textPresets() const { return {}; }
  std::vector<Param> params_;
};

struct DeviceInfo {
  std::string id;           // "re76"
  std::string name;         // "RE76"
  std::string category;     // "Dynamics" or "EQ"
  std::string description;  // one line for a browser
};

const std::vector<DeviceInfo>& devices();
std::unique_ptr<Device> create(const std::string& id);  // nullptr = unknown id

}  // namespace analogpack
