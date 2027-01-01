// Filter > Mooncloud > Equirectangular Transform: Photoshop entry point.
//
// The whole layer is read into memory as float (a rotation can need any source
// pixel for any output pixel), then written back strip by strip.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "PIFilter.h"
#include "PIAbout.h"
#include "PIActions.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <new>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "equirect_transform.h"
#include "terminology.h"
#include "ui.h"

using namespace mooncloud;

namespace {

constexpr uint32_t kParamMagic = 0x4D434551;  // "MCEQ"
struct SavedParams {
  uint32_t magic;
  int32_t sampling, layout, reserved;
  double yaw, pitch, roll;
};

struct PSError { int16_t code; };
struct Message : std::runtime_error { using std::runtime_error::runtime_error; };

void check(OSErr e) { if (e) throw PSError{(int16_t)e}; }

VRect rect(int top, int left, int bottom, int right) {
  VRect r; r.top = top; r.left = left; r.bottom = bottom; r.right = right; return r;
}

// ---------------------------------------------------------------- parameters

EquirectParams sanitized(EquirectParams p) {
  for (double* a : {&p.yawDeg, &p.pitchDeg, &p.rollDeg})
    if (!std::isfinite(*a)) *a = 0;
  if ((int)p.sampling != 1) p.sampling = Sampling::Smooth;
  if ((int)p.layout != 1) p.layout = Layout::Full;
  return p;
}

bool loadHandle(FilterRecordPtr fr, EquirectParams& p) {
  if (!fr->parameters) return false;
  if (fr->handleProcs->getSizeProc(fr->parameters) < (int32)sizeof(SavedParams)) return false;
  SavedParams s;
  std::memcpy(&s, fr->handleProcs->lockProc(fr->parameters, false), sizeof s);
  fr->handleProcs->unlockProc(fr->parameters);
  if (s.magic != kParamMagic) return false;
  p.yawDeg = s.yaw; p.pitchDeg = s.pitch; p.rollDeg = s.roll;
  p.sampling = (Sampling)s.sampling; p.layout = (Layout)s.layout;
  return true;
}

void saveHandle(FilterRecordPtr fr, const EquirectParams& p) {
  if (fr->parameters &&
      fr->handleProcs->getSizeProc(fr->parameters) < (int32)sizeof(SavedParams)) {
    fr->handleProcs->disposeProc(fr->parameters);
    fr->parameters = nullptr;
  }
  if (!fr->parameters) fr->parameters = fr->handleProcs->newProc(sizeof(SavedParams));
  if (!fr->parameters) throw std::bad_alloc();
  SavedParams s{kParamMagic, (int32_t)p.sampling, (int32_t)p.layout, 0, p.yawDeg, p.pitchDeg, p.rollDeg};
  std::memcpy(fr->handleProcs->lockProc(fr->parameters, false), &s, sizeof s);
  fr->handleProcs->unlockProc(fr->parameters);
}

// Actions and smart filters carry the settings as a descriptor.
bool loadDescriptor(FilterRecordPtr fr, EquirectParams& p) {
  PIDescriptorParameters* d = fr->descriptorParameters;
  if (!d || !d->descriptor || !d->readDescriptorProcs) return false;
  ReadDescriptorProcs* r = d->readDescriptorProcs;
  DescriptorKeyID keys[] = {mcKeyYaw, mcKeyPitch, mcKeyRoll, mcKeySampling, mcKeyLayout, 0};
  PIReadDescriptor token = r->openReadDescriptorProc(d->descriptor, keys);
  if (!token) return false;
  DescriptorKeyID key = 0; DescriptorTypeID type = 0; int32 flags = 0;
  while (r->getKeyProc(token, &key, &type, &flags)) {
    double f = 0; int32 i = 0;
    switch (key) {
      case mcKeyYaw:      if (!r->getFloatProc(token, &f)) p.yawDeg = f; break;
      case mcKeyPitch:    if (!r->getFloatProc(token, &f)) p.pitchDeg = f; break;
      case mcKeyRoll:     if (!r->getFloatProc(token, &f)) p.rollDeg = f; break;
      case mcKeySampling: if (!r->getIntegerProc(token, &i)) p.sampling = (Sampling)i; break;
      case mcKeyLayout:   if (!r->getIntegerProc(token, &i)) p.layout = (Layout)i; break;
    }
  }
  r->closeReadDescriptorProc(token);
  return true;
}

void saveDescriptor(FilterRecordPtr fr, const EquirectParams& p) {
  PIDescriptorParameters* d = fr->descriptorParameters;
  if (!d || !d->writeDescriptorProcs) return;
  WriteDescriptorProcs* w = d->writeDescriptorProcs;
  PIWriteDescriptor token = w->openWriteDescriptorProc();
  if (!token) return;
  w->putFloatProc(token, mcKeyYaw, &p.yawDeg);
  w->putFloatProc(token, mcKeyPitch, &p.pitchDeg);
  w->putFloatProc(token, mcKeyRoll, &p.rollDeg);
  w->putIntegerProc(token, mcKeySampling, (int32)p.sampling);
  w->putIntegerProc(token, mcKeyLayout, (int32)p.layout);
  PIDescriptorHandle h = nullptr;
  if (w->closeWriteDescriptorProc(token, &h) || !h) return;
  if (d->descriptor) fr->handleProcs->disposeProc(d->descriptor);
  d->descriptor = h;
  d->recordInfo = plugInDialogOptional;
}

// -------------------------------------------------------------------- pixels

float decode(const uint8_t* p, int depth) {
  if (depth == 32) { float v; std::memcpy(&v, p, 4); return v; }
  if (depth == 16) { uint16_t v; std::memcpy(&v, p, 2); return v / 32768.0f; }  // Photoshop 16-bit is 0..32768
  return *p / 255.0f;
}
void encode(float v, uint8_t* p, int depth) {
  if (depth == 32) { std::memcpy(p, &v, 4); return; }
  v = v > 0 ? std::min(v, 1.0f) : 0.0f;
  if (depth == 16) { uint16_t o = (uint16_t)(v * 32768.0f + 0.5f); std::memcpy(p, &o, 2); return; }
  *p = (uint8_t)(v * 255.0f + 0.5f);
}

template <class F>
void parallelRows(int y0, int y1, F f) {
  const int n = std::max(1, std::min((int)std::thread::hardware_concurrency(), 64));
  std::atomic<int> next(y0);
  auto work = [&] { for (int y; (y = next++) < y1;) f(y); };
  std::vector<std::thread> ts;
  try { for (int i = 1; i < n; ++i) ts.emplace_back(work); } catch (...) {}
  work();
  for (auto& t : ts) t.join();
}

struct Layer {
  int width = 0, height = 0;  // panorama frame: top 2:1 of the canvas at most
  int planes = 0, alpha = -1, depth = 8;
  std::vector<float> px;
  ImageF view() { return {px.data(), width, height, planes, (long long)width * planes}; }
};

constexpr int kStrip = 128;

void request(FilterRecordPtr fr, const VRect& in, int inPlane, const VRect& out, int outPlane) {
  BigDocumentStruct* b = fr->bigDocumentData;
  b->inRect32 = in;
  b->outRect32 = out;
  fr->inLoPlane = fr->inHiPlane = (int16)inPlane;
  fr->outLoPlane = fr->outHiPlane = (int16)outPlane;
}

void poll(FilterRecordPtr fr, int done, int total) {
  if (fr->progressProc) fr->progressProc(done, total);
  if (fr->abortProc && fr->abortProc()) throw PSError{(int16_t)userCanceledErr};
}

void readLayer(FilterRecordPtr fr, Layer& L, int progressTotal) {
  const VPoint size = fr->bigDocumentData->imageSize32;
  L.width = size.h;
  L.height = std::min((int)size.v, std::max(1, (int)size.h / 2));
  L.depth = fr->depth ? fr->depth : 8;
  const bool layered = fr->inLayerPlanes > 0;
  L.planes = layered ? fr->inLayerPlanes + (fr->inTransparencyMask ? 1 : 0) : fr->planes;
  L.alpha = layered && fr->inTransparencyMask ? fr->inLayerPlanes : -1;
  L.px.resize((size_t)L.width * L.height * L.planes);
  const int bytes = L.depth / 8;
  for (int y = 0; y < L.height; y += kStrip) {
    const int y1 = std::min(L.height, y + kStrip);
    for (int c = 0; c < L.planes; ++c) {
      request(fr, rect(y, 0, y1, L.width), c, rect(0, 0, 0, 0), 0);
      check(fr->advanceState());
      const uint8_t* base = (const uint8_t*)fr->inData;
      const ptrdiff_t rb = fr->inRowBytes;
      parallelRows(y, y1, [&](int yy) {
        const uint8_t* s = base + (yy - y) * rb;
        float* d = L.px.data() + ((size_t)yy * L.width) * L.planes + c;
        for (int x = 0; x < L.width; ++x) d[(size_t)x * L.planes] = decode(s + (size_t)x * bytes, L.depth);
      });
    }
    poll(fr, y1, progressTotal);
  }
  // Filter premultiplied colour, so hidden colour under transparent pixels
  // never bleeds into edges.
  if (L.alpha >= 0)
    parallelRows(0, L.height, [&](int yy) {
      float* p = L.px.data() + (size_t)yy * L.width * L.planes;
      for (int x = 0; x < L.width; ++x, p += L.planes)
        for (int c = 0; c < L.alpha; ++c) p[c] *= p[L.alpha];
    });
}

Preview makePreview(Layer& L) {
  Preview v;
  v.width = std::min(640, L.width);
  v.height = std::max(1, (int)((long long)L.height * v.width / L.width));
  v.linear = L.depth == 32;
  v.rgba.assign((size_t)v.width * v.height * 4, 0.0f);
  const int colours = L.alpha >= 0 ? L.alpha : L.planes;
  parallelRows(0, v.height, [&](int y) {
    const int sy0 = (int)((long long)y * L.height / v.height);
    const int sy1 = std::max(sy0 + 1, (int)((long long)(y + 1) * L.height / v.height));
    for (int x = 0; x < v.width; ++x) {
      const int sx0 = (int)((long long)x * L.width / v.width);
      const int sx1 = std::max(sx0 + 1, (int)((long long)(x + 1) * L.width / v.width));
      double acc[4] = {0, 0, 0, 0};
      for (int sy = sy0; sy < sy1; ++sy) {
        const float* p = L.px.data() + ((size_t)sy * L.width + sx0) * L.planes;
        for (int sx = sx0; sx < sx1; ++sx, p += L.planes) {
          for (int c = 0; c < 3; ++c) acc[c] += p[colours >= 3 ? c : 0];
          acc[3] += L.alpha >= 0 ? p[L.alpha] : 1.0;
        }
      }
      const double inv = 1.0 / ((double)(sy1 - sy0) * (sx1 - sx0));
      for (int c = 0; c < 4; ++c) v.rgba[((size_t)y * v.width + x) * 4 + c] = (float)(acc[c] * inv);
    }
  });
  return v;
}

void writeLayer(FilterRecordPtr fr, Layer& L, const EquirectParams& p, int progressStart, int progressTotal) {
  // Only the selection bounds are written; Photoshop applies the selection itself.
  const VRect f = fr->bigDocumentData->filterRect32;
  const int x0 = std::max(0, (int)f.left), x1 = std::min(L.width, (int)f.right);
  const int top = std::max(0, (int)f.top), bottom = std::min(L.height, (int)f.bottom);
  if (x0 >= x1 || top >= bottom) return;
  const EquirectTransform t(p, L.width, L.height);
  const int bytes = L.depth / 8;
  const int outPlanes = L.alpha >= 0 && !fr->outTransparencyMask ? L.alpha : L.planes;
  const size_t stride = (size_t)L.width * L.planes;
  std::vector<float> strip(stride * kStrip);
  const ImageF src = L.view();
  for (int y = top; y < bottom; y += kStrip) {
    const int y1 = std::min(bottom, y + kStrip);
    parallelRows(y, y1, [&](int yy) {
      // render() addresses rows by absolute y, so offset the strip's base by row.
      ImageF row{strip.data() + (size_t)(yy - y) * stride, L.width, L.height, L.planes, 0};
      t.render(src, row, yy, yy + 1);
      if (L.alpha < 0) return;
      float* q = row.data;
      for (int x = 0; x < L.width; ++x, q += L.planes) {
        const float a = q[L.alpha];
        for (int c = 0; c < L.alpha; ++c) q[c] = a > 1e-6f ? q[c] / a : 0.0f;
      }
    });
    for (int c = 0; c < outPlanes; ++c) {
      const VRect r = rect(y, x0, y1, x1);
      request(fr, r, c, r, c);
      check(fr->advanceState());
      uint8_t* base = (uint8_t*)fr->outData;
      const ptrdiff_t rb = fr->outRowBytes;
      for (int yy = y; yy < y1; ++yy) {
        uint8_t* d = base + (yy - y) * rb;
        const float* s = strip.data() + (size_t)(yy - y) * stride + c;
        for (int x = x0; x < x1; ++x) encode(s[(size_t)x * L.planes], d + (size_t)(x - x0) * bytes, L.depth);
      }
    }
    poll(fr, progressStart + y1, progressTotal);
  }
  // The last strip is flushed by Photoshop when Start returns; Continue then
  // clears the rectangles to end the filter.
}

void start(FilterRecordPtr fr, intptr_t* data) {
  EquirectParams p;
  const VPoint size = fr->bigDocumentData->imageSize32;
  if (size.h < 2 || size.v < 2) throw Message("The document is too small.");
  // A 4:1 canvas can only be a half equirect.
  if (size.v * 3 < size.h) p.layout = Layout::UpperHemisphere;
  loadHandle(fr, p);
  bool ask = *data != 0;
  if (loadDescriptor(fr, p)) ask = fr->descriptorParameters->playInfo == plugInDialogDisplay;
  if (fr->descriptorParameters && fr->descriptorParameters->playInfo == plugInDialogSilent) ask = false;
  *data = 0;
  p = sanitized(p);

  Layer L;
  const int h = std::min((int)size.v, std::max(1, (int)size.h / 2));
  readLayer(fr, L, 2 * h);
  if (ask) {
    HWND parent = fr->platformData ? (HWND)((PlatformData*)fr->platformData)->hwnd : nullptr;
    if (!showDialog(parent, makePreview(L), p)) throw PSError{(int16_t)userCanceledErr};
    p = sanitized(p);
  }
  saveHandle(fr, p);
  saveDescriptor(fr, p);
  writeLayer(fr, L, p, h, 2 * h);
}

int16_t report(FilterRecordPtr fr, const std::string& text) {
  if (!fr->errorString) return filterBadParameters;
  const size_t n = std::min<size_t>(255, text.size());
  unsigned char* s = (unsigned char*)fr->errorString;  // Pascal string
  s[0] = (unsigned char)n;
  std::memcpy(s + 1, text.data(), n);
  return errReportString;
}

}  // namespace

extern "C" __declspec(dllexport) void PluginMain(const int16 selector, FilterRecordPtr fr,
                                                 intptr_t* data, int16* result) {
  *result = noErr;
  if (selector == filterSelectorAbout) {
    AboutRecordPtr a = (AboutRecordPtr)fr;
    showAbout(a->platformData ? (HWND)((PlatformData*)a->platformData)->hwnd : nullptr);
    return;
  }
  if (!fr->bigDocumentData || !fr->handleProcs || !fr->advanceState) {
    *result = errPlugInHostInsufficient;
    return;
  }
  fr->bigDocumentData->PluginUsing32BitCoordinates = true;
  try {
    switch (selector) {
      case filterSelectorParameters: *data = 1; break;  // chosen from the menu: show the dialog in Start
      case filterSelectorPrepare: break;
      case filterSelectorStart: start(fr, data); break;
      case filterSelectorContinue:
      case filterSelectorFinish:
        request(fr, rect(0, 0, 0, 0), 0, rect(0, 0, 0, 0), 0);
        fr->bigDocumentData->maskRect32 = rect(0, 0, 0, 0);
        break;
      default: *result = filterBadParameters;
    }
  } catch (const PSError& e) { *result = e.code;
  } catch (const Message& e) { *result = report(fr, e.what());
  } catch (const std::bad_alloc&) { *result = memFullErr;
  } catch (...) { *result = filterBadParameters; }
}
