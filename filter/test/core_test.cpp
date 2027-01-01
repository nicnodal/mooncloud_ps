// g++ -std=c++17 -O2 -I core test/core_test.cpp -o /tmp/core_test && /tmp/core_test
#include "equirect_transform.h"
#include <cstdio>
#include <random>

using namespace mooncloud;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } else { std::printf("ok:   "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Img { int w, h, c; std::vector<float> px; ImageF view() { return {px.data(), w, h, c, (long long)w * c}; }
  Img(int w_, int h_, int c_) : w(w_), h(h_), c(c_), px((size_t)w_ * h_ * c_) {} };

static Img run(Img s, EquirectParams p) {
  Img d(s.w, s.h, s.c);
  EquirectTransform t(p, s.w, s.h);
  t.render(s.view(), d.view(), 0, s.h);
  return d;
}
static Img smoothField(int w, int h) {  // smooth function of direction, 3 ch
  Img m(w, h, 3);
  for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
    double lon = ((x + .5) / w - .5) * 2 * kPi, lat = (.5 - (y + .5) / h) * kPi;
    double dx = cos(lat) * sin(lon), dy = sin(lat), dz = cos(lat) * cos(lon);
    float* p = &m.px[((size_t)y * w + x) * 3];
    p[0] = 1 + dx; p[1] = 1 + dy; p[2] = 1 + dz * dz;
  }
  return m;
}
static double maxErr(const Img& a, const Img& b, int rowMargin) {
  double e = 0;
  for (int y = rowMargin; y < a.h - rowMargin; ++y) for (int i = 0; i < a.w * a.c; ++i)
    e = std::max(e, (double)std::fabs(a.px[(size_t)y * a.w * a.c + i] - b.px[(size_t)y * a.w * a.c + i]));
  return e;
}

int main() {
  const int W = 256, H = 128;
  std::mt19937 rng(1); std::uniform_real_distribution<float> U(0, 1);
  Img noise(W, H, 4); for (auto& v : noise.px) v = U(rng);

  for (int s = 0; s < 2; ++s) {
    EquirectParams p; p.sampling = (Sampling)s;
    CHECK(maxErr(run(noise, p), noise, 0) == 0, "identity is exact (%s)", s ? "sharp" : "smooth");
    p.yawDeg = 360.0 * 10 / W;  // 10 px
    Img o = run(noise, p); double e = 0;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) for (int c = 0; c < 4; ++c)
      e = std::max(e, (double)std::fabs(o.px[((size_t)y * W + x) * 4 + c] - noise.px[((size_t)y * W + (x - 10 + W) % W) * 4 + c]));
    CHECK(e < 1e-5, "whole-pixel yaw is an exact shift to the right (%s) err=%g", s ? "sharp" : "smooth", e);
    p.yawDeg = 180;
    CHECK(maxErr(run(run(noise, p), p), noise, 0) < 1e-5, "yaw 180 twice is identity (%s)", s ? "sharp" : "smooth");
  }

  // Analytic check on a smooth field: rotating the field equals evaluating it on rotated directions.
  Img f = smoothField(1024, 512);
  EquirectParams p; p.yawDeg = 37; p.pitchDeg = 21; p.rollDeg = -13;
  for (int s = 0; s < 2; ++s) {
    p.sampling = (Sampling)s;
    Img o = run(f, p);
    EquirectTransform t(p, f.w, f.h); double e = 0;
    for (int y = 8; y < f.h - 8; ++y) for (int x = 0; x < f.w; ++x) {
      double sx, sy; t.sourcePos(x + .5, y + .5, sx, sy);
      double lon = (sx / f.w - .5) * 2 * kPi, lat = (.5 - sy / f.h) * kPi;
      double ex[3] = {1 + cos(lat) * sin(lon), 1 + sin(lat), 1 + pow(cos(lat) * cos(lon), 2)};
      for (int c = 0; c < 3; ++c) e = std::max(e, std::fabs(o.px[((size_t)y * f.w + x) * 3 + c] - ex[c]));
    }
    CHECK(e < 0.02, "rotated smooth field matches analytic (%s) err=%g", s ? "sharp" : "smooth", e);
  }

  // Direction checks for the sign conventions.
  { EquirectParams q; q.pitchDeg = 30; EquirectTransform t(q, W, H); double sx, sy;
    t.sourcePos(W / 2.0, H / 2.0 - H * 30 / 180.0, sx, sy);
    CHECK(std::fabs(sx - W / 2.0) < 1e-6 && std::fabs(sy - H / 2.0) < 1e-6, "pitch +30 moves the centre up 30 deg"); }
  { EquirectParams q; q.rollDeg = 90; EquirectTransform t(q, W, H); double sx, sy;
    // A point 30 deg right of centre on the horizon ends up 30 deg above centre (CCW).
    t.sourcePos(W / 2.0, H / 2.0 - H * 30 / 180.0, sx, sy);
    CHECK(std::fabs(sx - (W / 2.0 + W * 30 / 360.0)) < 1e-6 && std::fabs(sy - H / 2.0) < 1e-6, "roll +90 is counter-clockwise"); }

  // HDR sun: no negatives, no values above the peak, energy (solid-angle weighted) preserved.
  Img sun(1024, 512, 3);
  for (int y = 0; y < 512; ++y) for (int x = 0; x < 1024; ++x) {
    double lon = ((x + .5) / 1024 - .5) * 360, lat = 90 - (y + .5) / 512 * 180;
    bool in = std::hypot(lon - 20, lat - 10) < 0.6;
    for (int c = 0; c < 3; ++c) sun.px[((size_t)y * 1024 + x) * 3 + c] = in ? 50000.f : 0.5f;
  }
  auto energy = [](const Img& m) { double e = 0; for (int y = 0; y < m.h; ++y) { double wgt = cos((.5 - (y + .5) / m.h) * kPi);
    for (int x = 0; x < m.w; ++x) e += m.px[((size_t)y * m.w + x) * 3] * wgt; } return e; };
  for (int s = 0; s < 2; ++s) {
    EquirectParams q; q.pitchDeg = 63; q.yawDeg = 11; q.rollDeg = 7; q.sampling = (Sampling)s;
    Img o = run(sun, q);
    float lo = 1e30f, hi = -1e30f; for (float v : o.px) { lo = std::min(lo, v); hi = std::max(hi, v); }
    double r = energy(o) / energy(sun);
    CHECK(lo >= 0.5f - 1e-4 && hi <= 50000.f, "sun: values stay in source range (%s) min=%g max=%g", s ? "sharp" : "smooth", lo, hi);
    CHECK(std::fabs(r - 1) < 0.02, "sun: energy preserved (%s) ratio=%.4f", s ? "sharp" : "smooth", r);
  }

  // Squeezed areas are averaged along the right axis: compare with a 32x32
  // brute-force box average where source columns are 4 to 8 times too dense.
  { EquirectParams q; q.pitchDeg = 90; Img o = run(noise, q); EquirectTransform t(q, W, H); double e = 0, plain = 0; int n = 0;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
      double cx, cy; t.sourcePos(x + .5, y + .5, cx, cy); double sq = 1 / cos((.5 - cy / H) * kPi) * cos((.5 - (y + .5) / H) * kPi);
      if (sq < 4 || sq > 8) continue;
      double ref = 0; for (int j = 0; j < 32; ++j) for (int i = 0; i < 32; ++i) { double sx, sy; t.sourcePos(x + (i + .5) / 32, y + (j + .5) / 32, sx, sy);
        int ix = ((int)sx % W + W) % W, iy = std::min(H - 1, std::max(0, (int)sy)); ref += noise.px[((size_t)iy * W + ix) * 4]; }
      ref /= 1024; double one = noise.px[((size_t)std::min(H - 1, (int)cy) * W + (int)cx % W) * 4];
      e += pow(o.px[((size_t)y * W + x) * 4] - ref, 2); plain += pow(one - ref, 2); ++n; }
    e = sqrt(e / n); plain = sqrt(plain / n);
    CHECK(n > 50 && e < 0.4 * plain, "squeezed areas are averaged: rms %.3f vs %.3f for plain sampling (%d px)", e, plain, n); }

  // Upper hemisphere: yaw only keeps everything, pitch brings in empty ground.
  { Img hemi(W, H, 4); for (auto& v : hemi.px) v = 1; EquirectParams q; q.layout = Layout::UpperHemisphere;
    q.yawDeg = 45; Img o = run(hemi, q); float lo = 1; for (float v : o.px) lo = std::min(lo, v);
    CHECK(lo > 0.999f, "half equirect yaw keeps everything");
    q.yawDeg = 0; q.pitchDeg = 20; o = run(hemi, q);
    CHECK(o.px[((size_t)(H - 1) * W + W / 2) * 4 + 3] == 0 && o.px[((size_t)(H - 1) * W) * 4 + 3] == 1,
          "half equirect pitch empties the raised front horizon, keeps the back"); }

  std::printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
