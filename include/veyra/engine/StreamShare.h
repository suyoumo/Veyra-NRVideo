#pragma once
// StreamShare publishes the frame the presenter is about to show so the bundled
// Sunshine fork (capture = veyra) can encode Veyra's own output instead of
// duplicating the composed desktop.
//
// Ownership (forced by the driver: D3D11 cannot open a D3D12 shared texture,
// while D3D12 can open a D3D11 one):
//   * Sunshine creates the two destination textures and owns the shared block
//     (Local\VeyraStreamSink), so it decides the sink geometry.
//   * Veyra copies the finished frame into one of them inside the presentation
//     command list, and shares its presentation fence (named handle plus pid)
//     so the reader can wait for the exact GPU point that covers the copy.
// Engine thread only.
#include "veyra/engine/PresentCapture.h"
#include <d3d12.h>
#include <cstdint>
#include <memory>
#include <string>

namespace veyra::engine {

// Shared contract with Sunshine's display_veyra backend. The magic, field order
// and size are ABI: append only, bump the version.
inline constexpr uint64_t kStreamShareMagic = 0x314B4E4953525956ull; // "VYRSINK1" little endian
inline constexpr uint32_t kStreamShareVersion = 1;
inline constexpr uint32_t kStreamShareSlots = 2;
inline constexpr wchar_t kStreamShareInfoName[] = L"Local\\VeyraStreamSink";
inline constexpr wchar_t kStreamShareFenceName[] = L"Local\\VeyraStreamFence";

struct StreamShareInfo {
    uint64_t magic = kStreamShareMagic;
    uint32_t version = kStreamShareVersion;
    uint32_t structSize = sizeof(StreamShareInfo);
    uint32_t width = 0;       // sink geometry, written by the consumer
    uint32_t height = 0;
    uint32_t format = 0;      // DXGI_FORMAT of both slots
    uint32_t slotCount = kStreamShareSlots;
    // Bumped by the consumer whenever it recreates textures or starts a session.
    volatile uint32_t generation = 0;
    volatile uint32_t active = 0;   // 1 while the consumer is streaming
    // Frames published so far; slot of frame N (0-based) is N % slotCount.
    volatile uint64_t published = 0;
    // Highest slot the consumer has finished copying.
    volatile uint64_t consumed = 0;
    // Presentation fence value that covers the copy of the newest published
    // frame. Written before `published` is bumped.
    volatile uint64_t fenceValue = 0;
    // Fence sharing: the consumer duplicates this handle out of `producerPid`
    // and opens it with ID3D11Device5::OpenSharedFence.
    uint64_t fenceHandleValue = 0;
    uint32_t producerPid = 0;
    // Texture sharing: the producer duplicates these handles out of
    // `consumerPid` and opens them with ID3D12Device::OpenSharedHandle.
    uint32_t consumerPid = 0;
    uint64_t textureHandleValue[2] = {0, 0};
    uint64_t qpc = 0;   // QueryPerformanceCounter at that presentation
};
static_assert(sizeof(StreamShareInfo) == 104, "StreamShareInfo layout is shared with Sunshine");

// Copies the presented frame into the consumer's textures.
class StreamShare final : public PresentCapture {
public:
    StreamShare();
    ~StreamShare() override;
    // Any thread. Publishing starts with the next presented frame.
    void setEnabled(bool on);
    bool enabled() const;
    bool needsFrame() const override { return false; }
    bool record(ID3D12GraphicsCommandList*, const Frame&) override;
    // The presentation fence and the value that covers the recorded copy.
    void submitted(ID3D12Fence*, uint64_t) override;
    void discarded() override;
    struct Status {
        bool active = false;
        uint32_t width = 0, height = 0;
        uint64_t published = 0, skipped = 0;
        uint32_t format = 0;
        uint32_t generation = 0;
        std::wstring error;
    };
    Status status() const;
private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace veyra::engine
