// SPDX-FileCopyrightText: Copyright 2025 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
// bbport: how many tracked images watch each guest page, readable without the texture cache's
// lock. From Awakenchan/LanternEngine, gpu/shadps4/video_core/texture_cache/watched_pages.h,
// after docs/pipeline_compiles.md ("Waits behind the draw recording thread").

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace VideoCore {

/// The pages each tracked image protects (TextureCache::WatchPages, called beside
/// PageManager::UpdatePageWatchers: the same ranges, counted per 4 KiB page), per 4 KiB page.
///
/// A write fault on a page no tracked image watches (a buffer's page: most faults) needs nothing
/// from the texture cache, so the guest thread does not take its lock, which the draw recording
/// thread holds while it creates an image or uploads one (0.5-0.6 s each with memory short).
/// Without this the guest thread's fault waited for that lock and the frame with it. The page
/// manager's own counts cannot answer this without the same locks, and they also count buffer
/// regions, which the texture cache does not need to hear about.
///
/// TextureCache::InvalidateMemory already skips the lock when no image is registered in the
/// faulting 1 MiB page (BB_FAULT_TEX_SKIP); this is that check at 4 KiB and on the tracked set
/// instead of the registered one, so it also skips pages of a 1 MiB page that hold another
/// image.
///
/// Writers hold the texture cache's lock (one at a time); readers may be any thread. A reader
/// that races with a track sees the page either way: unwatched, its write lands before the
/// image's upload reads the memory; watched, it takes the lock as before. Counts go up before
/// the pages are protected and down after they are unprotected.
class WatchedPages {
public:
    static constexpr std::uint32_t PageBits = 12;      ///< the page manager's 4 KiB pages
    static constexpr std::uint32_t ChunkPageBits = 16; ///< 256 MiB of guest memory per chunk
    static constexpr std::uint32_t AddressBits = 40;   ///< guest addresses (page manager)

    /// `delta` (+1/-1) for every page of [address, address + size), as
    /// PageManager::UpdatePageWatchers counts them. Writers hold the texture cache's lock.
    void Add(std::uint64_t address, std::uint64_t size, int delta) {
        const std::uint64_t first = address >> PageBits;
        const std::uint64_t end = (address + size + PageSize - 1) >> PageBits;
        for (std::uint64_t page = first; page < end; ++page) {
            const std::uint64_t chunk = page >> ChunkPageBits;
            if (chunk >= NumChunks) {
                return;
            }
            Count* counts = chunks[chunk].load(std::memory_order_relaxed);
            if (!counts) {
                if (delta < 0) {
                    continue;
                }
                owned.push_back(std::make_unique<Count[]>(ChunkPages));
                counts = owned.back().get();
                chunks[chunk].store(counts, std::memory_order_release);
            }
            Count& count = counts[page & (ChunkPages - 1)];
            const std::uint32_t now = count.load(std::memory_order_relaxed);
            // One writer: a plain read-modify-write (no locked instruction per page).
            count.store(static_cast<std::uint16_t>(delta < 0 ? (now ? now - 1 : 0) : now + 1),
                        std::memory_order_release);
        }
    }

    /// Whether a tracked image watches a page of [address, address + size). Any thread.
    [[nodiscard]] bool Any(std::uint64_t address, std::uint64_t size) const noexcept {
        const std::uint64_t first = address >> PageBits;
        const std::uint64_t end = (address + std::max<std::uint64_t>(size, 1) + PageSize - 1) >>
                                  PageBits;
        for (std::uint64_t page = first; page < end; ++page) {
            const std::uint64_t chunk = page >> ChunkPageBits;
            if (chunk >= NumChunks) {
                return true; // outside the table: assume watched (the locked path)
            }
            const Count* counts = chunks[chunk].load(std::memory_order_acquire);
            if (counts && counts[page & (ChunkPages - 1)].load(std::memory_order_acquire) != 0) {
                return true;
            }
        }
        return false;
    }

private:
    using Count = std::atomic<std::uint16_t>;
    static constexpr std::uint64_t PageSize = std::uint64_t{1} << PageBits;
    static constexpr std::size_t ChunkPages = std::size_t{1} << ChunkPageBits;
    static constexpr std::size_t NumChunks = std::size_t{1}
                                             << (AddressBits - PageBits - ChunkPageBits);
    std::array<std::atomic<Count*>, NumChunks> chunks{};
    std::vector<std::unique_ptr<Count[]>> owned; ///< writers only
};

} // namespace VideoCore
