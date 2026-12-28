#include "analogpack/eq/EqModel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace analogpack::channeleq {
float snapped(const Control& control, float position) {
  position = std::clamp(position, 0.0f, 1.0f);
  const int steps = control.isSwitch ? 2 : control.steps;
  if (steps < 2) return position;
  const float last = static_cast<float>(steps - 1);
  return std::round(position * last) / last;
}

double valueOf(const Control& control, float position) {
  const double p = static_cast<double>(snapped(control, position));
  return control.value ? control.value(p) : p;
}

double bandHz(const Model& model, const Band& band, const std::vector<float>& positions) {
  const auto at = [&](int i) { return positions[static_cast<std::size_t>(i)]; };
  const double hz = band.freq < 0 ? band.fixedHz
                                  : valueOf(model.controls[static_cast<std::size_t>(band.freq)], at(band.freq));
  const bool off = hz <= 0.0 || hz >= kOffHz;
  return band.range >= 0 && !off && at(band.range) >= 0.5f ? hz * band.rangeFactor : hz;
}

double positionFor(const Control& control, double value) {
  const auto at = [&control](double p) { return control.value ? control.value(p) : p; };
  const int steps = control.isSwitch ? 2 : control.steps;
  if (steps >= 2) {
    const bool ratio = control.unit == Unit::Hz && value > 0.0;
    double best = 0.0, bestDistance = 1e300;
    for (int k = 0; k < steps; ++k) {
      const double p = static_cast<double>(k) / (steps - 1);
      const double distance = ratio ? std::fabs(std::log(at(p) / value)) : std::fabs(at(p) - value);
      if (distance < bestDistance) {
        bestDistance = distance;
        best = p;
      }
    }
    return best;
  }
  const bool rising = at(1.0) >= at(0.0);
  double lo = 0.0, hi = 1.0;
  for (int i = 0; i < 40; ++i) {
    const double mid = 0.5 * (lo + hi);
    if ((at(mid) < value) == rising) lo = mid;
    else hi = mid;
  }

  if (lo <= 0.0) return 0.0;
  if (hi >= 1.0) return 1.0;
  return 0.5 * (lo + hi);
}

namespace {
std::string formatted(const char* format, double v) {
  char b[48];
  std::snprintf(b, sizeof b, format, v);
  return b;
}

}

const char* unitName(Unit unit) {
  switch (unit) {
    case Unit::Db: return "dB";
    case Unit::Hz: return "Hz";
    case Unit::Oct: return "oct";
    case Unit::Q: return "Q";
    case Unit::Percent: return "%";
    case Unit::None: return "";
  }
  return "";
}

std::string textOf(const Control& control, float position) {
  position = snapped(control, position);
  if (control.text) return control.text(static_cast<double>(position));
  if (control.isSwitch) return position >= 0.5f ? "on" : "off";
  const double v = valueOf(control, position);
  switch (control.unit) {
    case Unit::Db: return std::fabs(v) < 0.05 ? "0.0 dB" : formatted("%+.1f dB", v);
    case Unit::Hz:
      if (v >= 10000.0) return formatted("%.1f kHz", v / 1000.0);
      return v >= 1000.0 ? formatted("%.2f kHz", v / 1000.0) : formatted("%.0f Hz", v);
    case Unit::Oct: return formatted("%.2f oct", v);
    case Unit::Q: return formatted("Q %.2f", v);
    case Unit::Percent: return formatted("%.0f %%", v);
    case Unit::None: return formatted("%.2f", v);
  }
  return {};
}

bool parseText(const Control& control, const std::string& text, float& position) {
  double p = 0.0;
  if (control.isSwitch) {
    if (text == "on" || text == "in" || text == "1") position = 1.0f;
    else if (text == "off" || text == "out" || text == "0") position = 0.0f;
    else return false;
    return true;
  }
  for (int k = 0; k < control.steps; ++k) {
    const float at = static_cast<float>(k) / static_cast<float>(std::max(1, control.steps - 1));
    if (text != textOf(control, at)) continue;
    position = at;
    return true;
  }
  if (control.parse) {
    if (!control.parse(text, p)) return false;
  } else {
    std::string t = text;
    std::replace(t.begin(), t.end(), ',', '.');
    const std::size_t start = t.find_first_of("+-.0123456789");
    if (start == std::string::npos) return false;
    char* end = nullptr;
    double v = std::strtod(t.c_str() + start, &end);
    if (end == t.c_str() + start || !std::isfinite(v)) return false;
    if (*end == '/') {
      const double divisor = std::strtod(end + 1, nullptr);
      if (!(divisor > 0.0)) return false;
      v /= divisor;
    }
    if (control.unit == Unit::Hz && t.find_first_of("kK") != std::string::npos) v *= 1000.0;
    p = positionFor(control, v);
  }
  position = snapped(control, static_cast<float>(std::clamp(p, 0.0, 1.0)));
  return true;
}

}
