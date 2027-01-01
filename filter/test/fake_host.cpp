// Loads the DLL and drives it the way Photoshop drives a filter.
//   fake_host.exe            automatic checks
//   fake_host.exe ui [img]   opens the dialog on a test panorama
#include "PIFilter.h"
#include "PIActions.h"
#include "equirect_transform.h"
#include "terminology.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
typedef void (*Main)(const int16, FilterRecordPtr, intptr_t*, int16*);
static FilterRecord fr; static BigDocumentStruct big; static PIDescriptorParameters dp; static HandleProcs hp; static ReadDescriptorProcs rp; static WriteDescriptorProcs wp;
static int W, H, C, D; static std::vector<uint8_t> src, dst, inBuf, outBuf; static VRect pend; static int pendPlane; static int abortAfter;
static int fails;
static void ok(bool c, const char* m) { std::printf("%s %s\n", c ? "ok:  " : "FAIL:", m); fails += !c; }
// handles: {ptr, size}
struct H_ { char* p; int32 n; };
static Handle hnew(int32 n) { return (Handle) new H_{(char*)calloc(1, n), n}; }
static void hdel(Handle h) { free(((H_*)h)->p); delete (H_*)h; }
typedef std::map<uint32_t, double> Desc;
static Desc* stored; static Desc::iterator it, cur; static Desc* writing;
// The SDK's own constructor order is left, top, right, bottom: name the fields.
static VRect box(int t, int l, int b, int r) { VRect v; v.top = t; v.left = l; v.bottom = b; v.right = r; return v; }
static bool empty(const VRect& r) { return r.top >= r.bottom || r.left >= r.right; }
static void flush() {
  if (empty(pend)) return;
  const int b = D / 8, w = pend.right - pend.left; size_t rb = (size_t)w * b + 24;
  for (int y = pend.top; y < pend.bottom; ++y) for (int x = 0; x < w; ++x)
    memcpy(&dst[(((size_t)y * W + pend.left + x) * C + pendPlane) * b], &outBuf[(y - pend.top) * rb + x * b], b);
  pend = {};
}
static void fetch(const VRect& r, int plane, std::vector<uint8_t>& from, std::vector<uint8_t>& buf, void*& data, int32& rowBytes) {
  const int b = D / 8, w = r.right - r.left; size_t rb = (size_t)w * b + 24;  // padded rows
  buf.assign(rb * (r.bottom - r.top), 0xEE);
  for (int y = r.top; y < r.bottom; ++y) for (int x = 0; x < w; ++x)
    memcpy(&buf[(y - r.top) * rb + x * b], &from[(((size_t)y * W + r.left + x) * C + plane) * b], b);
  data = buf.data(); rowBytes = (int32)rb;
}
static OSErr advance() {
  flush();
  if (!big.PluginUsing32BitCoordinates) return filterBadParameters;
  for (const VRect* r : {&big.inRect32, &big.outRect32})
    if (!empty(*r) && (r->left < 0 || r->top < 0 || r->right > W || r->bottom > H)) { ok(false, "rect inside image"); return filterBadParameters; }
  if (!empty(big.inRect32)) fetch(big.inRect32, fr.inLoPlane, src, inBuf, fr.inData, fr.inRowBytes);
  if (!empty(big.outRect32)) { fetch(big.outRect32, fr.outLoPlane, dst, outBuf, fr.outData, fr.outRowBytes); pend = big.outRect32; pendPlane = fr.outLoPlane; }
  return noErr;
}
static void setup(int w, int h, int c, int d, bool layer) {
  W = w; H = h; C = c; D = d; src.assign((size_t)w * h * c * d / 8, 0); pend = {}; abortAfter = -1;
  if (fr.parameters) hdel(fr.parameters);
  fr = {}; big = {}; fr.planes = (int16)c; fr.depth = d; fr.bigDocumentData = &big; fr.handleProcs = &hp; fr.descriptorParameters = &dp; fr.advanceState = advance;
  if (layer) { fr.inLayerPlanes = fr.outLayerPlanes = (int16)(c - 1); fr.inTransparencyMask = fr.outTransparencyMask = 1; }
  fr.abortProc = [] () -> unsigned char { return abortAfter >= 0 && abortAfter-- == 0; };
  big.imageSize32.v = h; big.imageSize32.h = w; big.filterRect32 = box(0, 0, h, w);
}
static void put(int x, int y, int c, double v) {
  size_t i = ((size_t)y * W + x) * C + c;
  if (D == 32) ((float*)src.data())[i] = (float)v; else if (D == 16) ((uint16_t*)src.data())[i] = (uint16_t)(v * 32768 + .5); else src[i] = (uint8_t)(v * 255 + .5);
}
static int16 drive(Main m, bool menu, intptr_t& data) {
  int16 r = 0; dst = src;
  auto call = [&](int s) { big.PluginUsing32BitCoordinates = 0; m((int16)s, &fr, &data, &r); return r == 0; };
  if (menu && !call(filterSelectorParameters)) return r;
  if (!call(filterSelectorPrepare) || !call(filterSelectorStart)) { std::printf("      selector failed: %d\n", r); return r; }
  int guard = 0;
  while (!empty(big.inRect32) || !empty(big.outRect32)) { if (++guard > 9) { ok(false, "Continue ends the filter"); break; } advance(); if (!call(filterSelectorContinue)) return r; }
  flush(); call(filterSelectorFinish);
  if (r) std::printf("      result %d\n", r);
  return r;
}
int main(int argc, char**) {
  hp.newProc = hnew; hp.disposeProc = hdel; hp.getSizeProc = [](Handle h) { return ((H_*)h)->n; }; hp.lockProc = [](Handle h, unsigned char) -> Ptr { return ((H_*)h)->p; }; hp.unlockProc = [](Handle) {};
  rp.openReadDescriptorProc = [](PIDescriptorHandle h, DescriptorKeyIDArray) { stored = *(Desc**)((H_*)h)->p; it = stored->begin(); return (PIReadDescriptor)1; };
  rp.getKeyProc = [](PIReadDescriptor, DescriptorKeyID* k, DescriptorTypeID*, int32*) -> unsigned char { if (it == stored->end()) return 0; cur = it++; *k = cur->first; return 1; };
  rp.getFloatProc = [](PIReadDescriptor, double* v) -> OSErr { *v = cur->second; return 0; }; rp.getIntegerProc = [](PIReadDescriptor, int32* v) -> OSErr { *v = (int32)cur->second; return 0; };
  rp.closeReadDescriptorProc = [](PIReadDescriptor) -> OSErr { return 0; };
  wp.openWriteDescriptorProc = [] { writing = new Desc; return (PIWriteDescriptor)1; }; wp.putFloatProc = [](PIWriteDescriptor, DescriptorKeyID k, const double* v) -> OSErr { (*writing)[k] = *v; return 0; };
  wp.putIntegerProc = [](PIWriteDescriptor, DescriptorKeyID k, int32 v) -> OSErr { (*writing)[k] = v; return 0; };
  wp.closeWriteDescriptorProc = [](PIWriteDescriptor, PIDescriptorHandle* h) -> OSErr { *h = hnew(sizeof(Desc*)); *(Desc**)((H_*)*h)->p = writing; return 0; };
  dp.readDescriptorProcs = &rp; dp.writeDescriptorProcs = &wp;
  HMODULE dll = LoadLibraryA("MooncloudEquirect.8bf"); if (!dll) { std::printf("FAIL: load %lu\n", GetLastError()); return 1; }
  Main m = (Main)(void*)GetProcAddress(dll, "PluginMain"); if (!m) { std::printf("FAIL: no PluginMain\n"); return 1; }
  auto give = [](Desc d) { dp.descriptor = hnew(sizeof(Desc*)); *(Desc**)((H_*)dp.descriptor)->p = new Desc(d); };
  intptr_t data = 0;
  if (argc > 1) {  // ui: gradient sky, sun, grid, 32-bit with alpha
    setup(2048, 1024, 4, 32, true);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
      double t = (double)y / H; bool g = x % 171 < 3 || y % 171 < 3, sun = std::hypot(x - 1200., y - 350.) < 25; bool sky = y < H / 2;
      double c[3] = {sky ? .05 + .5 * t : .12, sky ? .15 + .6 * t : .09, sky ? .5 + .4 * t : .06};
      for (int k = 0; k < 3; ++k) put(x, y, k, sun ? 500 : g ? .9 : c[k]);
      put(x, y, 3, 1);
    }
    dp.playInfo = plugInDialogDisplay;
    int16 r = drive(m, true, data); std::printf("result %d", r);
    if (!r) for (auto& k : **(Desc**)((H_*)dp.descriptor)->p) std::printf(" %c%c=%.2f", (k.first >> 8) & 255, k.first & 255, k.second);
    std::printf("\n"); return 0;
  }
  using namespace mooncloud;
  for (int depth : {8, 16, 32}) for (int layer = 0; layer < 2; ++layer) {
    setup(600, 300, 3 + layer, depth, layer); srand(1);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) for (int c = 0; c < C; ++c) put(x, y, c, c == 3 ? 1 : rand() / (double)RAND_MAX);
    give({{mcKeyYaw, 33}, {mcKeyPitch, -40}, {mcKeyRoll, 12}, {mcKeySampling, 1}}); dp.playInfo = plugInDialogDontDisplay;
    int16 r = drive(m, false, data);
    std::vector<float> a((size_t)W * H * C), b(a.size()); double e = 0;
    auto val = [&](std::vector<uint8_t>& v, size_t i) { return D == 32 ? ((float*)v.data())[i] : D == 16 ? ((uint16_t*)v.data())[i] / 32768.f : v[i] / 255.f; };
    for (size_t i = 0; i < a.size(); ++i) a[i] = val(src, i);
    EquirectParams p; p.yawDeg = 33; p.pitchDeg = -40; p.rollDeg = 12; p.sampling = Sampling::Sharp;
    EquirectTransform(p, W, H).render({a.data(), W, H, C, W * C}, {b.data(), W, H, C, W * C}, 0, H);
    for (size_t i = 0; i < a.size(); ++i) e = std::max(e, (double)std::fabs(val(dst, i) - b[i]));
    char s[99]; snprintf(s, 99, "%d-bit %s replay from descriptor matches the core, err=%g", depth, layer ? "layer" : "flat", e); ok(r == 0 && e < (depth == 8 ? .0021 : 2e-5), s);
  }
  { // half equirect layer: ground becomes transparent; colour hidden under alpha 0 does not bleed
    setup(400, 200, 4, 32, true); for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { bool in = x < 200; for (int c = 0; c < 3; ++c) put(x, y, c, in ? 2 : 999); put(x, y, 3, in); }
    give({{mcKeyPitch, 25}, {mcKeyYaw, 3.3}, {mcKeyLayout, 1}}); int16 r = drive(m, false, data); float hi = 0, lowA = 1; float* d = (float*)dst.data();
    for (int i = 0; i < W * H; ++i) { hi = std::max(hi, d[i * 4]); lowA = std::min(lowA, d[i * 4 + 3]); }
    ok(r == 0 && hi < 2.001f && lowA == 0, "half equirect with alpha: no hidden colour bleed"); }
  { // taller than 2:1 and a selection
    setup(300, 200, 3, 8, false); for (size_t i = 0; i < src.size(); ++i) src[i] = (uint8_t)rand(); big.filterRect32 = box(10, 20, 190, 90);
    give({{mcKeyYaw, 90}}); int16 r = drive(m, false, data); bool out = true, in = false;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { bool same = !memcmp(&src[(y * W + x) * 3], &dst[(y * W + x) * 3], 3); bool sel = x >= 20 && x < 90 && y >= 10 && y < 150; if (!sel) out &= same; else in |= !same; }
    ok(r == 0 && out && in, "only the selection inside the top 2:1 changes"); }
  { setup(600, 300, 3, 8, false); give({{mcKeyYaw, 90}}); abortAfter = 1; ok(drive(m, false, data) == userCanceledErr, "Esc cancels"); }
  { // Last Filter: settings come from the parameters handle, no dialog
    setup(360, 180, 3, 8, false); for (size_t i = 0; i < src.size(); ++i) src[i] = (uint8_t)rand();
    give({{mcKeyYaw, 10}}); drive(m, false, data); auto first = dst; dp.descriptor = nullptr; int16 r = drive(m, false, data); ok(r == 0 && dst == first && dst != src, "Last Filter repeats the stored settings"); }
  if (argc == 1) { setup(8192, 4096, 4, 32, true); give({{mcKeyPitch, 30}, {mcKeyYaw, 20}}); DWORD t = GetTickCount(); int16 r = drive(m, false, data); char s[99]; snprintf(s, 99, "8192x4096 32-bit layer in %.1f s on %lu threads", (GetTickCount() - t) / 1000., (unsigned long)std::thread::hardware_concurrency()); ok(r == 0, s); }
  std::printf(fails ? "%d FAILED\n" : "all passed\n", fails); return fails;
}
