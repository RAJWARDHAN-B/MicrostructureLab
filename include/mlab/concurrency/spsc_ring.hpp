#pragma once

#include "mlab/core/platform.hpp"

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <span>
#include <type_traits>

namespace mlab {

// One producer and one consumer; all N slots are usable.
template <typename T, std::size_t N>
class SpscRing {
    static_assert(std::has_single_bit(N), "SPSC ring capacity must be a power of two");
    static_assert(std::atomic<std::size_t>::is_always_lock_free);
    static_assert(std::is_trivially_copyable_v<T> && std::is_default_constructible_v<T> &&
                  std::is_nothrow_copy_assignable_v<T>);

public:
    [[nodiscard]] bool try_push(const T& value) noexcept { return try_push_batch({&value, 1}); }
    [[nodiscard]] bool try_pop(T& value) noexcept { return try_pop_batch({&value, 1}); }

    // Batches are all-or-nothing. Empty batches succeed without publishing an index.
    [[nodiscard]] bool try_push_batch(std::span<const T> values) noexcept {
        const auto count = values.size();
        if (count > N) {
            return false;
        }
        if (count == 0) {
            return true;
        }
        const auto tail = producer_.tail.load(std::memory_order_relaxed);
        if (tail - producer_.cached_head > N - count) {
            producer_.cached_head = consumer_.head.load(std::memory_order_acquire);
            if (tail - producer_.cached_head > N - count) {
                return false;
            }
        }
        for (std::size_t index = 0; index < count; ++index) {
            buffer_[(tail + index) & (N - 1)] = values[index];
        }
        producer_.tail.store(tail + count, std::memory_order_release);
        return true;
    }

    [[nodiscard]] bool try_pop_batch(std::span<T> values) noexcept {
        const auto count = values.size();
        if (count > N) {
            return false;
        }
        if (count == 0) {
            return true;
        }
        const auto head = consumer_.head.load(std::memory_order_relaxed);
        if (consumer_.cached_tail - head < count) {
            consumer_.cached_tail = producer_.tail.load(std::memory_order_acquire);
            if (consumer_.cached_tail - head < count) {
                return false;
            }
        }
        for (std::size_t index = 0; index < count; ++index) {
            values[index] = buffer_[(head + index) & (N - 1)];
        }
        consumer_.head.store(head + count, std::memory_order_release);
        return true;
    }

private:
    // Unsigned distance remains valid across counter wrap; only slot access masks the index.
    struct alignas(kContendedAlignment) Producer {
        std::atomic<std::size_t> tail{0};
        std::size_t cached_head{};
    } producer_;

    struct alignas(kContendedAlignment) Consumer {
        std::atomic<std::size_t> head{0};
        std::size_t cached_tail{};
    } consumer_;

    alignas(kContendedAlignment) std::array<T, N> buffer_{};
};

}  // namespace mlab
