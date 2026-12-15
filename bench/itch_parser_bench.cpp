#include "mlab/feed/itch/parser.hpp"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

namespace {

using namespace mlab::itch;

struct DecodeSink {
    void on_system_event(const SystemEvent&) {}
    void on_stock_directory(const StockDirectory&) {}
    void on_stock_trading_action(const StockTradingAction&) {}
    void on_add_order(const AddOrder& message) { benchmark::DoNotOptimize(&message); }
    void on_add_order_with_mpid(const AddOrderWithMpid&) {}
    void on_order_executed(const OrderExecuted& message) { benchmark::DoNotOptimize(&message); }
    void on_order_executed_with_price(const OrderExecutedWithPrice&) {}
    void on_order_cancel(const OrderCancel&) {}
    void on_order_delete(const OrderDelete&) {}
    void on_order_replace(const OrderReplace&) {}
    void on_trade(const Trade&) {}
    void on_cross_trade(const CrossTrade&) {}
    void on_broken_trade(const BrokenTrade&) {}
};

constexpr unsigned char kOrderLifecycle[]{
    0, 36, 'A', 0, 1, 0, 0, 0, 0, 0, 0, 0, 1,
    0, 0, 0, 0, 0, 0, 0, 1, 'B', 0, 0, 0, 1,
    'T', 'E', 'S', 'T', ' ', ' ', ' ', ' ', 0, 0, 0, 100,
    0, 31, 'E', 0, 1, 0, 0, 0, 0, 0, 0, 0, 2,
    0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1,
};

void BM_ItchParse(benchmark::State& state) {
    constexpr std::size_t pairs = 1024;
    constexpr auto messages = static_cast<benchmark::IterationCount>(pairs * 2U);
    std::array<unsigned char, pairs * sizeof(kOrderLifecycle)> input{};
    for (std::size_t pair = 0; pair < pairs; ++pair) {
        std::copy_n(kOrderLifecycle, sizeof(kOrderLifecycle),
                    input.data() + pair * sizeof(kOrderLifecycle));
    }

    DecodeSink sink;
    while (state.KeepRunningBatch(messages)) {
        const auto result = Parser{}.parse(std::as_bytes(std::span{input}), sink);
        if (!result.succeeded() || result.message_count != static_cast<std::size_t>(messages) ||
            result.unknown_message_count != 0) {
            state.SkipWithError("ITCH benchmark fixture failed to decode");
            return;
        }
    }
    state.SetItemsProcessed(state.iterations());
    state.SetBytesProcessed(state.iterations() / messages *
                            static_cast<benchmark::IterationCount>(input.size()));
}

BENCHMARK(BM_ItchParse);

}  // namespace
