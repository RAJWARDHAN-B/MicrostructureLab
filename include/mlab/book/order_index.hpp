#pragma once

#include "mlab/core/assert.hpp"
#include "mlab/memory/object_pool.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

namespace mlab {

class OpenAddressingIndex {
public:
    explicit OpenAddressingIndex(std::size_t capacity)
        : slots_(table_size_for(capacity)), max_entries_(capacity) {}

    [[nodiscard]] bool insert(std::uint64_t id, std::uint32_t value) noexcept {
        if (size_ >= max_entries_) {
            return false;
        }

        const auto mask = slots_.size() - 1U;
        auto slot = static_cast<std::size_t>(hash(id)) & mask;
        for (std::size_t probes = 0; probes < slots_.size(); ++probes) {
            auto& candidate = slots_[slot];
            if (!candidate.occupied) {
                candidate = Slot{id, value, true};
                ++size_;
                return true;
            }
            if (candidate.id == id) {
                return false;
            }
            slot = (slot + 1U) & mask;
        }
        return false;
    }

    [[nodiscard]] std::optional<std::uint32_t> find(std::uint64_t id) const noexcept {
        const auto mask = slots_.size() - 1U;
        auto slot = static_cast<std::size_t>(hash(id)) & mask;
        for (std::size_t probes = 0; probes < slots_.size(); ++probes) {
            const auto& candidate = slots_[slot];
            if (!candidate.occupied) {
                return std::nullopt;
            }
            if (candidate.id == id) {
                return candidate.value;
            }
            slot = (slot + 1U) & mask;
        }
        return std::nullopt;
    }

    [[nodiscard]] bool erase(std::uint64_t id) noexcept {
        const auto mask = slots_.size() - 1U;
        auto hole = static_cast<std::size_t>(hash(id)) & mask;
        for (std::size_t probes = 0; probes < slots_.size(); ++probes) {
            const auto& candidate = slots_[hole];
            if (!candidate.occupied) {
                return false;
            }
            if (candidate.id == id) {
                break;
            }
            hole = (hole + 1U) & mask;
            if (probes + 1U == slots_.size()) {
                return false;
            }
        }

        auto scan = (hole + 1U) & mask;
        while (slots_[scan].occupied) {
            const auto home = static_cast<std::size_t>(hash(slots_[scan].id)) & mask;
            const auto scan_distance = (scan - home) & mask;
            const auto hole_distance = (hole - home) & mask;
            if (hole_distance < scan_distance) {
                slots_[hole] = slots_[scan];
                hole = scan;
            }
            scan = (scan + 1U) & mask;
        }
        slots_[hole] = Slot{};
        --size_;
        return true;
    }

    [[nodiscard]] bool replace(std::uint64_t old_id, std::uint64_t new_id,
                               std::uint32_t value) noexcept {
        if (old_id == new_id || !find(old_id) || find(new_id)) {
            return false;
        }
        return erase(old_id) && insert(new_id, value);
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return size_;
    }

    [[nodiscard]] std::size_t capacity() const noexcept {
        return max_entries_;
    }

private:
    struct Slot {
        std::uint64_t id{0};
        std::uint32_t value{kNilIndex};
        bool occupied{false};
    };

    [[nodiscard]] static std::size_t table_size_for(std::size_t capacity) {
        if (capacity > std::numeric_limits<std::size_t>::max() / 2U) {
            throw std::length_error("OpenAddressingIndex capacity is too large");
        }
        const auto required = capacity == 0 ? std::size_t{1} : capacity * 2U;
        std::size_t table_size = 1;
        while (table_size < required) {
            if (table_size > std::numeric_limits<std::size_t>::max() / 2U) {
                throw std::length_error("OpenAddressingIndex capacity is too large");
            }
            table_size *= 2U;
        }
        return table_size;
    }

    [[nodiscard]] static constexpr std::uint64_t hash(std::uint64_t value) noexcept {
        value += 0x9e3779b97f4a7c15ULL;
        value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
        return value ^ (value >> 31U);
    }

    std::vector<Slot> slots_;
    std::size_t max_entries_;
    std::size_t size_{0};
};

class PagedDirectIndex {
public:
    static constexpr std::size_t kPageSize = 256;

    // Every live id needs at most one live page, so `capacity` pages always suffice. The arena is
    // left uninitialized so the OS commits physical memory only for pages that are actually used.
    explicit PagedDirectIndex(std::size_t capacity)
        : directory_(capacity), entries_(allocate_arena(capacity)), live_counts_(capacity, 0),
          max_entries_(capacity) {
        free_pages_.reserve(capacity);
        for (auto page = capacity; page > 0; --page) {
            free_pages_.push_back(static_cast<std::uint32_t>(page - 1U));
        }
    }

    [[nodiscard]] bool insert(std::uint64_t id, std::uint32_t value) noexcept {
        if (size_ >= max_entries_ || find(id)) {
            return false;
        }
        place(id, value);
        ++size_;
        return true;
    }

    [[nodiscard]] std::optional<std::uint32_t> find(std::uint64_t id) const noexcept {
        const auto page = directory_.find(id / kPageSize);
        if (!page) {
            return std::nullopt;
        }
        const auto value = entry(*page, id);
        return value == kNilIndex ? std::nullopt : std::optional<std::uint32_t>{value};
    }

    [[nodiscard]] bool erase(std::uint64_t id) noexcept {
        const auto page = directory_.find(id / kPageSize);
        if (!page || entry(*page, id) == kNilIndex) {
            return false;
        }
        release(*page, id);
        --size_;
        return true;
    }

    [[nodiscard]] bool replace(std::uint64_t old_id, std::uint64_t new_id,
                               std::uint32_t value) noexcept {
        if (old_id == new_id || !find(old_id) || find(new_id)) {
            return false;
        }
        // Release first so a full index can still move an id onto a fresh page.
        release(*directory_.find(old_id / kPageSize), old_id);
        place(new_id, value);
        return true;
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return size_;
    }

    [[nodiscard]] std::size_t capacity() const noexcept {
        return max_entries_;
    }

    [[nodiscard]] std::size_t page_count() const noexcept {
        return directory_.size();
    }

private:
    [[nodiscard]] static std::unique_ptr<std::uint32_t[]> allocate_arena(std::size_t capacity) {
        if (capacity > static_cast<std::size_t>(kNilIndex) ||
            capacity > std::numeric_limits<std::size_t>::max() / kPageSize) {
            throw std::length_error("PagedDirectIndex capacity is too large");
        }
        return std::unique_ptr<std::uint32_t[]>(new std::uint32_t[capacity * kPageSize]);
    }

    [[nodiscard]] std::uint32_t& entry(std::uint32_t page, std::uint64_t id) noexcept {
        return entries_[static_cast<std::size_t>(page) * kPageSize +
                        static_cast<std::size_t>(id % kPageSize)];
    }

    [[nodiscard]] std::uint32_t entry(std::uint32_t page, std::uint64_t id) const noexcept {
        return entries_[static_cast<std::size_t>(page) * kPageSize +
                        static_cast<std::size_t>(id % kPageSize)];
    }

    void place(std::uint64_t id, std::uint32_t value) noexcept {
        const auto page_id = id / kPageSize;
        auto page = directory_.find(page_id);
        if (!page) {
            MLAB_VERIFY(!free_pages_.empty());
            page = free_pages_.back();
            free_pages_.pop_back();
            std::fill_n(&entries_[static_cast<std::size_t>(*page) * kPageSize], kPageSize,
                        kNilIndex);
            MLAB_VERIFY(directory_.insert(page_id, *page));
        }
        entry(*page, id) = value;
        ++live_counts_[*page];
    }

    void release(std::uint32_t page, std::uint64_t id) noexcept {
        entry(page, id) = kNilIndex;
        if (--live_counts_[page] == 0) {
            MLAB_VERIFY(directory_.erase(id / kPageSize));
            free_pages_.push_back(page);
        }
    }

    OpenAddressingIndex directory_;
    std::unique_ptr<std::uint32_t[]> entries_;
    std::vector<std::uint32_t> live_counts_;
    std::vector<std::uint32_t> free_pages_;
    std::size_t max_entries_;
    std::size_t size_{0};
};

}  // namespace mlab
