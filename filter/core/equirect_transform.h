// Mooncloud equirectangular transform core.
//
// Pure C++17, no Photoshop dependency, so the same code runs inside the
// Photoshop filter plug-in and in the command-line tests.
//
// Conventions (same as plugin/skylayout.js):
//   u = x / width  in [0,1), longitude = (u - 0.5) * 360 deg, centre of the
//       image is longitude 0 (looking "forward", +Z), longitude grows to the right.
//   v = y / height in [0,1), full sphere: latitude = (0.5 - v) * 180 deg.
//       Upper hemisphere ("half equirect", sky only): latitude = (1 - v) * 90.
//
// Transform of the content, applied roll, then pitch, then yaw:
//   yaw   > 0 : content moves right (like a horizontal offset, but exact).
//   pitch > 0 : whatever is at the image centre moves up.
//   roll  > 0 : content turns counter-clockwise around the image centre.
//
// Sampling never produces values outside the source range, which matters for
// HDR suns: "smooth" is bilinear, "sharp" is Catmull-Rom clamped to the 2x2
// neighbours (no ringing, no negative values). Each output pixel is
// supersampled on a grid sized from its footprint in the source, so areas that
// get squeezed (towards the poles) are averaged instead of aliased.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace mooncloud {

constexpr double kPi = 3.14159265358979323846;

enum class Sampling : int { Smooth = 0, Sharp = 1 };
enum class Layout : int { Full = 0, UpperHemisphere = 1 };

struct EquirectParams {
  double yawDeg = 0.0;
  double pitchDeg = 0.0;
  double rollDeg = 0.0;
  Sampling sampling = Sampling::Smooth;
  Layout layout = Layout::Full;
  int maxSamples = 8;  // per axis, per output pixel (1..16)
};

// Interleaved float image view. stride is in floats between rows.
struct ImageF {
  float* data = nullptr;
  int width = 0, height = 0, channels = 0;
  long long stride = 0;
  float* row(int y) const { return data + (long long)y * stride; }
};

class EquirectTransform {
 public:
  EquirectTransform(const EquirectParams& p, int width, int height)
      : p_(p), w_(width), h_(height) {
    const double d2r = kPi / 180.0;
    const double cy = std::cos(p.yawDeg * d2r), sy = std::sin(p.yawDeg * d2r);
    const double cp = std::cos(p.pitchDeg * d2r), sp = std::sin(p.pitchDeg * d2r);
    const double cr = std::cos(p.rollDeg * d2r), sr = std::sin(p.rollDeg * d2r);
    // Y (yaw about +Y), P (pitch about X), R (roll about Z); M = Y * P * R.
    const double Y[3][3] = {{cy, 0, sy}, {0, 1, 0}, {-sy, 0, cy}};
    const double P[3][3] = {{1, 0, 0}, {0, cp, sp}, {0, -sp, cp}};
    const double R[3][3] = {{cr, -sr, 0}, {sr, cr, 0}, {0, 0, 1}};
    double PR[3][3], M[3][3];
    mul(P, R, PR);
    mul(Y, PR, M);
    // Output direction d came from source direction s = M^T d.
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) inv_[i][j] = M[j][i];
    hemi_ = p.layout == Layout::UpperHemisphere;
    latSpan_ = hemi_ ? kPi / 2 : kPi;
    latTop_ = kPi / 2;
  }

  bool isIdentity() const {
    return std::fabs(inv_[0][0] - 1) < 1e-12 && std::fabs(inv_[1][1] - 1) < 1e-12 &&
           std::fabs(inv_[2][2] - 1) < 1e-12;
  }

  // Source position (in source pixel units, pixel centres at i + 0.5) seen
  // through output position (ox, oy), also in pixel units. Returns false when
  // the direction falls outside an upper-hemisphere source.
  bool sourcePos(double ox, double oy, double& sx, double& sy) const {
    const double lon = (ox / w_ - 0.5) * 2 * kPi;
    const double lat = latTop_ - (oy / h_) * latSpan_;
    const double cl = std::cos(lat);
    const double dx = cl * std::sin(lon), dy = std::sin(lat), dz = cl * std::cos(lon);
    const double x = inv_[0][0] * dx + inv_[0][1] * dy + inv_[0][2] * dz;
    const double y = inv_[1][0] * dx + inv_[1][1] * dy + inv_[1][2] * dz;
    const double z = inv_[2][0] * dx + inv_[2][1] * dy + inv_[2][2] * dz;
    const double slat = std::asin(std::max(-1.0, std::min(1.0, y)));
    const double slon = std::atan2(x, z);
    sx = (slon / (2 * kPi) + 0.5) * w_;
    sy = (latTop_ - slat) / latSpan_ * h_;
    if (hemi_ && slat < -1e-12) return false;
    return true;
  }

  // Renders output rows [y0, y1). src and dst must have the same size and
  // channel count and must not overlap.
  void render(const ImageF& src, const ImageF& dst, int y0, int y1) const {
    const int C = src.channels;
    if (isIdentity()) {
      for (int y = y0; y < y1; ++y)
        std::copy(src.row(y), src.row(y) + (long long)w_ * C, dst.row(y));
      return;
    }
    const int maxN = std::max(1, std::min(16, p_.maxSamples));
    std::vector<double> acc(C), tmp(C);
    for (int y = y0; y < y1; ++y) {
      float* out = dst.row(y);
      for (int x = 0; x < w_; ++x) {
        // Footprint of this pixel in the source, from the centre and the
        // half-pixel neighbours.
        double cx, cy, ax, ay, bx, by;
        const bool inside = sourcePos(x + 0.5, y + 0.5, cx, cy);
        sourcePos(x + 1.0, y + 0.5, ax, ay);
        sourcePos(x + 0.5, y + 1.0, bx, by);
        const double dux = wrapDelta(ax - cx) * 2, dvx = (ay - cy) * 2;
        const double duy = wrapDelta(bx - cx) * 2, dvy = (by - cy) * 2;
        // One sample per source pixel stepped over along each output axis. At
        // 1:1 that is a single sample, so a plain rotation is not softened.
        int nx = (int)std::lround(std::hypot(dux, dvx));
        int ny = (int)std::lround(std::hypot(duy, dvy));
        nx = std::max(1, std::min(maxN, nx));
        ny = std::max(1, std::min(maxN, ny));
        // Supersample on a grid in output space (equal weights).
        std::fill(acc.begin(), acc.end(), 0.0);
        int count = 0;
        for (int j = 0; j < ny; ++j) {
          const double oy = y + (j + 0.5) / ny;
          for (int i = 0; i < nx; ++i) {
            const double ox = x + (i + 0.5) / nx;
            double sx = cx, sy = cy;
            if (nx * ny == 1 ? inside : sourcePos(ox, oy, sx, sy)) {
              sample(src, sx, sy, tmp.data());
              for (int c = 0; c < C; ++c) acc[c] += tmp[c];
            }  // outside an upper hemisphere: contributes 0 (transparent/black)
            ++count;
          }
        }
        const double inv = 1.0 / count;
        for (int c = 0; c < C; ++c) out[(long long)x * C + c] = (float)(acc[c] * inv);
      }
    }
  }

 private:
  static void mul(const double a[3][3], const double b[3][3], double r[3][3]) {
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) {
        r[i][j] = 0;
        for (int k = 0; k < 3; ++k) r[i][j] += a[i][k] * b[k][j];
      }
  }
  double wrapDelta(double d) const {
    if (d > w_ / 2.0) d -= w_;
    if (d < -w_ / 2.0) d += w_;
    return d;
  }

  // Source pixel with sphere-aware wrapping: x wraps around; stepping past a
  // pole comes back down the other side, half a turn away. For an upper
  // hemisphere, rows past the horizon clamp to the horizon row.
  const float* texel(const ImageF& s, int ix, int iy) const {
    if (iy < 0) {
      iy = -1 - iy;
      ix += w_ / 2;
    }
    if (iy >= h_) {
      if (hemi_) {
        iy = h_ - 1;
      } else {
        iy = 2 * h_ - 1 - iy;
        ix += w_ / 2;
      }
    }
    iy = std::max(0, std::min(h_ - 1, iy));
    ix %= w_;
    if (ix < 0) ix += w_;
    return s.row(iy) + (long long)ix * s.channels;
  }

  static double cubic(double t, double a, double b, double c, double d) {
    // Catmull-Rom through b (t=0) and c (t=1).
    return b + 0.5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
  }

  void sample(const ImageF& s, double sx, double sy, double* out) const {
    const int C = s.channels;
    const double fx = sx - 0.5, fy = sy - 0.5;
    const int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
    const double tx = fx - ix, ty = fy - iy;
    if (p_.sampling == Sampling::Smooth) {
      const float* p00 = texel(s, ix, iy);
      const float* p10 = texel(s, ix + 1, iy);
      const float* p01 = texel(s, ix, iy + 1);
      const float* p11 = texel(s, ix + 1, iy + 1);
      for (int c = 0; c < C; ++c) {
        const double top = p00[c] + (p10[c] - p00[c]) * tx;
        const double bot = p01[c] + (p11[c] - p01[c]) * tx;
        out[c] = top + (bot - top) * ty;
      }
      return;
    }
    const float* r[4][4];
    for (int j = 0; j < 4; ++j)
      for (int i = 0; i < 4; ++i) r[j][i] = texel(s, ix - 1 + i, iy - 1 + j);
    for (int c = 0; c < C; ++c) {
      double col[4];
      for (int j = 0; j < 4; ++j)
        col[j] = cubic(tx, r[j][0][c], r[j][1][c], r[j][2][c], r[j][3][c]);
      double v = cubic(ty, col[0], col[1], col[2], col[3]);
      // Clamp to the 2x2 neighbourhood: keeps the sharpness, removes the
      // overshoot that rings around bright suns and goes negative.
      const double lo = std::min(std::min(r[1][1][c], r[1][2][c]), std::min(r[2][1][c], r[2][2][c]));
      const double hi = std::max(std::max(r[1][1][c], r[1][2][c]), std::max(r[2][1][c], r[2][2][c]));
      out[c] = std::max(lo, std::min(hi, v));
    }
  }

  EquirectParams p_;
  int w_, h_;
  double inv_[3][3];
  bool hemi_;
  double latSpan_, latTop_;
};

}  // namespace mooncloud
