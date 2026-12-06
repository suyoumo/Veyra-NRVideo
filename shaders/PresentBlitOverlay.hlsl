// SPDX-License-Identifier: GPL-3.0-only
// PresentBlit with the video overlay (engine/VideoOverlay.h): the variant
// VideoPresenter presents with. It adds the overlay constants at 20..27 on top
// of 2.2.4's Dolby Vision extras (16..19): 28 root constants and a second
// texture (t1); the plain PresentBlit keeps its own contract for tools.
#define VEYRA_PRESENT_OVERLAY 1
#include "PresentBlit.hlsl"
