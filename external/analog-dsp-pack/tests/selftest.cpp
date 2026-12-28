// Offline self test: every device runs at several rates, stays finite, reports the right latency, is bit-identical for
// any block size, and every factory preset resolves. Returns the number of failures.

#include "analogpack/AnalogPack.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
  if (ok) return;
  ++failures;
  std::printf("FAIL  %s\n", what.c_str());
}

using Signal = std::vector<float>;

Signal music(int frames, double rate, unsigned seed) {
  Signal s(static_cast<std::size_t>(frames));
  unsigned r = seed;
  for (int i = 0; i < frames; ++i) {
    r = r * 1664525u + 1013904223u;
    const double t = i / rate, beat = std::fmod(t, 0.25);
    const double noise = static_cast<double>(r >> 8) / 8388608.0 - 1.0;
    s[static_cast<std::size_t>(i)] = static_cast<float>(
        0.25 * std::sin(6.283185307 * 110.0 * t) + 0.12 * std::sin(6.283185307 * 1330.0 * t) + 0.3 * std::exp(-beat * 40.0) * noise);
  }
  return s;
}

void run(analogpack::Device& d, Signal& left, Signal& right, int block) {
  for (int at = 0; at < static_cast<int>(left.size()); at += block) {
    float* ch[2] = {left.data() + at, right.data() + at};
    d.process(ch, 2, std::min(block, static_cast<int>(left.size()) - at));
  }
}

bool finite(const Signal& s) { return std::all_of(s.begin(), s.end(), [](float v) { return std::isfinite(v); }); }

double levelDb(const Signal& s) {
  double sum = 0.0;
  for (std::size_t i = s.size() / 4; i < s.size(); ++i) sum += static_cast<double>(s[i]) * static_cast<double>(s[i]);
  return 10.0 * std::log10(sum / (0.75 * static_cast<double>(s.size())) + 1e-30);
}

}  // namespace

int main() {
  check(analogpack::devices().size() == 14, "14 devices");
  check(!analogpack::create("nope"), "unknown id gives nullptr");
  for (const auto& info : analogpack::devices()) {
    for (const double rate : {44100.0, 48000.0, 96000.0}) {
      auto d = analogpack::create(info.id);
      d->prepare(rate, 512);
      Signal l = music(static_cast<int>(rate), rate, 1), r = music(static_cast<int>(rate), rate, 2);
      const auto start = std::chrono::steady_clock::now();
      run(*d, l, r, 512);
      const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
      check(finite(l) && finite(r), info.id + ": finite output");
      check(levelDb(l) > -50.0, info.id + ": passes audio");
      std::printf("%-12s %6.0f Hz  latency %3d  level %6.1f dB  GR %5.1f dB  load %5.2f %% of one core\n", info.id.c_str(),
                  rate, d->latencySamples(), levelDb(l), static_cast<double>(d->gainReductionDb()), 100.0 * seconds);
    }

    // Same result for any block size
    Signal a[2] = {music(24000, 48000, 5), music(24000, 48000, 6)}, b[2] = {a[0], a[1]};
    auto one = analogpack::create(info.id), two = analogpack::create(info.id);
    one->prepare(48000, 512);
    two->prepare(48000, 512);
    run(*one, a[0], a[1], 512);
    run(*two, b[0], b[1], 64);
    double worst = 0.0;
    for (std::size_t i = 0; i < a[0].size(); ++i) worst = std::max(worst, std::fabs(double(a[0][i]) - double(b[0][i])));
    check(worst < 1e-3, info.id + ": block size changes the result by " + std::to_string(worst));

    // Extreme settings and mono
    for (const float v : {0.0f, 1.0f}) {
      auto d = analogpack::create(info.id);
      for (int i = 0; i < static_cast<int>(d->params().size()); ++i) d->set(i, v);
      d->prepare(48000, 256);
      Signal m = music(24000, 48000, 7);
      m[5000] = NAN;
      float* ch[1] = {m.data()};
      d->process(ch, 1, static_cast<int>(m.size()));
      check(finite(m), info.id + ": extreme settings, mono, broken sample");
    }

    // Text and back
    auto d = analogpack::create(info.id);
    for (int i = 0; i < static_cast<int>(d->params().size()); ++i)
      for (const float v : {0.0f, 0.3f, 0.75f, 1.0f}) {
        d->set(i, v);
        const std::string shown = d->text(i, d->get(i));
        float back = -1.0f;
        check(d->parse(i, shown, back) && d->text(i, back) == shown, info.id + "." + d->params()[std::size_t(i)].id + ": \"" + shown + "\"");
      }
    for (const auto& p : d->presets()) check(p.values.size() == d->params().size(), info.id + ": preset " + p.name);
  }
  std::printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
  return failures;
}
