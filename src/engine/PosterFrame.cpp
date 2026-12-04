#include "veyra/engine/PosterFrame.h"
#include "veyra/Log.h"

// FFmpeg headers are C: they must be included inside extern "C", otherwise the
// linker looks for C++-mangled names and every sws_* symbol goes unresolved.
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <format>

namespace veyra::engine {
// Small RGBA8 preview of one decoded frame for the UI (minimal-mode bar).
// Uses swscale, so every pixel format the decoder can hand us is covered.
// Deliberately CPU-only and called once per open: it must never touch the
// playback path or the GPU queue. Returns false when the frame cannot be
// converted; callers keep an empty poster instead of a fake one.
bool makePosterFrame(const AVFrame* frame, uint32_t maxWidth, uint32_t maxHeight,
                     std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height) {
    rgba.clear(); width = 0; height = 0;
    if (frame == nullptr || frame->width <= 0 || frame->height <= 0 || maxWidth == 0 || maxHeight == 0) return false;
    // Hardware frames (D3D12VA/D3D11VA) keep their pixels in a GPU texture and
    // swscale only reads system memory. Handing one to it made FFmpeg log
    // "swscaler: d3d12 is not supported as input pixel format" and left the
    // poster empty; Remote Play, which decodes through D3D12VA, hit that on
    // every open. Download one copy first, then convert that.
    AVFrame* download = nullptr;
    const AVFrame* input = frame;
    if (frame->format == AV_PIX_FMT_D3D12 || frame->format == AV_PIX_FMT_D3D11) {
        download = av_frame_alloc();
        if (download == nullptr) return false;
        if (av_hwframe_transfer_data(download, frame, 0) < 0 ||
            download->width <= 0 || download->height <= 0) {
            av_frame_free(&download);
            return false;
        }
        input = download;
    }
    const double scale = std::min({1.0, double(maxWidth) / input->width, double(maxHeight) / input->height});
    const int outWidth = std::max(2, int(std::lround(input->width * scale)));
    const int outHeight = std::max(2, int(std::lround(input->height * scale)));
    SwsContext* sws = sws_getCachedContext(nullptr, input->width, input->height,
        static_cast<AVPixelFormat>(input->format), outWidth, outHeight, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (sws == nullptr) { av_frame_free(&download); return false; }
    rgba.assign(size_t(outWidth) * outHeight * 4, 0);
    uint8_t* destination[4] = {rgba.data(), nullptr, nullptr, nullptr};
    int stride[4] = {outWidth * 4, 0, 0, 0};
    const int rows = sws_scale(sws, input->data, input->linesize, 0, input->height, destination, stride);
    sws_freeContext(sws);
    // One line per open: tells a real poster from a silently empty bar without
    // guessing from a screenshot.
    veyra::log::info("poster", std::format("source={}x{} format={} hwDownload={} -> {}x{} ok={}",
        frame->width, frame->height, frame->format, download != nullptr ? "yes" : "no",
        outWidth, outHeight, rows == outHeight ? "true" : "false"));
    av_frame_free(&download);
    if (rows != outHeight) { rgba.clear(); return false; }
    width = uint32_t(outWidth); height = uint32_t(outHeight);
    return true;
}
}
