#include "mlab/book/order_book.hpp"
#include "mlab/matching/matching_engine.hpp"

#include <benchmark/benchmark.h>

#include <array>
#include <cstddef>

namespace {

constexpr std::size_t kBatchSize = 1024;
constexpr auto kTimedRequests = static_cast<benchmark::IterationCount>(kBatchSize);
constexpr mlab::OrderId kMakerIdBase = 1U;
constexpr mlab::OrderId kTakerId = mlab::OrderId{1} << 48U;

using Book = mlab::OrderBook<mlab::OpenAddressingIndex>;
using Engine = mlab::MatchingEngine<Book>;

[[nodiscard]] bool add_orders(Book& book, mlab::OrderId first_id, mlab::Side side,
                              mlab::Price price, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        if (book.add(first_id + static_cast<mlab::OrderId>(index), side, price, 1) !=
            mlab::BookError::None) {
            return false;
        }
    }
    return true;
}

void BM_PassiveAdd(benchmark::State& state) {
    Book book{kBatchSize};
    Engine engine{book};
    std::array<mlab::ExecutionReport, 1> reports{};
    while (state.KeepRunningBatch(kTimedRequests)) {
        for (std::size_t index = 0; index < kBatchSize; ++index) {
            const auto id = kTakerId + static_cast<mlab::OrderId>(index);
            const auto result =
                engine.submit({.id = id, .side = mlab::Side::Buy, .price = 99, .qty = 1},
                              reports);
            if (result.status != mlab::ProcessStatus::Completed || result.report_count != 1 ||
                reports[0].type != mlab::ExecutionReportType::Ack) {
                state.SkipWithError("Passive add failed");
                return;
            }
            benchmark::DoNotOptimize(reports);
        }
        state.PauseTiming();
        for (std::size_t index = 0; index < kBatchSize; ++index) {
            const auto id = kTakerId + static_cast<mlab::OrderId>(index);
            if (book.remove(id) != mlab::BookError::None) {
                state.ResumeTiming();
                state.SkipWithError("Passive add cleanup failed");
                return;
            }
        }
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations());
}

template <std::size_t MakerCount>
void BM_AggressiveOrder(benchmark::State& state) {
    constexpr auto maker_orders = kBatchSize * MakerCount;
    Book book{maker_orders};
    Engine engine{book};
    std::array<mlab::ExecutionReport, MakerCount + 1U> reports{};
    if (!add_orders(book, kMakerIdBase, mlab::Side::Sell, 101, maker_orders)) {
        state.SkipWithError("Could not prepare maker orders");
        return;
    }
    while (state.KeepRunningBatch(kTimedRequests)) {
        for (std::size_t index = 0; index < kBatchSize; ++index) {
            const auto result = engine.submit({.id = kTakerId,
                                               .side = mlab::Side::Buy,
                                               .price = 101,
                                               .qty = static_cast<mlab::Qty>(MakerCount),
                                               .time_in_force = mlab::TimeInForce::Ioc},
                                              reports);
            if (result.status != mlab::ProcessStatus::Completed ||
                result.report_count != reports.size() ||
                reports.back().type != mlab::ExecutionReportType::Fill) {
                state.SkipWithError("Aggressive order failed");
                return;
            }
            benchmark::DoNotOptimize(reports);
        }
        state.PauseTiming();
        if (!add_orders(book, kMakerIdBase, mlab::Side::Sell, 101, maker_orders)) {
            state.ResumeTiming();
            state.SkipWithError("Could not replenish maker orders");
            return;
        }
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations());
}

void BM_CancelHeavy(benchmark::State& state) {
    Book book{kBatchSize};
    Engine engine{book};
    std::array<mlab::ExecutionReport, 1> reports{};
    if (!add_orders(book, kMakerIdBase, mlab::Side::Buy, 99, kBatchSize)) {
        state.SkipWithError("Could not prepare cancel-heavy book");
        return;
    }
    while (state.KeepRunningBatch(kTimedRequests)) {
        for (std::size_t index = 0; index < kBatchSize; ++index) {
            const auto id = kMakerIdBase + static_cast<mlab::OrderId>(index);
            const auto result = engine.cancel(id, reports);
            if (result.status != mlab::ProcessStatus::Completed || result.report_count != 1 ||
                reports[0].type != mlab::ExecutionReportType::Cancelled) {
                state.SkipWithError("Cancel-heavy operation failed");
                return;
            }
            benchmark::DoNotOptimize(reports);
        }
        state.PauseTiming();
        if (!add_orders(book, kMakerIdBase, mlab::Side::Buy, 99, kBatchSize)) {
            state.ResumeTiming();
            state.SkipWithError("Could not replenish cancel-heavy order");
            return;
        }
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations());
}

BENCHMARK(BM_PassiveAdd);
BENCHMARK_TEMPLATE(BM_AggressiveOrder, 1);
BENCHMARK_TEMPLATE(BM_AggressiveOrder, 5);
BENCHMARK_TEMPLATE(BM_AggressiveOrder, 20);
BENCHMARK(BM_CancelHeavy);

}  // namespace
