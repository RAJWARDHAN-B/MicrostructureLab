#pragma once

#include "mlab/book/level_bitmap.hpp"
#include "mlab/core/assert.hpp"
#include "mlab/core/types.hpp"
#include "mlab/memory/object_pool.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace mlab {

class PriceLadder {
public:
    static constexpr std::uint32_t kSlotCount = LevelBitmap::kSlotCount;
    static constexpr std::uint32_t kCenterSlot = kSlotCount / 2U;

    struct Level {
        std::uint64_t total_qty{0};
        std::uint32_t order_count{0};
        std::uint32_t head{kNilIndex};
        std::uint32_t tail{kNilIndex};
    };

    struct Statistics {
        std::uint64_t dense_accesses{0};
        std::uint64_t recenter_count{0};
        std::uint64_t sparse_fallback_count{0};
    };

    static constexpr std::size_t kDefaultSparseCapacity = 1024;

    /// All storage, including room for `sparse_capacity` out-of-window levels, is reserved here.
    explicit PriceLadder(std::size_t sparse_capacity = kDefaultSparseCapacity)
        : dense_levels_(kSlotCount), sparse_pool_(sparse_capacity) {
        if (sparse_capacity > static_cast<std::size_t>(kNilIndex)) {
            throw std::length_error("PriceLadder sparse capacity exceeds its 32-bit index range");
        }
        sparse_entries_.reserve(sparse_capacity);
        sparse_free_.reserve(sparse_capacity);
        for (auto slot = sparse_capacity; slot > 0; --slot) {
            sparse_free_.push_back(static_cast<std::uint32_t>(slot - 1U));
        }
    }

    [[nodiscard]] Level* find(Price price) {
        if (const auto slot = slot_for(price); slot && present_.contains(*slot)) {
            return &dense_levels_[*slot];
        }
        const auto sparse_it = sparse_lower_bound(price);
        return sparse_it == sparse_entries_.end() || sparse_it->price != price
                   ? nullptr
                   : &sparse_pool_[sparse_it->slot];
    }

    [[nodiscard]] const Level* find(Price price) const {
        if (const auto slot = slot_for(price); slot && present_.contains(*slot)) {
            return &dense_levels_[*slot];
        }
        const auto sparse_it = sparse_lower_bound(price);
        return sparse_it == sparse_entries_.end() || sparse_it->price != price
                   ? nullptr
                   : &sparse_pool_[sparse_it->slot];
    }

    /// Returns nullptr only when the price needs a new sparse level and sparse capacity is full.
    /// Returned pointers stay valid until the level is erased or the ladder re-centers.
    [[nodiscard]] Level* get_or_create(Price price) {
        if (!initialized_) {
            center_price_ = price;
            initialized_ = true;
        }

        auto slot = slot_for(price);
        if (!slot && recenter(price)) {
            slot = slot_for(price);
        }
        if (slot) {
            static_cast<void>(present_.set(*slot));
            ++statistics_.dense_accesses;
            return &dense_levels_[*slot];
        }

        auto* level = sparse_emplace(price);
        if (level != nullptr) {
            ++statistics_.sparse_fallback_count;
        }
        return level;
    }

    /// Updates occupancy and keeps the dense best-price bitmap in sync.
    [[nodiscard]] bool set_order_count(Price price, std::uint32_t order_count) {
        auto* level = find(price);
        if (level == nullptr) {
            return false;
        }
        const bool was_occupied = level->order_count != 0;
        const bool is_occupied = order_count != 0;
        level->order_count = order_count;
        if (was_occupied == is_occupied) {
            return true;
        }
        if (const auto slot = slot_for(price)) {
            if (is_occupied) {
                static_cast<void>(occupied_.set(*slot));
            } else {
                static_cast<void>(occupied_.clear(*slot));
            }
        }
        if (is_occupied) {
            if (!best_lowest_ || price < *best_lowest_) {
                best_lowest_ = price;
            }
            if (!best_highest_ || price > *best_highest_) {
                best_highest_ = price;
            }
        } else if (best_lowest_ == price || best_highest_ == price) {
            refresh_best_prices();
        }
        return true;
    }

    /// Erases an empty level. Occupied levels must first have their orders removed.
    [[nodiscard]] bool erase(Price price) {
        if (const auto slot = slot_for(price); slot && present_.contains(*slot)) {
            if (dense_levels_[*slot].order_count != 0) {
                return false;
            }
            static_cast<void>(occupied_.clear(*slot));
            dense_levels_[*slot] = Level{};
            static_cast<void>(present_.clear(*slot));
            return true;
        }
        const auto sparse_it = sparse_lower_bound(price);
        if (sparse_it == sparse_entries_.end() || sparse_it->price != price ||
            sparse_pool_[sparse_it->slot].order_count != 0) {
            return false;
        }
        sparse_pool_[sparse_it->slot] = Level{};
        sparse_free_.push_back(sparse_it->slot);
        sparse_entries_.erase(sparse_it);
        return true;
    }

    /// Returns the best occupied price. `highest` is true for bids, false for asks.
    [[nodiscard]] std::optional<Price> best_price(bool highest) const noexcept {
        return highest ? best_highest_ : best_lowest_;
    }

    template <typename Function>
    void for_each_level(bool highest, Function&& function) const {
        if (highest) {
            auto dense_slot = occupied_.find_highest();
            auto sparse = sparse_entries_.rbegin();
            while (dense_slot || sparse != sparse_entries_.rend()) {
                while (sparse != sparse_entries_.rend() &&
                       sparse_pool_[sparse->slot].order_count == 0) {
                    ++sparse;
                }
                const auto dense_price =
                    dense_slot ? price_for_slot(center_price_, *dense_slot) : std::nullopt;
                if (dense_price && (sparse == sparse_entries_.rend() || *dense_price >= sparse->price)) {
                    if (!std::invoke(function, *dense_price, dense_levels_[*dense_slot])) {
                        return;
                    }
                    dense_slot = occupied_.find_next_below(*dense_slot);
                } else if (sparse != sparse_entries_.rend()) {
                    if (!std::invoke(function, sparse->price, sparse_pool_[sparse->slot])) {
                        return;
                    }
                    ++sparse;
                } else {
                    dense_slot = dense_slot ? occupied_.find_next_below(*dense_slot) : std::nullopt;
                }
            }
            return;
        }

        auto dense_slot = occupied_.find_lowest();
        auto sparse = sparse_entries_.begin();
        while (dense_slot || sparse != sparse_entries_.end()) {
            while (sparse != sparse_entries_.end() && sparse_pool_[sparse->slot].order_count == 0) {
                ++sparse;
            }
            const auto dense_price =
                dense_slot ? price_for_slot(center_price_, *dense_slot) : std::nullopt;
            if (dense_price && (sparse == sparse_entries_.end() || *dense_price <= sparse->price)) {
                if (!std::invoke(function, *dense_price, dense_levels_[*dense_slot])) {
                    return;
                }
                dense_slot = occupied_.find_next_above(*dense_slot);
            } else if (sparse != sparse_entries_.end()) {
                if (!std::invoke(function, sparse->price, sparse_pool_[sparse->slot])) {
                    return;
                }
                ++sparse;
            } else {
                dense_slot = dense_slot ? occupied_.find_next_above(*dense_slot) : std::nullopt;
            }
        }
    }

    [[nodiscard]] const Statistics& statistics() const noexcept {
        return statistics_;
    }

    [[nodiscard]] std::size_t sparse_capacity() const noexcept {
        return sparse_pool_.size();
    }

    [[nodiscard]] std::size_t sparse_level_count() const noexcept {
        return sparse_entries_.size();
    }

private:
    // Sorted by price; `slot` indexes the pointer-stable `sparse_pool_`.
    struct SparseEntry {
        Price price{};
        std::uint32_t slot{kNilIndex};
    };
    using SparseEntries = std::vector<SparseEntry>;

    [[nodiscard]] SparseEntries::iterator sparse_lower_bound(Price price) noexcept {
        return std::lower_bound(sparse_entries_.begin(), sparse_entries_.end(), price,
                                [](const SparseEntry& entry, Price key) { return entry.price < key; });
    }

    [[nodiscard]] SparseEntries::const_iterator sparse_lower_bound(Price price) const noexcept {
        return std::lower_bound(sparse_entries_.begin(), sparse_entries_.end(), price,
                                [](const SparseEntry& entry, Price key) { return entry.price < key; });
    }

    [[nodiscard]] Level* sparse_emplace(Price price) noexcept {
        const auto position = sparse_lower_bound(price);
        if (position != sparse_entries_.end() && position->price == price) {
            return &sparse_pool_[position->slot];
        }
        if (sparse_free_.empty()) {
            return nullptr;
        }
        const auto slot = sparse_free_.back();
        sparse_free_.pop_back();
        sparse_pool_[slot] = Level{};
        // Capacity was reserved at construction, so this insert shifts but never reallocates.
        sparse_entries_.insert(position, SparseEntry{price, slot});
        return &sparse_pool_[slot];
    }

    void sparse_clear() noexcept {
        for (const auto& entry : sparse_entries_) {
            sparse_pool_[entry.slot] = Level{};
            sparse_free_.push_back(entry.slot);
        }
        sparse_entries_.clear();
    }

    [[nodiscard]] std::optional<std::uint32_t> slot_for(Price price) const noexcept {
        if (!initialized_) {
            return std::nullopt;
        }
        if (price >= center_price_) {
            const auto distance = static_cast<std::uint64_t>(price) - static_cast<std::uint64_t>(center_price_);
            const auto maximum_distance = static_cast<std::uint64_t>(kSlotCount - kCenterSlot - 1U);
            if (distance > maximum_distance) {
                return std::nullopt;
            }
            return kCenterSlot + static_cast<std::uint32_t>(distance);
        }

        const auto distance = static_cast<std::uint64_t>(center_price_) - static_cast<std::uint64_t>(price);
        if (distance > kCenterSlot) {
            return std::nullopt;
        }
        return kCenterSlot - static_cast<std::uint32_t>(distance);
    }

    [[nodiscard]] static std::optional<Price> price_for_slot(Price center, std::size_t slot) noexcept {
        if (slot >= kCenterSlot) {
            const auto distance = static_cast<Price>(slot - kCenterSlot);
            if (center > std::numeric_limits<Price>::max() - distance) {
                return std::nullopt;
            }
            return center + distance;
        }

        const auto distance = static_cast<Price>(kCenterSlot - slot);
        if (center < std::numeric_limits<Price>::min() + distance) {
            return std::nullopt;
        }
        return center - distance;
    }

    [[nodiscard]] static std::uint64_t distance_between(Price low, Price high) noexcept {
        return static_cast<std::uint64_t>(high) - static_cast<std::uint64_t>(low);
    }

    [[nodiscard]] std::optional<Price> sparse_best(bool highest) const noexcept {
        if (highest) {
            for (auto current = sparse_entries_.rbegin(); current != sparse_entries_.rend(); ++current) {
                if (sparse_pool_[current->slot].order_count != 0) {
                    return current->price;
                }
            }
        } else {
            for (const auto& entry : sparse_entries_) {
                if (sparse_pool_[entry.slot].order_count != 0) {
                    return entry.price;
                }
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<Price> calculate_best_price(bool highest) const noexcept {
        const auto dense_slot = highest ? occupied_.find_highest() : occupied_.find_lowest();
        const auto dense_price =
            dense_slot ? price_for_slot(center_price_, *dense_slot) : std::nullopt;
        const auto sparse_price = sparse_best(highest);
        if (!dense_price) {
            return sparse_price;
        }
        if (!sparse_price) {
            return dense_price;
        }
        return highest ? std::max(*dense_price, *sparse_price)
                       : std::min(*dense_price, *sparse_price);
    }

    void refresh_best_prices() noexcept {
        best_lowest_ = calculate_best_price(false);
        best_highest_ = calculate_best_price(true);
    }

    void store_dense_level(std::uint32_t slot, const Level& level) noexcept {
        MLAB_VERIFY(!present_.contains(slot));
        dense_levels_[slot] = level;
        static_cast<void>(present_.set(slot));
        if (level.order_count != 0) {
            static_cast<void>(occupied_.set(slot));
        }
    }

    [[nodiscard]] bool recenter(Price incoming_price) {
        Price lowest = incoming_price;
        Price highest = incoming_price;
        const auto first = present_.find_lowest();
        const auto last = present_.find_highest();
        if (first && last) {
            const auto dense_lowest = price_for_slot(center_price_, *first);
            const auto dense_highest = price_for_slot(center_price_, *last);
            MLAB_VERIFY(dense_lowest && dense_highest);
            lowest = std::min(lowest, *dense_lowest);
            highest = std::max(highest, *dense_highest);
        }
        if (!sparse_entries_.empty()) {
            lowest = std::min(lowest, sparse_entries_.front().price);
            highest = std::max(highest, sparse_entries_.back().price);
        }

        if (distance_between(lowest, highest) >= kSlotCount) {
            return false;
        }

        const auto old_center = center_price_;
        center_price_ = std::midpoint(highest, lowest);
        if (center_price_ != old_center) {
            // Visit the vacating slots first so shifted levels never overwrite an unvisited one.
            const bool shift_left = center_price_ > old_center;
            auto source = shift_left ? first : last;
            while (source) {
                const auto price = price_for_slot(old_center, *source);
                MLAB_VERIFY(price);
                const auto destination = slot_for(*price);
                MLAB_VERIFY(destination);

                const auto level = std::exchange(dense_levels_[*source], Level{});
                static_cast<void>(present_.clear(*source));
                static_cast<void>(occupied_.clear(*source));
                store_dense_level(*destination, level);
                source = shift_left ? present_.find_next_above(*source)
                                    : present_.find_next_below(*source);
            }
        }

        for (const auto& entry : sparse_entries_) {
            const auto slot = slot_for(entry.price);
            MLAB_VERIFY(slot);
            store_dense_level(*slot, sparse_pool_[entry.slot]);
        }
        sparse_clear();
        ++statistics_.recenter_count;
        return true;
    }

    std::vector<Level> dense_levels_;
    LevelBitmap present_;
    LevelBitmap occupied_;
    std::vector<Level> sparse_pool_;
    SparseEntries sparse_entries_;
    std::vector<std::uint32_t> sparse_free_;
    Statistics statistics_{};
    Price center_price_{0};
    std::optional<Price> best_lowest_;
    std::optional<Price> best_highest_;
    bool initialized_{false};
};

}  // namespace mlab