#pragma once
#include <vector>
#include "equirect_transform.h"

namespace mooncloud {
// Small RGBA (premultiplied) copy of the layer for the dialog preview.
struct Preview {
  int width = 0, height = 0;
  std::vector<float> rgba;
  bool linear = false;  // 32-bit documents hold linear light: encode for display
};
// Modal dialog. Returns true on OK with p updated. parent is the HWND.
bool showDialog(void* parent, const Preview& preview, EquirectParams& p);
void showAbout(void* parent);
}  // namespace mooncloud
