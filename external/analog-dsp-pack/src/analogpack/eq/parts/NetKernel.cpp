#include "analogpack/eq/parts/NetKernel.h"

#include "analogpack/core/Denormals.h"
#include "analogpack/core/Simd.h"
#include "analogpack/eq/parts/Stereo2.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace analogpack::channeleq::parts {
namespace {
using D2a = vec::Double2a;
using D2u = vec::Double2u;
#ifdef ANALOGPACK_SIMD_AVX2
typedef double D4u __attribute__((vector_size(32), aligned(8), may_alias));
#endif

constexpr int kSegment = 64;
constexpr int kMaxFactor = 8;
constexpr int kPast = Hold::kTaps - 1;
constexpr int kHalf = 18;
constexpr int kPanel = 8;
constexpr int kPanels = (Step::kRows + kPanel - 1) / kPanel;
constexpr int kColumns = kMaxStates + 3;

using Table = double[kPanels][kColumns][kPanel][2];

struct Shape {
  int panels = 0, columns = 0;
};

template <int Rows>
inline void productRows(const double (*column)[kPanel][2], int columns, const D2* x, D2* out) {
  D2 sum[Rows] = {};
  for (int j = 0; j < columns; ++j) {
    const D2a* const m = reinterpret_cast<const D2a*>(column[j][0]);
    for (int r = 0; r < Rows; ++r) sum[r] += m[r] * x[j];
  }
  for (int r = 0; r < Rows; ++r) out[r] = sum[r];
}

inline void productSse(const Table& table, int rows, int columns, const D2* x, D2* out) {
  int p = 0;
  while (rows >= kPanel) {
    productRows<kPanel>(table[p++], columns, x, out);
    rows -= kPanel;
    out += kPanel;
  }
  switch (rows) {
    case 1: productRows<1>(table[p], columns, x, out); break;
    case 2: productRows<2>(table[p], columns, x, out); break;
    case 3: productRows<3>(table[p], columns, x, out); break;
    case 4: productRows<4>(table[p], columns, x, out); break;
    case 5: productRows<5>(table[p], columns, x, out); break;
    case 6: productRows<6>(table[p], columns, x, out); break;
    case 7: productRows<7>(table[p], columns, x, out); break;
  }
}

#ifdef ANALOGPACK_SIMD_AVX2
ANALOGPACK_TARGET_AVX2 inline void productAvx(const Table& table, Shape shape, const D2* x, D2* out) {
  for (int p = 0; p < shape.panels; ++p) {
    D4u a = {}, b = {}, c = {}, d = {};
    const double(*column)[kPanel][2] = table[p];
    for (int j = 0; j < shape.columns; ++j) {
      const D4u v = _mm256_broadcast_pd(reinterpret_cast<const __m128d*>(x + j));
      const D4u* const m = reinterpret_cast<const D4u*>(column[j][0]);
      a += m[0] * v;
      b += m[1] * v;
      c += m[2] * v;
      d += m[3] * v;
    }
    D4u* const to = reinterpret_cast<D4u*>(out + p * kPanel);
    to[0] = a;
    to[1] = b;
    to[2] = c;
    to[3] = d;
  }
}
#endif

struct Stage {
  alignas(16) Table table, delta;
  Shape shape;
  int n = 0, amps = 0, caps = 0;
  bool allColumns = false;
  Step target;
  int ramp = 0;
  D2 x[kColumns];
  D2 past[kPast];
  std::array<double, kMaxOpAmps> onset{}, perVolt{}, perRise{};
  bool slewing = false;
  bool on = false, dirty = true, slow = false;
  double mix = 0.0;

  void clearStates() { std::fill(std::begin(x), std::end(x), D2{}); }
  void clear() {
    clearStates();
    std::fill(std::begin(past), std::end(past), D2{});
  }

  static constexpr int rowOf(int state, int amps, int n) {
    return state < amps ? n - amps + 1 + state : state - amps;
  }

  void lay(Table& to) const {
    std::memset(to, 0, sizeof(Table));
    for (int j = 0; j < n + 3; ++j) {
      const int column = j < amps ? caps + 3 + j : j - amps;
      for (int i = 0; i <= n; ++i) {
        const int row = i == n ? caps : rowOf(i, amps, n);
        double* const cell = to[row / kPanel][column][row % kPanel];
        cell[0] = cell[1] = target.m[j][i];
      }
    }
  }

  void take(int frames) {
    n = target.n;
    amps = target.amps;
    caps = n - amps;
    slewing = false;
    for (int k = 0; k < amps; ++k) {
      const std::size_t s = static_cast<std::size_t>(k);
      onset[s] = target.limit[s] - target.knee[s];
      perVolt[s] = 1.0 / onset[s];
      const bool slewLimits = target.rise[s] < 2.0 * target.limit[s];
      perRise[s] = slewLimits ? 1.0 / target.rise[s] : 0.0;
      slewing = slewing || slewLimits;
    }
    const bool before = allColumns;
    allColumns = target.ampColumns != 0;
    shape = {(n + 1 + kPanel - 1) / kPanel, caps + 3 + (allColumns || (before && frames > 0) ? amps : 0)};
    if (frames <= 0) {
      lay(table);
      ramp = 0;
      return;
    }
    lay(delta);
    const double step = 1.0 / frames;
    double* const d = &delta[0][0][0][0];
    const double* const t = &table[0][0][0][0];
    for (std::size_t i = 0; i < sizeof(Table) / sizeof(double); ++i) d[i] = (d[i] - t[i]) * step;
    ramp = frames;
  }

  void glide() {
    if (--ramp == 0) {
      lay(table);
      shape.columns = caps + 3 + (allColumns ? amps : 0);
      return;
    }
    for (int p = 0; p < shape.panels; ++p) {
      double* const t = &table[p][0][0][0];
      const double* const d = &delta[p][0][0][0];
      for (int i = 0; i < shape.columns * kPanel * 2; ++i) t[i] += d[i];
    }
  }

  double limited(int k, double v) const {
    const std::size_t s = static_cast<std::size_t>(k);
    const double size = std::fabs(v);
    if (size <= onset[s]) return v;
    return std::copysign(onset[s] + target.knee[s] * std::tanh((size - onset[s]) / target.knee[s]), v);
  }

  void clip(D2* row, int channel) {
    double pressure[kMaxOpAmps] = {};
    for (int round = 0; round < 12; ++round) {
      double worst = 0.0;
      for (int k = 0; k < amps; ++k) {
        const std::size_t s = static_cast<std::size_t>(k);
        const double own = target.push[k][k], now = row[caps + 1 + k][channel], free = now - own * pressure[k];
        double want = limited(k, free);
        if (perRise[s] > 0.0) {
          const double last = x[caps + 3 + k][channel];
          want = std::clamp(want, last - target.rise[s], last + target.rise[s]);
        }
        const double change = want - now;
        if (std::fabs(change) < 1e-9) continue;
        worst = std::max(worst, std::fabs(change));
        const double push = change / own;
        pressure[k] += push;
        for (int i = 0; i <= n; ++i) row[i == n ? caps : rowOf(i, amps, n)][channel] += push * target.push[k][i];
      }
      if (worst < 1e-6) break;
    }
  }

  template <bool avx>
  ANALOGPACK_INLINE bool samples(const Hold& hold, const D2* in, D2* out, int count) {
    bool clipped = false;
    D2 row[kPanels * kPanel];
    for (int i = 0; i < count; ++i) {
      D2 beta = {}, gamma = {};
      for (int t = 0; t < Hold::kTaps; ++t) {
        const double b = hold.beta[static_cast<std::size_t>(t)], g = hold.gamma[static_cast<std::size_t>(t)];
        beta += in[i - t] * D2{b, b};
        gamma += in[i - t] * D2{g, g};
      }
      x[caps] = in[i];
      x[caps + 1] = beta;
      x[caps + 2] = gamma;
#ifdef ANALOGPACK_SIMD_AVX2
      if constexpr (avx) productAvx(table, shape, x, row);
      else
#endif
        productSse(table, n + 1, shape.columns, x, row);
      D2 level{}, rise{};
      for (int k = 0; k < amps; ++k) {
        const D2 v = row[caps + 1 + k];
        const auto j = static_cast<std::size_t>(k);
        level = vmax(vabs(v) * perVolt[j], level);
        if (slewing) rise = vmax(vabs(v - x[caps + 3 + k]) * perRise[j], rise);
      }
      level = vmax(level, rise);
      const double left = level[0], right = level[1];
      if (left > 1.0) clip(row, 0);
      if (right > 1.0) clip(row, 1);
      clipped = clipped || left > 1.0 || right > 1.0;
      for (int k = 0; k < caps; ++k) x[k] = row[k];
      for (int k = 0; k < amps; ++k) x[caps + 3 + k] = row[caps + 1 + k];
      out[i] = row[caps];
    }
    return clipped;
  }

  bool run(const Hold& hold, const D2* in, D2* out, int count) { return samples<false>(hold, in, out, count); }
#ifdef ANALOGPACK_SIMD_AVX2
  ANALOGPACK_TARGET_AVX2 bool runAvx(const Hold& hold, const D2* in, D2* out, int count) {
    return samples<true>(hold, in, out, count);
  }
#endif
};

double bessel(double x) {
  double sum = 1.0, term = 1.0;
  for (int k = 1; k < 60; ++k) {
    term *= (x / (2.0 * k)) * (x / (2.0 * k));
    sum += term;
  }
  return sum;
}

struct Resampler {
  int factor = 4;
  std::vector<double> up;
  std::vector<double> down;
  explicit Resampler(int l) : factor(l) {
    const int half = kHalf * l;
    std::vector<double> h(static_cast<std::size_t>(2 * half + 1));
    for (int k = -half; k <= half; ++k) {
      const double t = 3.14159265358979323846 * k / l, r = static_cast<double>(k) / half;
      const double window = bessel(9.0 * std::sqrt(std::max(0.0, 1.0 - r * r))) / bessel(9.0);
      h[static_cast<std::size_t>(k + half)] = (k == 0 ? 1.0 : k % l == 0 ? 0.0 : std::sin(t) / t) * window;
    }
    for (int phase = 1; phase < l; ++phase) {
      double sum = 0.0;
      for (int k = 0; k < 2 * kHalf; ++k) sum += h[static_cast<std::size_t>(k * l + phase)];

      for (int k = 2 * kHalf - 1; k >= 0; --k)
        for (int twice = 0; twice < 2; ++twice) up.push_back(h[static_cast<std::size_t>(k * l + phase)] / sum);
    }
    double sum = 0.0;
    for (const double v : h) sum += v;
    for (int k = 0; k < 2 * half; ++k)
      for (int twice = 0; twice < 2; ++twice) down.push_back(h[static_cast<std::size_t>(k)] / sum);
  }
};

inline D2 dotSse(const double* h, const D2* x, int count) {
  const D2u* const m = reinterpret_cast<const D2u*>(h);
  D2 a = {}, b = {}, c = {}, d = {};
  for (int i = 0; i < count; i += 4) {
    a += m[i] * x[i];
    b += m[i + 1] * x[i + 1];
    c += m[i + 2] * x[i + 2];
    d += m[i + 3] * x[i + 3];
  }
  return (a + c) + (b + d);
}

template <int L>
inline D2 downSse(const double* h, const D2* x) {
  const D2u* const m = reinterpret_cast<const D2u*>(h);
  constexpr int center = kHalf * L;
  const D2 a = m[center] * x[center];
  D2 b = {}, c = {}, d = {};
  for (int i = 0; i < 2 * center; i += 4) {
    b += m[i + 1] * x[i + 1];
    if constexpr (L == 4) c += m[i + 2] * x[i + 2];
    d += m[i + 3] * x[i + 3];
  }
  return (a + c) + (b + d);
}

#ifdef ANALOGPACK_SIMD_AVX2
ANALOGPACK_TARGET_AVX2 inline D2 dotAvx(const double* h, const D2* x, int count) {
  D4u a = {}, b = {};
  for (int i = 0; i < count; i += 4) {
    a += *reinterpret_cast<const D4u*>(h + 2 * i) * *reinterpret_cast<const D4u*>(x + i);
    b += *reinterpret_cast<const D4u*>(h + 2 * i + 4) * *reinterpret_cast<const D4u*>(x + i + 2);
  }
  const D4u sum = a + b;
  return D2{sum[0], sum[1]} + D2{sum[2], sum[3]};
}
#endif

class NetKernel final : public Kernel {
public:
  NetKernel(const NetCircuit& circuit, const KernelSetup& setup)
      : circuit_(circuit), factor_(setup.oversampling <= 2 ? 2 : setup.oversampling >= 8 ? 8 : 4), hold_(factor_),
        resampler_(factor_), seconds_(1.0 / (setup.sampleRate * factor_)),
        seed_(setup.tolerances ? std::max(1u, setup.seed) : 0u), stages_(static_cast<std::size_t>(circuit.stages)) {
    glide_ = std::max(kSegment, static_cast<int>(0.010 * setup.sampleRate));
    smooth_ = 1.0 / (0.010 * setup.sampleRate);
    inner_[0].resize(static_cast<std::size_t>(kPast + kSegment * kMaxFactor));
    inner_[1].resize(inner_[0].size());
    downPast_.resize(static_cast<std::size_t>(2 * kHalf * factor_ + kSegment * factor_));
    reset();
  }

  int latencyFrames() const override { return 2 * kHalf; }

  void reset() override {
    for (Stage& s : stages_) s.clear();
    std::fill(std::begin(upPast_), std::end(upPast_), D2{});
    std::fill(downPast_.begin(), downPast_.end(), D2{});
    fresh_ = true;
    quiet_ = true;
  }

  void set(int control, float position) override {
    if (control >= 0 && control < circuit_.controls) goal_[static_cast<std::size_t>(control)] = position;
  }

  void process(const float* const* in, float* const* out, int channels, int frames) override {
    ScopedNoDenormals guard;
    overload_ = false;
    for (int done = 0; done < frames;) {
      const int count = std::min(kSegment, frames - done);
      move(count);
      const float* const left = in[0] + done;
      const float* const right = channels > 1 ? in[1] + done : left;
      int zeros = 0;
      while (zeros < count && left[zeros] == 0.0f && right[zeros] == 0.0f) ++zeros;
      const bool silent = zeros == count;

      if (silent && quiet_ && settled()) {
        std::fill_n(out[0] + done, count, 0.0f);
        if (channels > 1) std::fill_n(out[1] + done, count, 0.0f);
        done += count;
        continue;
      }
      for (int frame = 0; frame < count; ++frame)
        upPast_[2 * kHalf + frame] = D2{double(left[frame]), double(right[frame])} *
                                     D2{kVoltsPerUnit, kVoltsPerUnit};
#ifdef ANALOGPACK_SIMD_AVX2
      if (simd::level() == simd::Level::Avx2) segmentAvx(count);
      else
#endif
        segmentSse(count);
      quiet_ = silent && empty();
      const double g = circuit_.gain / kVoltsPerUnit;
      for (int i = 0; i < count; ++i) {
        out[0][done + i] = static_cast<float>(result_[i][0] * g);
        if (channels > 1) out[1][done + i] = static_cast<float>(result_[i][1] * g);
      }
      done += count;
    }
  }

  bool overload() const override { return overload_; }

private:
  bool settled() const {
    for (const Stage& s : stages_)
      if (s.ramp > 0 || s.mix != (s.on ? 1.0 : 0.0)) return false;
    return true;
  }

  bool empty() const {
    const auto zero = [](D2 x) { return x[0] == 0.0 && x[1] == 0.0; };
    for (int i = 0; i < 2 * kHalf; ++i)
      if (!zero(upPast_[i])) return false;
    for (const Stage& s : stages_) {
      for (D2 v : s.past) if (!zero(v)) return false;
      if (s.on || s.mix > 0.0)
        for (D2 v : s.x) if (!zero(v)) return false;
    }
    return std::all_of(downPast_.begin(), downPast_.begin() + 2 * kHalf * factor_, zero);
  }

  void move(int frames) {
    std::uint32_t changed = 0;
    double part = 0.0;
    for (int c = 0; c < circuit_.controls; ++c) {
      const std::size_t s = static_cast<std::size_t>(c);
      const double goal = goal_[s];
      if (goal == now_[s] && !fresh_) continue;
      const bool jump = fresh_ || ((circuit_.switches >> c) & 1u) != 0 || std::fabs(goal - now_[s]) < 2e-4;
      if (!jump && part == 0.0) part = 1.0 - std::exp(-smooth_ * frames);
      now_[s] = jump ? goal : now_[s] + part * (goal - now_[s]);
      changed |= 1u << c;
    }
    if (changed == 0 && !waiting_ && !fresh_) return;
    waiting_ = false;
    for (int i = 0; i < circuit_.stages; ++i) {
      Stage& s = stages_[static_cast<std::size_t>(i)];
      const std::uint32_t mine = changed & circuit_.uses(i);
      if (mine != 0 || fresh_) s.dirty = true;
      if ((mine & circuit_.switches) != 0) s.slow = true;
      if (!s.dirty) continue;
      if (s.ramp > 0 && !fresh_) {
        waiting_ = true;
        continue;
      }
      AnalogNet net(seed_ == 0 ? 0u : seed_ * 31u + static_cast<std::uint32_t>(i) + 1u);
      const bool on = circuit_.build(i, now_.data(), net);
      if (on) {
        s.target.build(StateSpace(net), seconds_);
        const bool silent = fresh_ || (!s.on && s.mix == 0.0);
        if (silent) s.clearStates();
        s.take(silent ? 0 : s.slow ? glide_ : kSegment);
      }
      s.on = on;
      if (fresh_) s.mix = on ? 1.0 : 0.0;
      s.dirty = s.slow = false;
    }
    fresh_ = false;
  }

  template <bool avx>
  ANALOGPACK_INLINE void segment(int count) {
    const int l = factor_, inner = count * l;
    const auto dot = [](const double* h, const D2* x, int taps) ANALOGPACK_INLINE_LAMBDA {
#ifdef ANALOGPACK_SIMD_AVX2
      if constexpr (avx) return dotAvx(h, x, taps);
      else
#endif
        return dotSse(h, x, taps);
    };
    D2* from = inner_[0].data() + kPast;
    D2* to = inner_[1].data() + kPast;
    for (int i = 0; i < count; ++i) {
      const D2* const newest = upPast_ + 2 * kHalf + i;
      from[i * l] = newest[-kHalf];
      for (int p = 1; p < l; ++p)
        from[i * l + p] = dot(resampler_.up.data() + (p - 1) * 4 * kHalf, newest - 2 * kHalf + 1, 2 * kHalf);
    }
    std::memmove(upPast_, upPast_ + count, sizeof(D2) * static_cast<std::size_t>(2 * kHalf));

    for (Stage& s : stages_) {
      std::copy_n(s.past, kPast, from - kPast);
      std::copy_n(from + inner - kPast, kPast, s.past);
      if (!s.on && s.mix == 0.0) continue;
      bool clipped = false;
      const auto run = [&](const D2* x, D2* y, int samples) ANALOGPACK_INLINE_LAMBDA {
#ifdef ANALOGPACK_SIMD_AVX2
        if constexpr (avx) return s.runAvx(hold_, x, y, samples);
        else
#endif
          return s.run(hold_, x, y, samples);
      };
      int done = 0;
      for (; done < count && s.ramp > 0; ++done) {
        s.glide();
        clipped |= run(from + done * l, to + done * l, l);
      }
      if (done < count) clipped |= run(from + done * l, to + done * l, (count - done) * l);
      overload_ = overload_ || clipped;
      const double aim = s.on ? 1.0 : 0.0;
      if (s.mix != aim) {
        const double step = (s.on ? 1.0 : -1.0) / (glide_ * l);
        for (int i = 0; i < inner; ++i) {
          s.mix = std::clamp(s.mix + step, 0.0, 1.0);
          to[i] = from[i] + (to[i] - from[i]) * D2{s.mix, s.mix};
        }
      }
      std::swap(from, to);
    }

    D2* const past = downPast_.data();
    const int taps = 2 * kHalf * l;
    std::copy_n(from, inner, past + taps);

    const double* h = resampler_.down.data();
    if (!avx && l == 2) {
      for (int i = 0; i < count; ++i) result_[i] = downSse<2>(h, past + i * 2);
    } else if (!avx && l == 4) {
      for (int i = 0; i < count; ++i) result_[i] = downSse<4>(h, past + i * 4);
    } else {
      for (int i = 0; i < count; ++i) result_[i] = dot(h, past + i * l, taps);
    }
    std::memmove(past, past + inner, sizeof(D2) * static_cast<std::size_t>(taps));
  }

  void segmentSse(int count) { segment<false>(count); }
#ifdef ANALOGPACK_SIMD_AVX2
  ANALOGPACK_TARGET_AVX2 void segmentAvx(int count) { segment<true>(count); }
#endif

  const NetCircuit& circuit_;
  const int factor_;
  const Hold hold_;
  const Resampler resampler_;
  const double seconds_;
  const std::uint32_t seed_;
  int glide_ = 480;
  double smooth_ = 0.0;
  std::vector<Stage> stages_;
  std::array<double, kMaxControls> goal_{}, now_{};
  bool quiet_ = true, fresh_ = true, waiting_ = false, overload_ = false;
  D2 upPast_[2 * kHalf + kSegment] = {};
  std::vector<D2> inner_[2], downPast_;
  D2 result_[kSegment];
};

}

std::unique_ptr<Kernel> makeNetKernel(const NetCircuit& circuit, const KernelSetup& setup) {
  return std::make_unique<NetKernel>(circuit, setup);
}

void NetResponse::operator()(const float* positions, const double* hz, int count, double* db) {
  for (int done = 0; done < count; done += kPoints)
    chunk(positions, hz + done, std::min(kPoints, count - done), db + done);
}

void NetResponse::chunk(const float* positions, const double* hz, int count, double* db) {
  if (count != count_ || !std::equal(hz, hz + count, hz_.begin())) {
    count_ = count;
    std::copy_n(hz, count, hz_.begin());
    for (Stage& s : stage_) s.valid = false;
  }
  std::array<double, kMaxControls> p{};
  for (int c = 0; c < circuit_.controls; ++c) p[static_cast<std::size_t>(c)] = static_cast<double>(positions[c]);
  for (int i = 0; i < circuit_.stages; ++i) {
    Stage& s = stage_[static_cast<std::size_t>(i)];
    const std::uint32_t uses = circuit_.uses(i);
    bool same = s.valid;
    for (int c = 0; c < circuit_.controls && same; ++c)
      if ((uses >> c) & 1u) same = s.key[static_cast<std::size_t>(c)] == positions[c];
    if (same) continue;
    std::copy_n(positions, circuit_.controls, s.key.begin());
    s.valid = true;
    AnalogNet net;
    if (!circuit_.build(i, p.data(), net)) {
      std::fill_n(s.power.begin(), count, 1.0);
      continue;
    }
    const Response response{StateSpace(net)};
    response.power(hz, count, s.power.data());
  }
  for (int k = 0; k < count; ++k) {
    double power = circuit_.gain * circuit_.gain;
    for (int i = 0; i < circuit_.stages; ++i) power *= stage_[static_cast<std::size_t>(i)].power[static_cast<std::size_t>(k)];
    db[k] = 10.0 * std::log10(power + 1e-24);
  }
}

}
