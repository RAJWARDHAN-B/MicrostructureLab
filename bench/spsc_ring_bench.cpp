#include "mlab/concurrency/spsc_ring.hpp"

#include <benchmark/benchmark.h>

#include <pthread.h>
#include <sched.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <thread>

namespace {

class Affinity {
public:
    Affinity() {
        if (pthread_getaffinity_np(pthread_self(), sizeof(original_), &original_) != 0) {
            error_ = "could not read CPU affinity";
            return;
        }
        for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
            if (CPU_ISSET(static_cast<std::size_t>(cpu), &original_) != 0) {
                if (first_ == -1) {
                    first_ = cpu;
                } else {
                    second_ = cpu;
                    break;
                }
            }
        }
        if (second_ == -1) {
            error_ = "benchmark requires at least two allowed logical CPUs";
        } else if (pin(first_) != 0) {
            error_ = "could not pin benchmark thread";
        } else {
            pinned_ = true;
        }
    }

    ~Affinity() {
        if (pinned_ && pthread_setaffinity_np(pthread_self(), sizeof(original_), &original_) != 0) {
            std::fputs("failed to restore benchmark thread affinity\n", stderr);
        }
    }

    [[nodiscard]] const char* error() const noexcept { return error_; }
    [[nodiscard]] int worker_cpu() const noexcept { return second_; }

    [[nodiscard]] static int pin(int cpu) noexcept {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(static_cast<std::size_t>(cpu), &set);
        return pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
    }

private:
    cpu_set_t original_{};
    int first_{-1};
    int second_{-1};
    const char* error_{};
    bool pinned_{};
};

constexpr std::size_t kBatchSize = 256;
constexpr auto kTimedBatch = static_cast<benchmark::IterationCount>(kBatchSize);

void BM_RingThroughput(benchmark::State& state) {
    Affinity affinity;
    if (affinity.error() != nullptr) {
        state.SkipWithError(affinity.error());
        return;
    }
    mlab::SpscRing<std::uint64_t, 4096> ring;
    std::atomic<int> ready{0};
    std::atomic<bool> done{false};
    std::uint64_t received = 0;
    bool valid = true;
    std::thread consumer([&] {
        if (Affinity::pin(affinity.worker_cpu()) != 0) {
            ready.store(-1, std::memory_order_release);
            return;
        }
        ready.store(1, std::memory_order_release);
        std::array<std::uint64_t, kBatchSize> batch{};
        for (;;) {
            if (!ring.try_pop_batch(batch)) {
                if (done.load(std::memory_order_acquire)) {
                    // Retry after observing completion so the final publication is visible.
                    if (!ring.try_pop_batch(batch)) {
                        break;
                    }
                } else {
                    mlab::cpu_relax();
                    continue;
                }
            }
            for (const auto value : batch) {
                valid = valid && value == received;
                ++received;
            }
        }
    });
    while (ready.load(std::memory_order_acquire) == 0) {
        mlab::cpu_relax();
    }
    if (ready.load(std::memory_order_relaxed) < 0) {
        consumer.join();
        state.SkipWithError("could not pin consumer thread");
        return;
    }

    std::array<std::uint64_t, kBatchSize> batch{};
    std::uint64_t sent = 0;
    while (state.KeepRunningBatch(kTimedBatch)) {
        for (auto& value : batch) {
            value = sent++;
        }
        while (!ring.try_push_batch(batch)) {
            mlab::cpu_relax();
        }
    }
    done.store(true, std::memory_order_release);
    consumer.join();
    if (!valid || received != sent) {
        state.SkipWithError("throughput benchmark lost or reordered items");
        return;
    }
    state.SetItemsProcessed(state.iterations());
}

void BM_RingRoundTrip(benchmark::State& state) {
    Affinity affinity;
    if (affinity.error() != nullptr) {
        state.SkipWithError(affinity.error());
        return;
    }
    mlab::SpscRing<std::uint64_t, 64> outbound;
    mlab::SpscRing<std::uint64_t, 64> inbound;
    std::atomic<int> ready{0};
    std::atomic<bool> done{false};
    std::thread responder([&] {
        if (Affinity::pin(affinity.worker_cpu()) != 0) {
            ready.store(-1, std::memory_order_release);
            return;
        }
        ready.store(1, std::memory_order_release);
        while (!done.load(std::memory_order_acquire)) {
            std::uint64_t value{};
            if (outbound.try_pop(value)) {
                while (!inbound.try_push(value)) {
                    mlab::cpu_relax();
                }
            } else {
                mlab::cpu_relax();
            }
        }
    });
    while (ready.load(std::memory_order_acquire) == 0) {
        mlab::cpu_relax();
    }
    if (ready.load(std::memory_order_relaxed) < 0) {
        responder.join();
        state.SkipWithError("could not pin responder thread");
        return;
    }

    std::uint64_t sent = 0;
    bool valid = true;
    for (auto iteration : state) {
        static_cast<void>(iteration);
        while (!outbound.try_push(sent)) {
            mlab::cpu_relax();
        }
        std::uint64_t reply{};
        while (!inbound.try_pop(reply)) {
            mlab::cpu_relax();
        }
        if (reply != sent) {
            valid = false;
            break;
        }
        ++sent;
    }
    done.store(true, std::memory_order_release);
    responder.join();
    if (!valid) {
        state.SkipWithError("round-trip benchmark received an incorrect reply");
        return;
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_RingThroughput)->UseRealTime();
BENCHMARK(BM_RingRoundTrip)->UseRealTime();

}  // namespace
