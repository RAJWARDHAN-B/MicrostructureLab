#ifdef NDEBUG
#undef NDEBUG
#endif

#include "mlab/concurrency/spsc_ring.hpp"

#include <array>
#include <cassert>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string_view>
#include <system_error>
#include <thread>

namespace {

void test_single_slot() {
    mlab::SpscRing<int, 1> ring;
    int value = -1;
    assert(!ring.try_pop(value) && value == -1);
    assert(ring.try_push(10));
    assert(!ring.try_push(20));
    assert(ring.try_pop(value) && value == 10);
    assert(ring.try_push(20));
    assert(ring.try_pop(value) && value == 20);
    assert(!ring.try_pop(value));
}

void test_batches_wrap_without_partial_transfer() {
    mlab::SpscRing<int, 4> ring;
    const std::array first{1, 2, 3};
    const std::array second{4, 5, 6};
    const std::array oversized{7, 8, 9, 10, 11};
    std::array<int, 5> oversized_out{};
    std::array<int, 4> out{};
    assert(ring.try_push_batch({}));
    assert(ring.try_pop_batch({}));
    assert(!ring.try_push_batch(oversized));
    assert(ring.try_push_batch(first));
    assert(!ring.try_push_batch(second));
    assert(!ring.try_pop_batch(oversized_out));
    assert(!ring.try_pop_batch(out));
    assert((out == std::array{0, 0, 0, 0}));
    int value{};
    assert(ring.try_pop(value) && value == 1);
    assert(ring.try_pop(value) && value == 2);
    assert(ring.try_push_batch(second));
    assert(ring.try_pop_batch(out));
    assert((out == std::array{3, 4, 5, 6}));
    assert(!ring.try_pop(value));
}

void test_concurrent_fifo(std::uint64_t count) {
    struct Payload {
        std::uint64_t sequence{};
        std::uint64_t check{};
    };
    mlab::SpscRing<Payload, 64> ring;
    std::thread producer([&ring, count] {
        std::array<Payload, 16> batch{};
        for (std::uint64_t sent = 0; sent < count; sent += batch.size()) {
            for (std::size_t index = 0; index < batch.size(); ++index) {
                const std::uint64_t sequence = sent + index;
                batch[index] = {sequence, ~sequence};
            }
            while (!ring.try_push_batch(batch)) {
                mlab::cpu_relax();
            }
        }
    });

    std::array<Payload, 8> batch{};
    for (std::uint64_t received = 0; received < count; received += batch.size()) {
        while (!ring.try_pop_batch(batch)) {
            mlab::cpu_relax();
        }
        for (std::size_t index = 0; index < batch.size(); ++index) {
            const std::uint64_t expected = received + index;
            assert(batch[index].sequence == expected && batch[index].check == ~expected);
        }
    }
    producer.join();
    Payload extra{};
    assert(!ring.try_pop(extra));
}

}  // namespace

int main(int argc, char** argv) {
    std::uint64_t count = 1U << 20;
    if (argc != 1) {
        if (argc != 3 || std::string_view{argv[1]} != "--items") {
            std::cerr << "usage: spsc_ring_test [--items <positive multiple of 16>]\n";
            return 2;
        }
        const std::string_view value{argv[2]};
        const auto result = std::from_chars(value.data(), value.data() + value.size(), count);
        if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
            count == 0 || count % 16 != 0) {
            std::cerr << "items must be a positive multiple of 16\n";
            return 2;
        }
    }
    test_single_slot();
    test_batches_wrap_without_partial_transfer();
    test_concurrent_fifo(count);
    std::cout << "SPSC sequence check passed: " << count << " items\n";
}
