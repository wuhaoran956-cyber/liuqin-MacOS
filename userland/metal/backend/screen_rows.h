// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace adreno {

// A frame of the compositor and the panel's memory, for the shader that puts one into the other. The panel's rows are the columns of a
// tablet held landscape: its pixel (x, y) shows the frame's (y, width - 1 - x), as in the display driver's own copy
// (native_legacy_blit_turned of patches/gopframebuffer). A thread moves screenBlock by screenBlock pixels.
struct ScreenRows {
    uint64_t frame, screen;                            // addresses of the first pixels
    uint32_t frameBytesPerRow, screenBytesPerRow;
    uint32_t width;                                    // the screen's, and the frame's height
    uint32_t half;                                     // the frame has 16-bit floats, red first, instead of the screen's bytes
    uint32_t linear;                                   // and they are not encoded with sRGB's curve yet
};
constexpr uint32_t screenBlock = 4;

}  // namespace adreno
