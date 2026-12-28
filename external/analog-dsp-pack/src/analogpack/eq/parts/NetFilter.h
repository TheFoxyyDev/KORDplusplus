#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>

namespace analogpack::channeleq {
using Cx = std::complex<double>;
inline constexpr double kPiD = 3.14159265358979323846;

class Net {
public:
  static constexpr int kGround = 0, kSource = 1, kSource2 = 2;

  Cx source2 = 0.0;

  int node() { return nodes_++; }
  void r(int a, int b, double ohm) { parts_[static_cast<std::size_t>(count_++)] = {a, b, 1.0 / ohm, 0.0}; }
  void c(int a, int b, double farad) { parts_[static_cast<std::size_t>(count_++)] = {a, b, 0.0, farad}; }

  Cx solve(double hz, int out) const {
    const int n = nodes_ - kFixed;
    std::array<std::array<Cx, kMax + 1>, kMax> m{};
    const std::array<Cx, kFixed> fixed = {0.0, 1.0, source2};
    const double w = 2.0 * kPiD * hz;
    const auto stamp = [&](int row, int other, Cx y) {
      if (row < kFixed) return;
      auto& line = m[static_cast<std::size_t>(row - kFixed)];
      line[static_cast<std::size_t>(row - kFixed)] += y;
      if (other < kFixed) line[static_cast<std::size_t>(n)] += y * fixed[static_cast<std::size_t>(other)];
      else line[static_cast<std::size_t>(other - kFixed)] -= y;
    };
    for (int i = 0; i < count_; ++i) {
      const Part& p = parts_[static_cast<std::size_t>(i)];
      const Cx y(p.g, w * p.c);
      stamp(p.a, p.b, y);
      stamp(p.b, p.a, y);
    }

    for (int k = 0; k < n; ++k)
      for (int i = k + 1; i < n; ++i) {
        const Cx f = at(m, i, k) / at(m, k, k);
        if (f == Cx(0.0)) continue;
        for (int j = k + 1; j <= n; ++j) at(m, i, j) -= f * at(m, k, j);
      }
    std::array<Cx, kMax> v{};
    for (int i = n - 1; i >= 0; --i) {
      Cx s = at(m, i, n);
      for (int j = i + 1; j < n; ++j) s -= at(m, i, j) * v[static_cast<std::size_t>(j)];
      v[static_cast<std::size_t>(i)] = s / at(m, i, i);
    }
    return v[static_cast<std::size_t>(out - kFixed)];
  }

private:
  static constexpr int kFixed = 3, kMax = 10, kParts = 32;
  struct Part {
    int a, b;
    double g, c;
  };
  using Matrix = std::array<std::array<Cx, kMax + 1>, kMax>;
  static Cx& at(Matrix& m, int i, int j) { return m[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)]; }
  std::array<Part, kParts> parts_{};
  int count_ = 0;
  int nodes_ = kFixed;
};

struct Section {
  double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

  Cx at(Cx zInverse) const {
    return (b0 + zInverse * (b1 + zInverse * b2)) / (1.0 + zInverse * (a1 + zInverse * a2));
  }

  bool minimumPhase() const {
    const auto inside = [](double c1, double c2) { return std::fabs(c2) < 1.0 && std::fabs(c1) < 1.0 + c2; };
    return b0 > 0.0 && inside(a1, a2) && inside(b1 / b0, b2 / b0);
  }
};

struct Spectral {
  double c1 = 0.0, c2 = 0.0, power = 1.0;
};
inline Spectral factorize(double d1, double d2, double unit) {
  std::array<Cx, 2> inverse;
  const double a = d1 / unit, b = d2 / (unit * unit);
  const Cx root = std::sqrt(Cx(a * a - 4.0 * b));
  const Cx big = 0.5 * (a >= 0.0 ? -a - root : -a + root);
  inverse[0] = big;
  inverse[1] = std::abs(big) > 0.0 ? b / big : Cx(0.0);
  std::array<Cx, 2> q;
  Spectral f;
  Cx scale = 1.0;
  for (std::size_t k = 0; k < 2; ++k) {
    Cx w = -inverse[k];
    if (std::fabs(w.imag()) <= 1e-12 * std::abs(w)) w = w.real() > -0.999 ? w.real() : -w.real();

    const Cx r = std::sqrt(1.0 + w);
    q[k] = (r - 1.0) / (r + 1.0);
    scale *= (1.0 + r) * (1.0 + r) / 4.0;
  }
  f.c1 = -(q[0] + q[1]).real();
  f.c2 = (q[0] * q[1]).real();
  f.power = scale.real();
  return f;
}

template <int kPoints, typename Value, typename Frequency>
Section fitPoints(const Value& value, const Frequency& frequency, double rate, double centre, int order,
                  int points = kPoints) {
  constexpr int kMaxUnknowns = 5;
  const auto sine = [rate](double hz) {
    const double x = std::sin(kPiD * std::min(hz / rate, 0.5));
    return x * x;
  };
  const int unknowns = order == 2 ? 5 : 3;
  const double unit = sine(centre);
  std::array<double, static_cast<std::size_t>(kPoints)> h{}, p{}, den{};
  den.fill(1.0);
  for (int i = 0; i < points; ++i) {
    const auto k = static_cast<std::size_t>(i);
    h[k] = std::norm(value(i));
    p[k] = sine(frequency(i)) / unit;
  }
  std::array<double, kMaxUnknowns> x{};
  for (int pass = 0; pass < 6; ++pass) {
    double m[kMaxUnknowns + 1][kPoints];
    for (int i = 0; i < points; ++i) {
      const auto k = static_cast<std::size_t>(i);
      const double weight = 1.0 / (h[k] * std::max(std::fabs(den[k]), 1e-9));
      const std::array<double, kMaxUnknowns> row = {1.0, p[k], -h[k] * p[k], p[k] * p[k], -h[k] * p[k] * p[k]};
      for (int c = 0; c <= unknowns; ++c) m[c][i] = weight * (c == unknowns ? h[k] : row[static_cast<std::size_t>(c)]);
    }
    double r[kMaxUnknowns][kMaxUnknowns + 1] = {};
    const auto dot = [&m, points](int a, int b) {
      double sum = 0.0;
      for (int i = 0; i < points; ++i) sum += m[a][i] * m[b][i];
      return sum;
    };
    for (int c = 0; c < unknowns; ++c) {
      const double before = dot(c, c);
      for (int twice = 0; twice < 2; ++twice)
        for (int q = 0; q < c; ++q) {
          const double f = dot(q, c);
          r[q][c] += f;
          for (int i = 0; i < points; ++i) m[c][i] -= f * m[q][i];
        }
      const double after = dot(c, c);

      const double inverse = after > before * 1e-20 ? 1.0 / std::sqrt(after) : 0.0;
      r[c][c] = inverse > 0.0 ? 1.0 / inverse : 0.0;
      for (int i = 0; i < points; ++i) m[c][i] *= inverse;
      r[c][unknowns] = dot(c, unknowns);
    }
    for (int c = unknowns - 1; c >= 0; --c) {
      double sum = r[c][unknowns];
      for (int j = c + 1; j < unknowns; ++j) sum -= r[c][j] * x[static_cast<std::size_t>(j)];
      x[static_cast<std::size_t>(c)] = r[c][c] > 0.0 ? sum / r[c][c] : 0.0;
    }
    for (std::size_t k = 0; k < static_cast<std::size_t>(points); ++k) den[k] = 1.0 + p[k] * (x[2] + p[k] * x[4]);
  }

  const double floor = 1e-14 * (std::fabs(x[1]) + std::fabs(x[3]));
  const double dc = std::max(std::fabs(x[0]), floor);
  const Spectral zeros = factorize(x[1] / dc, x[3] / dc, unit), poles = factorize(x[2], x[4], unit);
  Section s;
  s.b0 = std::sqrt(dc * std::fabs(zeros.power / poles.power));
  s.b1 = s.b0 * zeros.c1;
  s.b2 = s.b0 * zeros.c2;
  s.a1 = poles.c1;
  s.a2 = poles.c2;
  return s;
}

template <typename Target>
Section fit(const Target& target, double rate, double centre, int order = 2, double from = 4.0, double to = 22000.0) {
  constexpr int kPoints = 24;
  const auto hz = [from, to](int i) { return from * std::pow(to / from, static_cast<double>(i) / (kPoints - 1)); };
  return fitPoints<kPoints>([&](int i) { return target(hz(i)); }, hz, rate, centre, order);
}

}
