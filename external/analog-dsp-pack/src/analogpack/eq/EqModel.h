#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace analogpack {
namespace channeleq {
inline constexpr int kMaxControls = 32;
inline constexpr double kOffHz = 40000.0;

enum class Unit : std::uint8_t { Db, Hz, Oct, Q, Percent, None };

struct Place {
  float column = 0.0f;
  float row = 0.0f;
};

struct Control {
  const char* id = "";
  const char* name = "";
  const char* longName = "";
  const char* laneName = "";
  Unit unit = Unit::Db;
  double (*value)(double position) = nullptr;
  float def = 0.5f;
  int steps = 0;
  bool isSwitch = false;
  bool centered = false;
  bool automatable = true;
  bool shown = true;
  Place place = {};
  std::string (*text)(double position) = nullptr;
  bool (*parse)(const std::string& text, double& position) = nullptr;
};

struct Band {
  enum class Shape : std::uint8_t { Bell, LowShelf, HighShelf, LowCut, HighCut, Level };
  const char* name = "";
  Shape shape = Shape::Bell;
  int gain = -1;
  int freq = -1;
  int width = -1;
  int enable = -1;
  int alternate = -1;
  Shape alternateShape = Shape::Bell;
  double fixedHz = 0;
  int range = -1;
  double rangeFactor = 3.0;
};

struct Panel {
  enum class Arrange : std::uint8_t { Console, Grid };
  Arrange arrange = Arrange::Grid;
  int columns = 3;
  int rows = 5;
};

struct KernelSetup {
  double sampleRate = 48000.0;
  int maxBlockFrames = 0;
  int oversampling = 4;
  bool tolerances = false;
  std::uint32_t seed = 1;
  int supply = 1;
};

class Kernel {
public:
  virtual ~Kernel() = default;

  virtual int latencyFrames() const = 0;

  virtual void reset() = 0;

  virtual void set(int control, float position) = 0;

  virtual void process(const float* const* in, float* const* out, int channels, int frames) = 0;
  virtual bool overload() const { return false; }
};

struct ResponseSetup {
  double sampleRate = 48000.0;
  int oversampling = 4;
};

struct Model {
  const char* id = "";
  const char* name = "";
  const char* shortName = "";
  const char* about = "";
  std::vector<Control> controls;
  std::vector<Band> bands;
  Panel panel;

  double neutralDb = 0.6;

  void (*response)(const float* positions, const ResponseSetup& setup, const double* hz, int count, double* db) = nullptr;
  std::unique_ptr<Kernel> (*create)(const KernelSetup& setup) = nullptr;
};

float snapped(const Control& control, float position);
double valueOf(const Control& control, float position);

double bandHz(const Model& model, const Band& band, const std::vector<float>& positions);
double positionFor(const Control& control, double value);
std::string textOf(const Control& control, float position);

bool parseText(const Control& control, const std::string& text, float& position);
const char* unitName(Unit unit);

}
}
