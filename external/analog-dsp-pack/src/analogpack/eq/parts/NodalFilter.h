#pragma once

#include "analogpack/eq/parts/Stereo2.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>
#include <vector>

namespace analogpack::channeleq {
inline constexpr int kGnd = -1, kIn = -2;

template <int K, int U, int Y>
struct StateSpace {
  D2 a[K][K] = {}, b[K][U] = {}, c[Y][K] = {}, d[Y][U] = {};
};

template <int K, int U, int Y>
inline void advance(const StateSpace<K, U, Y>& f, D2 (&x)[K], const std::array<D2, static_cast<std::size_t>(U)>& u) {
  static_assert(K % 2 == 0, "gerade Zahl von Speicherbauteilen");
  const auto start = [&f, &u](int r) {
    D2 s = f.b[r][0] * u[0];
    for (int i = 1; i < U; ++i) s += f.b[r][i] * u[static_cast<std::size_t>(i)];
    return s;
  };
  D2 next[K];
  int r = 0;
  for (; r + 4 <= K; r += 4) {
    const auto &a0 = f.a[r], &a1 = f.a[r + 1], &a2 = f.a[r + 2], &a3 = f.a[r + 3];
    D2 s0 = start(r), s1 = start(r + 1), s2 = start(r + 2), s3 = start(r + 3);
    for (int k = 0; k < K; ++k) {
      const D2 v = x[k];
      s0 += a0[k] * v;
      s1 += a1[k] * v;
      s2 += a2[k] * v;
      s3 += a3[k] * v;
    }
    next[r] = s0;
    next[r + 1] = s1;
    next[r + 2] = s2;
    next[r + 3] = s3;
  }
  for (; r + 2 <= K; r += 2) {
    const auto &a0 = f.a[r], &a1 = f.a[r + 1];
    D2 s0 = start(r), s1 = start(r + 1);
    for (int k = 0; k < K; ++k) {
      const D2 v = x[k];
      s0 += a0[k] * v;
      s1 += a1[k] * v;
    }
    next[r] = s0;
    next[r + 1] = s1;
  }
  std::copy(std::begin(next), std::end(next), std::begin(x));
}

template <int K, int U, int Y, int MaxNodes = 16>
class Nodal {
public:
  explicit Nodal(double rate) : rate_(rate) {}

  int node() { return nodes_++; }
  void r(int a, int b, double ohm) { conductance(a, b, 1.0 / ohm); }
  void c(int a, int b, double farad) {
    const double g = 2.0 * farad * rate_;
    conductance(a, b, g);
    stores_[static_cast<std::size_t>(count_++)] = {a, b, g, false};
  }
  void l(int a, int b, double henry) {
    const double g = 1.0 / (2.0 * henry * rate_);
    conductance(a, b, g);
    stores_[static_cast<std::size_t>(count_++)] = {a, b, g, true};
  }

  void gm(int collector, int emitter, int base, double siemens) {
    if (collector >= 0) add(collector, base, siemens), add(collector, emitter, -siemens);
    if (emitter >= 0) add(emitter, base, -siemens), add(emitter, emitter, siemens);
  }

  void follower(int in, int out, double ohm, double gain = 1.0) {
    add(out, out, 1.0 / ohm);
    add(out, in, -gain / ohm);
  }

  void drive(int control, int to, double siemens) { add(to, control, -siemens); }

  void inject(int number, int from, int to, double scale = 1.0) {
    if (from >= 0) source_[at(from)][at(number)] -= scale;
    if (to >= 0) source_[at(to)][at(number)] += scale;
  }
  void probe(int number, int a, int b = kGnd, double scale = 1.0) { probes_[at(number)] = {a, b, scale}; }

  double storeConductance(int k) const { return stores_[at(k)].g; }

  double omega(double hz) const { return 2.0 * rate_ * std::tan(kPi * hz / rate_); }

  double warped(double value, double hz) const { return value * 2.0 * kPi * hz / omega(hz); }

  void warpResonance(double& henry, double& farad, double hz) const {
    const double resonance = 1.0 / std::sqrt(henry * farad), w = 2.0 * kPi * hz;
    const double x = w * henry - 1.0 / (w * farad);
    const double w0 = omega(resonance / (2.0 * kPi)), w1 = omega(hz);
    henry = x / (w1 - w0 * w0 / w1);
    farad = 1.0 / (w0 * w0 * henry);
  }

  void build(StateSpace<K, U, Y>& f) const {
    constexpr int kRight = K + U;
    double m[kMaxNodes][kMaxNodes + kRight] = {};
    const int n = nodes_;
    for (int i = 0; i < n; ++i) {
      for (int j = 0; j < n; ++j) m[i][j] = g_[at(i)][at(j)];
      for (int u = 0; u < U; ++u) m[i][n + K + u] = source_[at(i)][at(u)];
    }
    for (int k = 0; k < K; ++k) {
      const Store& s = stores_[at(k)];
      const double flow = s.inductor ? -1.0 : s.g;
      if (s.a >= 0) m[s.a][n + k] += flow;
      if (s.b >= 0) m[s.b][n + k] -= flow;
    }
    const int width = n + kRight;
    for (int k = 0; k < n; ++k) {
      int pivot = k;
      for (int i = k + 1; i < n; ++i)
        if (std::fabs(m[i][k]) > std::fabs(m[pivot][k])) pivot = i;
      if (pivot != k)
        for (int j = k; j < width; ++j) std::swap(m[k][j], m[pivot][j]);
      const double inverse = 1.0 / m[k][k];
      for (int j = k + 1; j < width; ++j) m[k][j] *= inverse;
      for (int i = 0; i < n; ++i) {
        const double factor = m[i][k];
        if (i == k || factor == 0.0) continue;
        for (int j = k + 1; j < width; ++j) m[i][j] -= factor * m[k][j];
      }
    }

    const auto across = [&](int a, int b, int column) {
      const auto v = [&](int x) { return x >= 0 ? m[x][n + column] : x == kIn && column == K ? 1.0 : 0.0; };
      return v(a) - v(b);
    };
    for (int i = 0; i < K; ++i) {
      const Store& s = stores_[at(i)];
      const double scale = s.inductor ? 2.0 * s.g : 2.0;
      for (int j = 0; j < K; ++j) f.a[i][j] = both(scale * across(s.a, s.b, j) + (i == j ? (s.inductor ? 1.0 : -1.0) : 0.0));
      for (int u = 0; u < U; ++u) f.b[i][u] = both(scale * across(s.a, s.b, K + u));
    }
    for (int y = 0; y < Y; ++y) {
      const Probe& p = probes_[at(y)];
      for (int j = 0; j < K; ++j) f.c[y][j] = both(p.scale * across(p.a, p.b, j));
      for (int u = 0; u < U; ++u) f.d[y][u] = both(p.scale * across(p.a, p.b, K + u));
    }
  }

private:
  static constexpr int kMaxNodes = MaxNodes;
  static constexpr double kPi = 3.14159265358979323846;
  struct Store {
    int a = kGnd, b = kGnd;
    double g = 0.0;
    bool inductor = false;
  };
  struct Probe {
    int a = kGnd, b = kGnd;
    double scale = 1.0;
  };
  static std::size_t at(int i) { return static_cast<std::size_t>(i); }
  void add(int row, int column, double g) {
    if (row < 0 || row >= kMaxNodes) return;
    if (column >= 0) g_[at(row)][at(column)] += g;
    else if (column == kIn) source_[at(row)][0] -= g;
  }
  void conductance(int a, int b, double g) {
    if (a >= 0) add(a, a, g), add(a, b, -g);
    if (b >= 0) add(b, b, g), add(b, a, -g);
  }
  double rate_;
  int nodes_ = 0, count_ = 0;
  std::array<std::array<double, kMaxNodes>, kMaxNodes> g_{};
  std::array<std::array<double, static_cast<std::size_t>(U)>, kMaxNodes> source_{};
  std::array<Store, static_cast<std::size_t>(K)> stores_{};
  std::array<Probe, static_cast<std::size_t>(Y)> probes_{};
};

template <int K>
class PowerResponse {
public:
  template <int U, int Y>
  void set(const StateSpace<K, U, Y>& f, int y) {
    for (int r = 0; r < K; ++r) {
      for (int c = 0; c < K; ++c) a_[r][c] = f.a[r][c][0] - (r == c ? 1.0 : 0.0);
      b_[r] = f.b[r][0][0];
      c_[r] = f.c[y][r][0];
    }
    d_ = f.d[y][0][0];

    for (int k = 0; k + 2 < K; ++k) {
      int pivot = k + 1;
      for (int i = k + 2; i < K; ++i)
        if (std::fabs(a_[i][k]) > std::fabs(a_[pivot][k])) pivot = i;
      if (a_[pivot][k] == 0.0) continue;
      if (pivot != k + 1) {
        for (int j = 0; j < K; ++j) std::swap(a_[k + 1][j], a_[pivot][j]);
        for (int i = 0; i < K; ++i) std::swap(a_[i][k + 1], a_[i][pivot]);
        std::swap(b_[k + 1], b_[pivot]);
        std::swap(c_[k + 1], c_[pivot]);
      }
      for (int i = k + 2; i < K; ++i) {
        const double factor = a_[i][k] / a_[k + 1][k];
        for (int j = k; j < K; ++j) a_[i][j] -= factor * a_[k + 1][j];
        b_[i] -= factor * b_[k + 1];
        for (int r = 0; r < K; ++r) a_[r][k + 1] += factor * a_[r][i];
        c_[k + 1] += factor * c_[i];
        a_[i][k] = 0.0;
      }
    }
  }

  D2 operator()(D2 re, D2 im) const {
    D2 mr[K][K], mi[K][K], xr[K], xi[K];
    for (int r = 0; r < K; ++r) {
      for (int c = r > 0 ? r - 1 : 0; c < K; ++c) mr[r][c] = both(-a_[r][c]), mi[r][c] = D2{};
      mr[r][r] += re;
      mi[r][r] += im;
      xr[r] = both(b_[r]);
      xi[r] = D2{};
    }
    for (int k = 0; k + 1 < K; ++k) {
      const D2 here = mr[k][k] * mr[k][k] + mi[k][k] * mi[k][k];
      const D2 below = mr[k + 1][k] * mr[k + 1][k] + mi[k + 1][k] * mi[k + 1][k];
      const auto exchange = below > here;
      const auto order = [&exchange](D2& a, D2& b) {
        const D2 first = vec::select(exchange, b, a);
        b = vec::select(exchange, a, b);
        a = first;
      };
      for (int c = k; c < K; ++c) order(mr[k][c], mr[k + 1][c]), order(mi[k][c], mi[k + 1][c]);
      order(xr[k], xr[k + 1]);
      order(xi[k], xi[k + 1]);
      const D2 pr = mr[k][k], pi = mi[k][k], qr = mr[k + 1][k], qi = mi[k + 1][k];
      const D2 inverse = 1.0 / (pr * pr + pi * pi);
      const D2 fr = (qr * pr + qi * pi) * inverse, fi = (qi * pr - qr * pi) * inverse;
      for (int c = k + 1; c < K; ++c) {
        mr[k + 1][c] -= fr * mr[k][c] - fi * mi[k][c];
        mi[k + 1][c] -= fr * mi[k][c] + fi * mr[k][c];
      }
      xr[k + 1] -= fr * xr[k] - fi * xi[k];
      xi[k + 1] -= fr * xi[k] + fi * xr[k];
    }
    D2 yr = both(d_), yi{};
    for (int r = K - 1; r >= 0; --r) {
      D2 sr = xr[r], si = xi[r];
      for (int c = r + 1; c < K; ++c) {
        sr -= mr[r][c] * xr[c] - mi[r][c] * xi[c];
        si -= mr[r][c] * xi[c] + mi[r][c] * xr[c];
      }
      const D2 inverse = 1.0 / (mr[r][r] * mr[r][r] + mi[r][r] * mi[r][r]);
      xr[r] = (sr * mr[r][r] + si * mi[r][r]) * inverse;
      xi[r] = (si * mr[r][r] - sr * mi[r][r]) * inverse;
      yr += c_[r] * xr[r];
      yi += c_[r] * xi[r];
    }
    return yr * yr + yi * yi;
  }

private:
  double a_[K][K] = {}, b_[K] = {}, c_[K] = {}, d_ = 0.0;
};

template <int K, std::size_t Keys>
class StageCurve {
public:

  template <typename Build>
  const std::vector<double>& get(const std::array<float, Keys>& key, const std::vector<D2>& re, const std::vector<D2>& im,
                                 Build build) {
    if (!built_ || key != key_) {
      build(response_);
      key_ = key;
      built_ = true;
      drawn_ = false;
    }
    if (!drawn_) {
      power_.resize(re.size() * 2);
      for (std::size_t i = 0; i < re.size(); ++i) {
        const D2 p = response_(re[i], im[i]);
        power_[2 * i] = p[0];
        power_[2 * i + 1] = p[1];
      }
      drawn_ = true;
    }
    return power_;
  }
  void gridChanged() { drawn_ = false; }

private:
  PowerResponse<K> response_;
  std::array<float, Keys> key_{};
  std::vector<double> power_;
  bool built_ = false, drawn_ = false;
};

}
