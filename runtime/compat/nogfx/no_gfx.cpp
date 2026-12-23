// SPDX-License-Identifier: GPL-3.0-or-later
// What the runtime calls in the graphics shell, for a build without it (NXRT_BUILD_GFX=OFF: the runtime's tests alone).
#include <cstdint>

namespace nxrt::gfx { void wait_screenshot_writes() {} }
namespace nxrt::extras { void hdr_note_layer_luminance(bool, unsigned, unsigned) {} }
namespace nxrt::nvn::be::gpu {
uint64_t last_serial() { return 0; }
bool serial_done(uint64_t) { return true; }
}
