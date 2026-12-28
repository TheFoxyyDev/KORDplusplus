// Public interface: wraps the seven outboard devices and the seven console EQ kernels behind one class.

#include "analogpack/AnalogPack.h"

#include "analogpack/core/Denormals.h"
#include "analogpack/devices/compgate3630/Comp3630Effect.h"
#include "analogpack/devices/lacomp/LaCompEffect.h"
#include "analogpack/devices/re76/Re76Effect.h"
#include "analogpack/devices/re78/Re78Effect.h"
#include "analogpack/devices/tubeeq/TubeEqEffect.h"
#include "analogpack/devices/vmcomp/VmCompEffect.h"
#include "analogpack/devices/vmlimit/VmLimitEffect.h"
#include "analogpack/eq/EqModel.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <utility>

namespace analogpack {
namespace channeleq {
const Model& classA73Model();
const Model& classA81Model();
const Model& consoleE02Model();
const Model& consoleE242Model();
const Model& consoleG292Model();
const Model& discrete550Model();
const Model& console32Model();
}  // namespace channeleq

namespace {

float snapTo(int steps, float v) {
  v = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
  if (steps < 2) return v;
  const float last = static_cast<float>(steps - 1);
  return std::round(v * last) / last;
}

void removeInvalid(float* const* ch, int channels, int frames) {
  for (int c = 0; c < channels; ++c)
    for (int i = 0; i < frames; ++i)
      if (!std::isfinite(ch[c][i])) ch[c][i] = 0.0f;
}

// ---------------------------------------------------------------- compressors, limiters, tube EQ

std::string shortName(std::string name) {
  static const std::pair<const char*, const char*> words[] = {
      {"frequency", "freq"}, {"Gate threshold", "Gate thr"}, {"balance", "bal"}, {"Sidechain highs", "SC highs"},
      {"High cut freq", "Cut freq"}, {"Peak Reduction", "Peak red."}};
  for (const auto& [from, to] : words)
    if (const std::size_t at = name.find(from); at != std::string::npos) name.replace(at, std::string(from).size(), to);
  return name;
}

using PresetList = std::vector<FactoryPreset> (*)();

template <class Effect>
class OutboardDevice final : public Device {
public:
  OutboardDevice(std::string id, std::string name, PresetList presetList)
      : effect_({id, name}), probe_({id, name}), id_(std::move(id)), name_(std::move(name)), presetList_(presetList) {
    for (int i = 0; i < effect_.parameterCount(); ++i) {
      const ParameterInfo p = effect_.parameterInfo(i);
      Param out{p.id, p.name, shortName(p.name), p.unit, p.defaultValue, p.steps};
      out.display = p.id == "meter" || p.id == "monitor";
      out.isMix = p.id == "mix";
      params_.push_back(std::move(out));
    }
    for (int i = 0; i < effect_.meterCount(); ++i) {
      const std::string meter = effect_.meterInfo(i).id;
      if (meter == "gr" || meter == "gr_a" || meter == "gr_b" || meter == "reduction") reduction_.push_back(i);
    }
  }

  const std::string& id() const override { return id_; }
  const std::string& name() const override { return name_; }

  void prepare(double sampleRate, int maxBlockFrames) override {
    maxBlock_ = std::max(1, maxBlockFrames);
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    effect_.prepare({sampleRate_, maxBlock_});
  }
  void reset() override { effect_.reset(); }

  void process(float* const* channels, int numChannels, int frames, const float* const* sidechain) override {
    const ScopedNoDenormals guard;
    const int count = std::min(numChannels, 2);
    if (count <= 0) return;
    removeInvalid(channels, count, frames);
    for (int start = 0; start < frames; start += maxBlock_) {
      const int n = std::min(maxBlock_, frames - start);
      AudioBuffer audio;
      audio.channels = {channels[0] + start, channels[count - 1] + start};
      audio.numChannels = count;
      audio.frames = n;
      ProcessContext ctx{audio};
      AudioBuffer keyBuffer;
      if (sidechain && effect_.acceptsSidechain()) {
        keyBuffer.channels = {const_cast<float*>(sidechain[0]) + start,  // only read
                              const_cast<float*>(sidechain[count - 1]) + start};
        keyBuffer.numChannels = count;
        keyBuffer.frames = n;
        ctx.sidechain = &keyBuffer;
      }
      effect_.process(ctx);
    }
  }

  int latencySamples() const override { return effect_.latencyFrames(); }
  double tailSeconds() const override { return effect_.tailFrames() / sampleRate_; }
  bool hasSidechain() const override { return effect_.acceptsSidechain(); }

  void set(int param, float v) override { effect_.writeParameter(param, v); }
  float get(int param) const override { return effect_.parameter(param); }
  std::string text(int param, float v) const override {
    const std::lock_guard<std::mutex> lock(probeMutex_);  // the probe never processes audio
    probe_.writeParameter(param, v);
    return probe_.parameterText(param);
  }

  bool hasGainReduction() const override { return !reduction_.empty(); }
  float gainReductionDb() const override {
    float most = 0.0f;
    for (int i : reduction_) most = std::max(most, std::fabs(effect_.meterValue(i)));
    return most;
  }

  bool response(const double* hz, double* db, int count) const override {
    for (int i = 0; i < count; ++i) {
      const float f = static_cast<float>(hz[i]);
      float value = 0.0f;
      if (!effect_.frequencyResponse(&f, &value, 1)) return false;
      db[i] = static_cast<double>(value);
    }
    return true;
  }

protected:
  std::vector<TextPreset> textPresets() const override {
    std::vector<TextPreset> out;
    if (!presetList_) return out;
    for (const FactoryPreset& p : presetList_()) {
      TextPreset t{p.group, p.name, p.note, {}};
      for (const auto& [key, value] : p.values) t.values.emplace_back(key, value);
      out.push_back(std::move(t));
    }
    return out;
  }

private:
  Effect effect_;
  mutable Effect probe_;  // turns any normalised value into text without touching the running device
  mutable std::mutex probeMutex_;
  std::string id_, name_;
  PresetList presetList_;
  std::vector<int> reduction_;
  int maxBlock_ = 512;
  double sampleRate_ = 48000.0;
};

// ---------------------------------------------------------------- console EQs

class EqDevice final : public Device {
public:
  EqDevice(const channeleq::Model& model, std::string id, std::string name)
      : model_(model), id_(std::move(id)), name_(std::move(name)),
        count_(std::min(static_cast<int>(model.controls.size()), channeleq::kMaxControls)) {
    for (int i = 0; i < count_; ++i) {
      const channeleq::Control& c = control(i);
      const std::string full = c.id;
      Param p{full.substr(full.find('.') + 1), c.longName, c.laneName, channeleq::unitName(c.unit), c.def,
              c.isSwitch ? 2 : c.steps};
      p.bipolar = c.unit == channeleq::Unit::Db && std::fabs(c.def - 0.5f) < 0.01f;
      params_.push_back(std::move(p));
      position_[index(i)].store(c.def, std::memory_order_relaxed);
    }
  }

  const std::string& id() const override { return id_; }
  const std::string& name() const override { return name_; }

  void prepare(double sampleRate, int maxBlockFrames) override {
    maxBlock_ = std::max(1, maxBlockFrames);
    channeleq::KernelSetup setup;
    setup.sampleRate = sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    setup.maxBlockFrames = maxBlock_;
    kernel_ = model_.create(setup);
    for (auto& w : wet_) w.assign(static_cast<std::size_t>(maxBlock_), 0.0f);
    reset();
  }

  void reset() override {
    if (!kernel_) return;
    sendAll();
    kernel_->reset();
  }

  void process(float* const* channels, int numChannels, int frames, const float* const*) override {
    if (!kernel_) return;
    const ScopedNoDenormals guard;
    const int count = std::min(numChannels, 2);
    if (count <= 0) return;
    removeInvalid(channels, count, frames);
    for (int i = 0; i < count_; ++i) {
      const float now = position_[index(i)].load(std::memory_order_relaxed);
      if (now == sent_[index(i)]) continue;
      sent_[index(i)] = now;
      kernel_->set(i, now);
    }
    for (int start = 0; start < frames; start += maxBlock_) {
      const int n = std::min(maxBlock_, frames - start);
      const float* in[2] = {channels[0] + start, channels[count - 1] + start};
      float* out[2] = {wet_[0].data(), wet_[1].data()};
      kernel_->process(in, out, count, n);
      for (int c = 0; c < count; ++c) std::copy_n(out[c], n, channels[c] + start);
    }
  }

  int latencySamples() const override { return kernel_ ? kernel_->latencyFrames() : 0; }
  double tailSeconds() const override { return 0.5; }
  bool hasSidechain() const override { return false; }

  void set(int param, float v) override {
    if (param < 0 || param >= count_) return;
    position_[index(param)].store(snapTo(params_[index(param)].steps, v), std::memory_order_relaxed);
  }
  float get(int param) const override {
    return param < 0 || param >= count_ ? 0.0f : position_[index(param)].load(std::memory_order_relaxed);
  }
  std::string text(int param, float v) const override {
    return param < 0 || param >= count_ ? std::string() : channeleq::textOf(control(param), v);
  }

  bool hasGainReduction() const override { return false; }
  float gainReductionDb() const override { return 0.0f; }

  bool response(const double* hz, double* db, int count) const override {
    if (!model_.response) return false;
    std::array<float, channeleq::kMaxControls> now{};
    for (int i = 0; i < count_; ++i) now[index(i)] = get(i);
    channeleq::ResponseSetup setup;
    setup.sampleRate = sampleRate_;
    model_.response(now.data(), setup, hz, count, db);
    return true;
  }

private:
  static std::size_t index(int i) { return static_cast<std::size_t>(i); }
  const channeleq::Control& control(int i) const { return model_.controls[index(i)]; }
  void sendAll() {
    for (int i = 0; i < count_; ++i) kernel_->set(i, sent_[index(i)] = position_[index(i)].load(std::memory_order_relaxed));
  }

  const channeleq::Model& model_;
  std::string id_, name_;
  int count_ = 0;
  std::unique_ptr<channeleq::Kernel> kernel_;
  std::array<std::atomic<float>, channeleq::kMaxControls> position_{};
  std::array<float, channeleq::kMaxControls> sent_{};
  std::array<std::vector<float>, 2> wet_;
  int maxBlock_ = 512;
  double sampleRate_ = 48000.0;
};

// ---------------------------------------------------------------- list

struct Entry {
  DeviceInfo info;
  std::unique_ptr<Device> (*make)(const DeviceInfo&);
};

template <class Effect, PresetList presets>
std::unique_ptr<Device> outboard(const DeviceInfo& d) {
  return std::make_unique<OutboardDevice<Effect>>(d.id, d.name, presets);
}
template <const channeleq::Model& (*model)()>
std::unique_ptr<Device> eq(const DeviceInfo& d) {
  return std::make_unique<EqDevice>(model(), d.id, d.name);
}

const std::vector<Entry>& entries() {
  static const std::vector<Entry> list = {
      {{"re76", "RE76", "Dynamics", "FET limiter: very fast, four ratios and all buttons"},
       outboard<Re76Effect, &Re76Effect::factoryPresets>},
      {{"re78", "RE78", "Dynamics", "Stereo FET limiter with soft knee"},
       outboard<Re78Effect, &Re78Effect::factoryPresets>},
      {{"lacomp", "LA Compressor", "Dynamics", "Optical tube leveler with programme-dependent release"},
       outboard<LaCompEffect, &LaCompEffect::factoryPresets>},
      {{"vmcomp", "VM Compressor", "Dynamics", "Variable-mu tube compressor"},
       outboard<VmCompEffect, &VmCompEffect::factoryPresets>},
      {{"vmlimit", "VM Limiter", "Dynamics", "Variable-mu tube limiter"}, outboard<VmLimitEffect, nullptr>},
      {{"comp3630", "3630", "Dynamics", "Dual VCA compressor with gate and sidechain input"},
       outboard<Comp3630Effect, nullptr>},
      {{"tubeeq", "Tube EQ", "EQ", "Passive programme equaliser with tube make-up stage"},
       outboard<TubeEqEffect, &TubeEqEffect::factoryPresets>},
      {{"classa73", "Class A 73", "EQ", "Class A inductor EQ, transformer coupled"}, eq<&channeleq::classA73Model>},
      {{"classa81", "Class A 81", "EQ", "Class A four-band inductor EQ"}, eq<&channeleq::classA81Model>},
      {{"consolee02", "Console E Brown", "EQ", "Four-band console EQ, first generation"},
       eq<&channeleq::consoleE02Model>},
      {{"consolee242", "Console E Black", "EQ", "Four-band console EQ, second generation"},
       eq<&channeleq::consoleE242Model>},
      {{"consoleg292", "Console G", "EQ", "Four-band console EQ, mids with x3 and /3"},
       eq<&channeleq::consoleG292Model>},
      {{"discrete550", "Discrete 550", "EQ", "Three-band discrete op-amp EQ with proportional Q"},
       eq<&channeleq::discrete550Model>},
      {{"console32", "Console 32", "EQ", "British console EQ with two swept mids"}, eq<&channeleq::console32Model>},
  };
  return list;
}

}  // namespace

const std::vector<DeviceInfo>& devices() {
  static const std::vector<DeviceInfo> list = [] {
    std::vector<DeviceInfo> out;
    for (const Entry& e : entries()) out.push_back(e.info);
    return out;
  }();
  return list;
}

std::unique_ptr<Device> create(const std::string& id) {
  for (const Entry& e : entries())
    if (e.info.id == id) return e.make(e.info);
  return nullptr;
}

int Device::indexOf(const std::string& paramId) const {
  for (std::size_t i = 0; i < params_.size(); ++i)
    if (params_[i].id == paramId) return static_cast<int>(i);
  return -1;
}

namespace {

bool numberIn(const std::string& text, double& value) {
  const std::size_t start = text.find_first_of("+-.0123456789");
  if (start == std::string::npos) return false;
  char* end = nullptr;
  value = std::strtod(text.c_str() + start, &end);
  if (end == text.c_str() + start || !std::isfinite(value)) return false;
  const std::string rest(end);
  if (rest.find('k') != std::string::npos || rest.find('K') != std::string::npos) value *= 1000.0;
  else if (rest.find(" s") == 0) value *= 1000.0;  // times: compared in ms
  return true;
}

}  // namespace

bool Device::parse(int param, const std::string& wanted, float& normalised) const {
  if (param < 0 || param >= static_cast<int>(params_.size())) return false;
  const Param& p = params_[static_cast<std::size_t>(param)];
  const int points = p.steps >= 2 ? p.steps : 2001;
  const auto at = [points](int k) { return static_cast<float>(k) / static_cast<float>(points - 1); };
  double target = 0.0;
  const bool numeric = numberIn(wanted, target);
  int first = -1, last = -1, nearest = -1;
  double distance = 1e300;
  for (int k = 0; k < points; ++k) {
    const std::string shown = text(param, at(k));
    if (shown == wanted) {
      if (first < 0) first = k;
      last = k;
    }
    double value = 0.0;
    if (numeric && numberIn(shown, value) && std::fabs(value - target) < distance) {
      distance = std::fabs(value - target);
      nearest = k;
    }
  }
  if (first >= 0) {  // the middle of everything that reads the same; the default if it is among them
    const float lo = at(first), hi = at(last);
    normalised = p.steps < 2 && p.def >= lo && p.def <= hi ? p.def : p.steps < 2 ? 0.5f * (lo + hi) : lo;
    if (first == 0 && last != points - 1 && p.steps < 2) normalised = lo;
    if (last == points - 1 && first != 0 && p.steps < 2) normalised = hi;
    return true;
  }
  if (nearest < 0) return false;
  normalised = at(nearest);
  return true;
}

std::vector<Preset> Device::presets() const {
  std::vector<Preset> out;
  for (const TextPreset& t : textPresets()) {
    Preset p{t.group, t.name, t.note, {}};
    for (const Param& info : params_) p.values.push_back(info.def);
    for (const auto& [key, value] : t.values) {
      const int i = indexOf(key);
      float v = 0.0f;
      if (i >= 0 && parse(i, value, v)) p.values[static_cast<std::size_t>(i)] = v;
    }
    out.push_back(std::move(p));
  }
  return out;
}

}  // namespace analogpack
