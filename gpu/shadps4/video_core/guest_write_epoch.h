// bbport: the guest memory content epoch.
#pragma once
#include <atomic>
#include "common/types.h"

namespace VideoCore {
/// bbport: incremented by every GPU-side write into guest memory: a fence value, a WriteData
/// label, an occlusion or zpass dump, a release-memory or semaphore write, a host-side copy, a
/// buffer or image read-back.
///
/// A buffer range memo (Rasterizer::ResolveBuffer) keeps an arena copy of guest bytes; a GPU
/// write updates the guest's copy behind it, so every entry resolved before the write is older
/// than memory and must be resolved again. The writes are small and few per draw, so one counter
/// is cheaper than tracking the written ranges and invalidates the memo conservatively.
///
/// Unlike a guest CPU write, this class is invisible to the memo's verify mode: ObtainBuffer
/// answers a clean range from the same arena, so a stale memo entry and a fresh resolve compare
/// equal. This counter is the memo's only defense against a writer it does not own, so every
/// writer has to bump it.
///
/// Release on the bump, acquire on the read: a reader that sees the new epoch then also sees the
/// write that caused it, so a resolve cannot pair the new epoch with a pre-write arena copy. Both
/// orders are plain moves on x86 and cost nothing on the target machine.
inline std::atomic<u64> guest_write_epoch{0};

inline void NoteGuestWrite() noexcept {
    guest_write_epoch.fetch_add(1, std::memory_order_release);
}

[[nodiscard]] inline u64 GuestWriteEpoch() noexcept {
    return guest_write_epoch.load(std::memory_order_acquire);
}
} // namespace VideoCore
