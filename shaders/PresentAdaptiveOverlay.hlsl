// SPDX-License-Identifier: GPL-3.0-only
// PresentBlit with adaptive width and the video overlay: the pixel shader of
// the ultrawide plan (VideoPresenter::ensureAdaptivePasses). The adaptive plan
// shares the overlay root signature (24 constants, t1), so this variant must
// declare both; the plain adaptive variant keeps the 16-constant contract that
// the presentation scaling tests build around.
#define VEYRA_ADAPTIVE_WIDTH 1
#define VEYRA_PRESENT_OVERLAY 1
#include "PresentBlit.hlsl"
