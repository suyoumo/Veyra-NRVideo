#include "veyra/engine/StreamShare.h"

#include "veyra/Log.h"

#include <dxgi1_6.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <mutex>
#include <string>

namespace veyra::engine {
namespace {
using Microsoft::WRL::ComPtr;

// The Sunshine fork's encoder path consumes 8-bit RGBA through its normal SDR
// shaders. HDR10 (R10G10B10A2) and scRGB (FP16) frames are left alone.
bool supportedFormat(DXGI_FORMAT format) {
    return format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_B8G8R8A8_UNORM;
}

void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    list->ResourceBarrier(1, &barrier);
}

uint64_t nowQpc() {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return uint64_t(value.QuadPart);
}
} // namespace

struct StreamShare::State {
    std::atomic<bool> enabled{false};
    std::atomic<uint64_t> skipped{0};
    mutable std::mutex mutex;

    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12Resource> sinks[kStreamShareSlots];

    // Borrowed from the presenter; the named handle keeps it alive for readers.
    ID3D12Fence* fence = nullptr;
    HANDLE fenceHandle = nullptr;

    HANDLE mapping = nullptr;
    StreamShareInfo* info = nullptr;

    uint32_t width = 0, height = 0, format = 0;
    uint32_t generation = 0;
    uint32_t observedGeneration = 0;
    uint64_t lastAttachAttemptMs = 0;
    uint64_t published = 0;
    uint64_t consumed = 0;

    bool pending = false;
    uint32_t pendingSlot = 0;
    bool warnedUnsharedFence = false;

    std::wstring error;

    ~State() {
        for (uint32_t i = 0; i < kStreamShareSlots; ++i) {
            sinks[i].Reset();
        }
        if (fenceHandle) {
            CloseHandle(fenceHandle);
        }
        if (info && mapping) {
            UnmapViewOfFile(info);
            info = nullptr;
        }
        if (mapping) {
            CloseHandle(mapping);
        }
    }

    void fail(std::wstring message) {
        error = std::move(message);
        log::warn("stream-share", std::format("idle: {}", std::string(error.begin(), error.end())));
    }

    // The block belongs to Sunshine's display_veyra backend; it only exists
    // while a stream is being prepared.
    bool attach() {
        mapping = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kStreamShareInfoName);
        if (!mapping) {
            return false;
        }
        info = static_cast<StreamShareInfo*>(MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(StreamShareInfo)));
        if (!info) {
            CloseHandle(mapping);
            mapping = nullptr;
            fail(L"MapViewOfFile failed");
            return false;
        }
        if (info->magic != kStreamShareMagic || info->version != kStreamShareVersion || info->structSize != sizeof(StreamShareInfo)) {
            fail(L"consumer block does not match this build");
            detach();
            return false;
        }
        info->producerPid = GetCurrentProcessId();
        // A fresh attachment starts the counter again; the consumer notices the
        // counter going backwards and resets its own.
        info->published = 0;
        info->consumed = 0;
        generation = 0;
        published = 0;
        consumed = 0;
        return true;
    }

    void detach() {
        for (uint32_t i = 0; i < kStreamShareSlots; ++i) {
            sinks[i].Reset();
        }
        if (info && mapping) {
            UnmapViewOfFile(info);
            info = nullptr;
        }
        if (mapping) {
            CloseHandle(mapping);
            mapping = nullptr;
        }
    }

    // Open the consumer's textures for this generation. They live in Sunshine's
    // D3D11 device, so the handles are duplicated out of its process.
    bool openSinks(ID3D12Device* sourceDevice, uint32_t w, uint32_t h, DXGI_FORMAT fmt) {
        if (generation == info->generation && sinks[0] && sinks[1]) {
            return true;
        }
        if (info->width != w || info->height != h || info->format != unsigned(fmt)) {
            static bool warned = false;
            if (!warned) {
                warned = true;
                log::info("stream-share", std::format("frame {}x{} format={} does not match sink {}x{} format={}; share idle",
                    w, h, unsigned(fmt), info->width, info->height, info->format));
            }
            return false;
        }
        device = sourceDevice;
        HANDLE process = OpenProcess(PROCESS_DUP_HANDLE, FALSE, info->consumerPid);
        if (!process) {
            fail(L"OpenProcess(consumer) failed");
            return false;
        }
        for (uint32_t i = 0; i < kStreamShareSlots; ++i) {
            sinks[i].Reset();
            HANDLE local = nullptr;
            if (!DuplicateHandle(process, (HANDLE)(uintptr_t) info->textureHandleValue[i], GetCurrentProcess(), &local, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
                CloseHandle(process);
                fail(std::format(L"DuplicateHandle(sink {}) failed", i));
                return false;
            }
            const HRESULT opened = device->OpenSharedHandle(local, IID_PPV_ARGS(&sinks[i]));
            CloseHandle(local);
            if (FAILED(opened)) {
                CloseHandle(process);
                fail(std::format(L"OpenSharedHandle(sink {}) hr=0x{:X}", i, unsigned(opened)));
                return false;
            }
        }
        CloseHandle(process);
        generation = info->generation;
        width = w;
        height = h;
        format = unsigned(fmt);
        log::info("stream-share", std::format("sinks open {}x{} format={} generation={}", w, h, unsigned(fmt), generation));
        return true;
    }

    bool shareFence(ID3D12Fence* sourceFence) {
        if (fence != sourceFence || !fenceHandle) {
            if (fenceHandle) {
                CloseHandle(fenceHandle);
                fenceHandle = nullptr;
            }
            fence = sourceFence;
            const HRESULT shared = device->CreateSharedHandle(fence, nullptr, GENERIC_ALL, kStreamShareFenceName, &fenceHandle);
            if (FAILED(shared)) {
                // The shared-ring fallback presenter does not create the fence with
                // D3D12_FENCE_FLAG_SHARED. Keep the share armed for a later one.
                fenceHandle = nullptr;
                if (!warnedUnsharedFence) {
                    warnedUnsharedFence = true;
                    log::warn("stream-share", std::format("presentation fence is not shareable hr=0x{:X}; waiting for a shared-ring presenter", unsigned(shared)));
                }
                return false;
            }
            log::info("stream-share", "presentation fence shared");
        }
        // A new consumer block (session or encoder probe) starts with zeroed
        // handle fields, so these are refreshed even when the fence is the same.
        info->fenceHandleValue = uint64_t(uintptr_t(fenceHandle));
        info->producerPid = GetCurrentProcessId();
        return true;
    }
};

StreamShare::StreamShare(): state_(std::make_shared<State>()) {}

StreamShare::~StreamShare() = default;

void StreamShare::setEnabled(bool on) {
    auto& s = *state_;
    const bool was = s.enabled.exchange(on);
    if (was == on) {
        return;
    }
    log::info("stream-share", on ? "enabled" : "disabled");
}

bool StreamShare::enabled() const {
    return state_->enabled.load();
}

bool StreamShare::record(ID3D12GraphicsCommandList* list, const Frame& frame) {
    auto& s = *state_;
    if (!s.enabled.load(std::memory_order_relaxed) || !list || !frame.texture) {
        return false;
    }
    if (!supportedFormat(frame.format)) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            log::info("stream-share", std::format("format {} is not 8-bit RGBA; share idle", unsigned(frame.format)));
        }
        return false;
    }
    if (frame.width < 2 || frame.height < 2) {
        return false;
    }
    std::unique_lock lock(s.mutex, std::try_to_lock);
    if (!lock) {
        ++s.skipped;
        return false;
    }
    if (!s.info) {
        // A sink only exists while a Sunshine session prepares; probe for it at
        // a slow cadence instead of every presented frame.
        const uint64_t now = GetTickCount64();
        if (now - s.lastAttachAttemptMs < 500) {
            return false;
        }
        s.lastAttachAttemptMs = now;
        if (!s.attach()) {
            return false;
        }
        s.observedGeneration = s.info->generation;
    } else if (s.info->generation != s.observedGeneration) {
        // The consumer replaced its block (new session or encoder probe): the
        // old mapping may be dead even though the name still resolves.
        s.detach();
        s.observedGeneration = 0;
        return false;
    }
    if (!s.info->active) {
        return false;
    }
    ComPtr<ID3D12Device> device;
    if (FAILED(frame.texture->GetDevice(IID_PPV_ARGS(&device)))) {
        return false;
    }
    if (!s.openSinks(device.Get(), frame.width, frame.height, frame.format)) {
        return false;
    }
    const uint64_t consumed = s.info->consumed;
    s.consumed = consumed;
    const uint64_t inFlight = s.published > consumed ? s.published - consumed : 0;
    if (inFlight >= kStreamShareSlots) {
        ++s.skipped;
        return false;
    }
    const uint32_t slot = uint32_t(s.published % kStreamShareSlots);
    if (!s.sinks[slot]) {
        return false;
    }
    transition(list, frame.texture, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(list, s.sinks[slot].Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
    list->CopyResource(s.sinks[slot].Get(), frame.texture);
    transition(list, s.sinks[slot].Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
    transition(list, frame.texture, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
    s.pending = true;
    s.pendingSlot = slot;
    return true;
}

void StreamShare::submitted(ID3D12Fence* fence, uint64_t value) {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    if (!s.pending) {
        return;
    }
    s.pending = false;
    if (!fence || !value || !s.info) {
        return;
    }
    if (!s.shareFence(fence)) {
        return;
    }
    // `fenceValue` precedes `published` so a reader that sees the new count can
    // wait on the value that covers the copy.
    s.info->fenceValue = value;
    s.info->qpc = nowQpc();
    ++s.published;
    s.info->published = s.published;
}

void StreamShare::discarded() {
    auto& s = *state_;
    std::lock_guard lock(s.mutex);
    s.pending = false;
}

StreamShare::Status StreamShare::status() const {
    auto& s = *state_;
    Status out;
    std::lock_guard lock(s.mutex);
    out.active = s.enabled.load();
    out.width = s.width;
    out.height = s.height;
    out.format = s.format;
    out.published = s.published;
    out.skipped = s.skipped.load();
    out.generation = s.generation;
    out.error = s.error;
    return out;
}

} // namespace veyra::engine
