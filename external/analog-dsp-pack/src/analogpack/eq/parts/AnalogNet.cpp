#include "analogpack/eq/parts/AnalogNet.h"

#include "analogpack/core/Simd.h"
#include "analogpack/core/Vec.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <complex>
#include <cstring>

namespace analogpack::channeleq::parts {
namespace {
constexpr double kPi = 3.14159265358979323846;

using V2 = vec::Double2u;
using M2 = vec::Mask2;
#ifdef ANALOGPACK_SIMD_AVX2
typedef double V4 __attribute__((vector_size(32), aligned(8), may_alias));
typedef long long M4 __attribute__((vector_size(32)));
#endif
}

double AnalogNet::spread(double range) {
  if (seed_ == 0) return 1.0;
  seed_ = seed_ * 1664525u + 1013904223u;
  return 1.0 + range * (static_cast<double>(seed_ >> 8) / 8388608.0 - 1.0);
}

int AnalogNet::node() {
  assert(nodes_ < kMaxNodes);
  return nodes_++;
}

void AnalogNet::r(int a, int b, double ohms) {
  const double g = 1.0 / (ohms * spread(0.01));
  g_[a][a] += g;
  g_[b][b] += g;
  g_[a][b] -= g;
  g_[b][a] -= g;
}

void AnalogNet::c(int a, int b, double farads) {
  const double f = farads * spread(0.03);
  c_[a][a] += f;
  c_[b][b] += f;
  c_[a][b] -= f;
  c_[b][a] -= f;
}

void AnalogNet::closed(int a, int b, bool on, double onOhms, double offOhms) { r(a, b, on ? onOhms : offOhms); }

void AnalogNet::pot(int a, int wiper, int b, double ohms, double position, double endOhms) {
  const double x = std::clamp(position, 0.0, 1.0);
  r(a, wiper, std::max(endOhms, ohms * x));
  r(wiper, b, std::max(endOhms, ohms * (1.0 - x)));
}

void AnalogNet::pot(int a, int wiper, int b, int tap, double ohms, double position, double endOhms) {
  const double x = std::clamp(position, 0.0, 1.0), half = 0.5 * ohms;
  if (x < 0.5) {
    r(a, wiper, std::max(endOhms, ohms * x));
    r(wiper, tap, std::max(endOhms, half - ohms * x));
    r(tap, b, half);
  } else {
    r(a, tap, half);
    r(tap, wiper, std::max(endOhms, ohms * x - half));
    r(wiper, b, std::max(endOhms, ohms * (1.0 - x)));
  }
}

int AnalogNet::opamp(int plus, int minus, const OpAmp& type, double supplyVolts) {
  assert(amps_ < kMaxOpAmps);
  const int out = node();
  amp_[static_cast<std::size_t>(amps_++)] = {plus, minus, out, type, supplyVolts};
  r(plus, minus, type.inputOhms);
  return out;
}

int AnalogNet::follower(int plus, const OpAmp& type, double supplyVolts) {
  return opamp(plus, nodes_, type, supplyVolts);
}

int AnalogNet::input(double sourceOhms) {
  in_ = node();
  source_ = sourceOhms;
  return in_;
}

StateSpace::StateSpace(const AnalogNet& net) {
  constexpr int kAll = kMaxOpAmps + kMaxNodes;
  const int k = net.amps_, all = k + net.nodes_ - 1;
  amps = k;
  double m[kAll + 1][kAll + 1] = {};
  double e[kAll][kAll] = {};
  const auto at = [k](int node) { return k + node - 1; };
  for (int i = 1; i < net.nodes_; ++i)
    for (int j = 1; j < net.nodes_; ++j) {
      m[at(i)][at(j)] = -net.g_[i][j];
      e[at(i)][at(j)] = net.c_[i][j];
    }
  m[at(net.in_)][at(net.in_)] -= 1.0 / net.source_;
  m[at(net.in_)][all] += 1.0 / net.source_;
  for (int i = 0; i < k; ++i) {
    const AnalogNet::Amp& amp = net.amp_[static_cast<std::size_t>(i)];
    const double w = 2.0 * kPi * amp.type.unityHz, g = 1.0 / amp.type.ohms;
    if (amp.plus != kGround) m[i][at(amp.plus)] += w;
    if (amp.minus != kGround) m[i][at(amp.minus)] -= w;
    m[i][i] = -w / amp.type.gain;
    m[at(amp.out)][at(amp.out)] -= g;
    m[at(amp.out)][i] += g;
    const std::size_t s = static_cast<std::size_t>(i);
    limit[s] = amp.supply - amp.type.drop;
    knee[s] = amp.type.knee;
    slew[s] = amp.type.slew;
  }
  m[all][at(net.out_)] = 1.0;

  int states[kAll], count = k;
  bool algebraic[kAll] = {};
  double original[kAll] = {}, charge[kAll];
  bool open[kAll] = {};
  for (int i = 0; i < k; ++i) {
    states[i] = i;
    charge[i] = 1.0;
  }
  for (int i = k; i < all; ++i) {
    original[i] = e[i][i];
    open[i] = true;
  }
  for (;;) {
    int p = -1;
    for (int i = k; i < all; ++i)
      if (open[i] && e[i][i] > 1e-9 * original[i] && (p < 0 || e[i][i] > e[p][p])) p = i;
    if (p < 0) break;
    open[p] = false;
    assert(count < kMaxStates);
    charge[count] = e[p][p];
    states[count++] = p;
    for (int i = k; i < all; ++i) {
      if (!open[i] || e[i][p] == 0.0) continue;
      const double f = e[i][p] / e[p][p];
      for (int j = k; j < all; ++j)
        if (open[j]) e[i][j] -= f * e[p][j];
      for (int j = 0; j <= all; ++j) m[i][j] -= f * m[p][j];
      for (int j = 0; j <= all; ++j) m[j][i] -= f * m[j][p];
    }
    for (int i = k; i < all; ++i) e[i][p] = e[p][i] = 0.0;
  }
  for (int i = k; i < all; ++i) algebraic[i] = open[i];

  for (int p = k; p < all; ++p) {
    if (!algebraic[p]) continue;
    int columns[kAll + 1], used = 0;
    for (int j = 0; j <= all; ++j)
      if (j != p && m[p][j] != 0.0) columns[used++] = j;
    const double inverse = 1.0 / m[p][p];
    for (int i = 0; i <= all; ++i) {
      if (i == p || m[i][p] == 0.0) continue;
      const double f = m[i][p] * inverse;
      for (int j = 0; j < used; ++j) m[i][columns[j]] -= f * m[p][columns[j]];
      m[i][p] = 0.0;
    }
    for (int j = 0; j <= all; ++j) m[p][j] = 0.0;
  }

  n = count;
  for (int i = 0; i < n; ++i) {
    const double scale = 1.0 / charge[i];
    for (int j = 0; j < n; ++j) a[i][j] = m[states[i]][states[j]] * scale;
    b[i] = m[states[i]][all] * scale;
    c[i] = m[all][states[i]];
  }
  d = m[all][all];
}

Response::Response(const StateSpace& s) : n_(s.n), d_(s.d) {
  for (int i = 0; i < n_; ++i) {
    for (int j = 0; j < n_; ++j) h_[i][j] = s.a[i][j];
    b_[i] = s.b[i];
    c_[i] = s.c[i];
  }
  for (int k = 0; k + 2 < n_; ++k) {
    double v[kMaxStates], norm = 0.0;
    for (int i = k + 1; i < n_; ++i) norm += h_[i][k] * h_[i][k];
    norm = std::sqrt(norm);
    if (norm == 0.0) continue;
    for (int i = k + 1; i < n_; ++i) v[i] = h_[i][k];
    v[k + 1] += std::copysign(norm, v[k + 1]);
    double vv = 0.0;
    for (int i = k + 1; i < n_; ++i) vv += v[i] * v[i];
    const double scale = 2.0 / vv;
    for (int j = k; j < n_; ++j) {
      double t = 0.0;
      for (int i = k + 1; i < n_; ++i) t += v[i] * h_[i][j];
      t *= scale;
      for (int i = k + 1; i < n_; ++i) h_[i][j] -= t * v[i];
    }
    for (int i = 0; i < n_; ++i) {
      double t = 0.0;
      for (int j = k + 1; j < n_; ++j) t += h_[i][j] * v[j];
      t *= scale;
      for (int j = k + 1; j < n_; ++j) h_[i][j] -= t * v[j];
    }
    double tb = 0.0, tc = 0.0;
    for (int i = k + 1; i < n_; ++i) {
      tb += v[i] * b_[i];
      tc += v[i] * c_[i];
    }
    for (int i = k + 1; i < n_; ++i) {
      b_[i] -= tb * scale * v[i];
      c_[i] -= tc * scale * v[i];
    }
  }
}

template <typename V, typename M>
ANALOGPACK_INLINE void Response::several(const double* hz, double* out) const {
  constexpr int kLanes = sizeof(V) / sizeof(double);
  constexpr V kNull = {};
  V re[kMaxStates][kMaxStates + 1], im[kMaxStates][kMaxStates + 1], xr[kMaxStates], xi[kMaxStates];
  V w;
  std::memcpy(&w, hz, sizeof(V));
  w *= (2.0 * kPi - kNull);
  for (int i = 0; i < n_; ++i) {
    for (int j = std::max(0, i - 1); j < n_; ++j) {
      re[i][j] = (-h_[i][j] - kNull);
      im[i][j] = V{};
    }
    im[i][i] = w;
    re[i][n_] = (b_[i] - kNull);
    im[i][n_] = V{};
  }
  for (int i = 0; i + 1 < n_; ++i) {
    V* const ar = re[i];
    V* const ai = im[i];
    V* const rr = re[i + 1];
    V* const ri = im[i + 1];
    const M swap = rr[i] * rr[i] + ri[i] * ri[i] > ar[i] * ar[i] + ai[i] * ai[i];
    for (int j = i; j <= n_; ++j) {
      const V r = ar[j], s = ai[j];
      ar[j] = ANALOGPACK_PICK(swap, rr[j], r);
      ai[j] = ANALOGPACK_PICK(swap, ri[j], s);
      rr[j] = ANALOGPACK_PICK(swap, r, rr[j]);
      ri[j] = ANALOGPACK_PICK(swap, s, ri[j]);
    }
    const V s = 1.0 / (ar[i] * ar[i] + ai[i] * ai[i]);
    const V fr = (rr[i] * ar[i] + ri[i] * ai[i]) * s, fi = (ri[i] * ar[i] - rr[i] * ai[i]) * s;
    for (int j = i + 1; j <= n_; ++j) {
      rr[j] -= fr * ar[j] - fi * ai[j];
      ri[j] -= fr * ai[j] + fi * ar[j];
    }
  }
  V yr = (d_ - kNull), yi = {};
  for (int i = n_ - 1; i >= 0; --i) {
    V sr = re[i][n_], si = im[i][n_];
    for (int j = i + 1; j < n_; ++j) {
      sr -= re[i][j] * xr[j] - im[i][j] * xi[j];
      si -= re[i][j] * xi[j] + im[i][j] * xr[j];
    }
    const V s = 1.0 / (re[i][i] * re[i][i] + im[i][i] * im[i][i]);
    xr[i] = (sr * re[i][i] + si * im[i][i]) * s;
    xi[i] = (si * re[i][i] - sr * im[i][i]) * s;
    yr += (c_[i] - kNull) * xr[i];
    yi += (c_[i] - kNull) * xi[i];
  }
  const V power = yr * yr + yi * yi;
  for (int k = 0; k < kLanes; ++k) out[k] = power[k];
}

double Response::power(double hz) const {
  const double both[2] = {hz, hz};
  double out[2];
  several<V2, M2>(both, out);
  return out[0];
}

#ifdef ANALOGPACK_SIMD_AVX2
ANALOGPACK_TARGET_AVX2 void Response::four(const double* hz, double* out) const { several<V4, M4>(hz, out); }
#else
void Response::four(const double* hz, double* out) const {
  several<V2, M2>(hz, out);
  several<V2, M2>(hz + 2, out + 2);
}
#endif

void Response::power(const double* hz, int count, double* out) const {
  int done = 0;
#ifdef ANALOGPACK_SIMD_AVX2
  const bool wide = simd::level() == simd::Level::Avx2;
#else
  const bool wide = true;
#endif
  for (; wide && done + 4 <= count; done += 4) four(hz + done, out + done);
  for (; done < count; ++done) out[done] = power(hz[done]);
}

Hold::Hold(int oversampling) {
  const double top = 2.0 * kPi * 0.46 / oversampling;
  double normal[kTaps][kTaps] = {}, right[2][kTaps] = {};
  const auto add = [&](double w, double weight) {
    const std::complex<double> j(0.0, 1.0), z = std::exp(-j * w);
    std::complex<double> slope = 0.0, bend = 0.0;
    if (w > 0.0) {
      const std::complex<double> mean = (1.0 - z) / (j * w), centre = (mean - z) / (j * w);
      const std::complex<double> p = mean - 1.0, q = centre - 0.5;
      slope = 72.0 * (p / 4.0 - q / 3.0);
      bend = 72.0 * (q / 2.0 - p / 3.0);
    }
    for (int r = 0; r < kTaps; ++r) {
      for (int c = 0; c < kTaps; ++c) normal[r][c] += weight * std::cos(w * (r - c));
      const std::complex<double> tap = std::exp(j * (w * r));
      right[0][r] += weight * (tap * slope).real();
      right[1][r] += weight * (tap * bend).real();
    }
  };
  add(0.0, 1e4);
  for (int i = 1; i <= 64; ++i) add(top * i / 64.0, 1.0);
  for (int i = 1; i <= 32; ++i) add(top + (kPi - top) * i / 32.0, 1e-7);
  for (int p = 0; p < kTaps; ++p)
    for (int r = p + 1; r < kTaps; ++r) {
      const double f = normal[r][p] / normal[p][p];
      for (int c = p; c < kTaps; ++c) normal[r][c] -= f * normal[p][c];
      right[0][r] -= f * right[0][p];
      right[1][r] -= f * right[1][p];
    }
  for (int which = 0; which < 2; ++which) {
    std::array<double, kTaps>& x = which == 0 ? beta : gamma;
    double sum = 0.0;
    for (int r = kTaps - 1; r >= 0; --r) {
      double v = right[which][r];
      for (int c = r + 1; c < kTaps; ++c) v -= normal[r][c] * x[static_cast<std::size_t>(c)];
      x[static_cast<std::size_t>(r)] = v / normal[r][r];
      sum += x[static_cast<std::size_t>(r)];
    }
    for (double& v : x) v -= sum / kTaps;
  }
}

namespace {
using Matrix = double[kMaxStates][kMaxStates];

template <typename V>
ANALOGPACK_INLINE void multiplyWith(int n, const Matrix& a, const Matrix& b, Matrix& out) {
  static_assert(kMaxStates % 8 == 0);
  constexpr int kLanes = sizeof(V) / sizeof(double), kVectors = 8 / kLanes;
  alignas(32) Matrix result;
  for (int j = 0; j < n; j += 8)
    for (int i = 0; i < n; i += 2) {
      V first[kVectors] = {}, second[kVectors] = {};
      for (int k = 0; k < n; ++k) {
        const V f = a[i][k] - V{}, s = a[i + 1][k] - V{};
        V from[kVectors];
        std::memcpy(from, b[k] + j, sizeof(from));
        for (int v = 0; v < kVectors; ++v) {
          first[v] += f * from[v];
          second[v] += s * from[v];
        }
      }
      std::memcpy(result[i] + j, first, sizeof(first));
      std::memcpy(result[i + 1] + j, second, sizeof(second));
    }
  std::memcpy(out, result, sizeof(double) * kMaxStates * static_cast<std::size_t>(n));
}

void multiplyPlain(int n, const Matrix& a, const Matrix& b, Matrix& out) { multiplyWith<V2>(n, a, b, out); }
#ifdef ANALOGPACK_SIMD_AVX2
ANALOGPACK_TARGET_AVX2 void multiplyAvx(int n, const Matrix& a, const Matrix& b, Matrix& out) {
  multiplyWith<V4>(n, a, b, out);
}
#endif

void multiply(int n, const Matrix& a, const Matrix& b, Matrix& out) {
#ifdef ANALOGPACK_SIMD_AVX2
  if (simd::level() == simd::Level::Avx2) return multiplyAvx(n, a, b, out);
#endif
  multiplyPlain(n, a, b, out);
}

void apply(int n, const Matrix& a, const double* x, double* out) {
  for (int i = 0; i < n; ++i) {
    double sum = 0.0;
    for (int j = 0; j < n; ++j) sum += a[i][j] * x[j];
    out[i] = sum;
  }
}

}

void Step::build(const StateSpace& s, double seconds) {
  n = s.n;
  amps = s.amps;
  double norm = 0.0;
  for (int i = 0; i < n; ++i) {
    double sum = 0.0;
    for (int j = 0; j < n; ++j) sum += std::fabs(s.a[i][j]);
    norm = std::max(norm, sum);
  }
  int halvings = 0;
  double h = seconds;
  while (norm * h > 0.25 && halvings < 40) {
    h *= 0.5;
    ++halvings;
  }

  Matrix a = {}, a2 = {}, t = {}, f = {};
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j) a[i][j] = s.a[i][j] * h;

  multiply(n, a, a, a2);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j) t[i][j] = a[i][j] / 5040.0 + (i == j ? 1.0 / 720.0 : 0.0);
  multiply(n, a2, t, t);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j) t[i][j] += a[i][j] / 120.0 + (i == j ? 1.0 / 24.0 : 0.0);
  multiply(n, a2, t, t);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j) t[i][j] += a[i][j] / 6.0 + (i == j ? 0.5 : 0.0);
  multiply(n, a2, t, f);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j) f[i][j] += a[i][j];

  double j0[kMaxStates], j1[kMaxStates], j2[kMaxStates], p[kMaxOpAmps][kMaxStates];
  const auto series = [&](const double* from, double* r0, double* r1, double* r2) {
    double term[kMaxStates], next[kMaxStates];
    for (int i = 0; i < n; ++i) {
      term[i] = from[i] * h;
      r0[i] = term[i];
      if (r1) r1[i] = term[i] / 2.0;
      if (r2) r2[i] = term[i] / 3.0;
    }
    for (int k = 1; k <= 8; ++k) {
      apply(n, a, term, next);
      for (int i = 0; i < n; ++i) {
        term[i] = next[i] / k;
        r0[i] += term[i] / (k + 1);
        if (r1) r1[i] += term[i] / (k + 2);
        if (r2) r2[i] += term[i] / (k + 3);
      }
    }
  };
  series(s.b, j0, j1, j2);
  for (int k = 0; k < amps; ++k) {
    double unit[kMaxStates] = {};
    unit[k] = 1.0;
    series(unit, p[k], nullptr, nullptr);
  }
  for (int step = 0; step < halvings; ++step) {
    double t1[kMaxStates], t2[kMaxStates], x[kMaxStates];

    for (int i = 0; i < n; ++i) x[i] = 0.25 * j2[i] + 0.5 * j1[i] + 0.25 * j0[i];
    apply(n, f, x, t2);
    for (int i = 0; i < n; ++i) j2[i] = 0.25 * j2[i] + x[i] + t2[i];
    for (int i = 0; i < n; ++i) x[i] = 0.5 * (j1[i] + j0[i]);
    apply(n, f, x, t1);
    for (int i = 0; i < n; ++i) j1[i] = 0.5 * j1[i] + x[i] + t1[i];
    apply(n, f, j0, x);
    for (int i = 0; i < n; ++i) j0[i] += j0[i] + x[i];
    for (int k = 0; k < amps; ++k) {
      apply(n, f, p[k], x);
      for (int i = 0; i < n; ++i) p[k][i] += p[k][i] + x[i];
    }
    multiply(n, f, f, t);
    for (int i = 0; i < n; ++i)
      for (int j = 0; j < n; ++j) f[i][j] = 2.0 * f[i][j] + t[i][j];
  }

  std::memset(m, 0, sizeof(m));
  std::memset(push, 0, sizeof(push));
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) m[j][i] = f[i][j] + (i == j ? 1.0 : 0.0);
  for (int i = 0; i < n; ++i) {
    m[n][i] = j0[i];
    m[n + 1][i] = j1[i];
    m[n + 2][i] = j2[i];
  }
  for (int j = 0; j < n + 3; ++j) {
    double sum = 0.0;
    for (int i = 0; i < n; ++i) sum += s.c[i] * m[j][i];
    m[j][n] = sum;
  }
  m[n][n] += s.d;
  for (int k = 0; k < amps; ++k) {
    double sum = 0.0;
    for (int i = 0; i < n; ++i) {
      push[k][i] = p[k][i];
      sum += s.c[i] * p[k][i];
    }
    push[k][n] = sum;
  }
  limit = s.limit;
  knee = s.knee;
  ampColumns = 0;
  for (int k = 0; k < amps; ++k) {
    rise[static_cast<std::size_t>(k)] = s.slew[static_cast<std::size_t>(k)] * seconds;
    double largest = 0.0;
    for (int i = 0; i <= n; ++i) largest = std::max(largest, std::fabs(m[k][i]));
    if (largest > 1e-6) ampColumns |= 1u << k;
  }
}

}
