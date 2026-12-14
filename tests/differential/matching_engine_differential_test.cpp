#include "mlab/book/order_book.hpp"
#include "mlab/matching/matching_engine.hpp"

#include <array>
#include <cassert>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <string_view>

namespace {

constexpr std::size_t kBookCapacity = 512;
constexpr std::size_t kReportCapacity = kBookCapacity + 2U;

struct Options {
    std::uint64_t seed{12648430};
    std::uint64_t operations{50000};
    std::uint64_t dump_interval{1000};
};

struct Random {
    explicit Random(std::uint64_t seed) : state(seed == 0 ? 1 : seed) {}

    [[nodiscard]] std::uint64_t next() noexcept {
        state ^= state << 13U;
        state ^= state >> 7U;
        state ^= state << 17U;
        return state;
    }

    std::uint64_t state;
};

bool parse_value(std::string_view text, std::uint64_t& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size();
}

bool parse_options(int argc, char** argv, Options& options) {
    for (int index = 1; index < argc; ++index) {
        if (index + 1 >= argc) {
            return false;
        }
        const std::string_view option{argv[index]};
        std::uint64_t value = 0;
        if (!parse_value(argv[++index], value)) {
            return false;
        }
        if (option == "--seed") {
            options.seed = value;
        } else if (option == "--operations") {
            options.operations = value;
        } else if (option == "--dump-interval") {
            options.dump_interval = value;
        } else {
            return false;
        }
    }
    return options.operations != 0 && options.dump_interval != 0;
}

template <typename Book>
Book make_book() {
    return Book{kBookCapacity};
}

[[nodiscard]] bool is_crossed(const auto& book) {
    const auto bid = book.best_bid();
    const auto ask = book.best_ask();
    return bid && ask && bid->price >= ask->price;
}

[[nodiscard]] mlab::OrderRequest make_request(std::uint64_t id, std::uint64_t random_value) {
    const auto side = (random_value & 1U) == 0 ? mlab::Side::Buy : mlab::Side::Sell;
    const auto price = static_cast<mlab::Price>(95U + ((random_value >> 2U) % 11U));
    const auto qty = static_cast<mlab::Qty>(1U + ((random_value >> 7U) % 20U));
    const auto mode = (random_value >> 13U) % 12U;
    mlab::OrderRequest request{.id = id, .side = side, .price = price, .qty = qty};
    if (mode == 0) {
        request.kind = mlab::OrderKind::Market;
        request.time_in_force = mlab::TimeInForce::Ioc;
    } else if (mode == 1) {
        request.kind = mlab::OrderKind::Market;
        request.time_in_force = mlab::TimeInForce::Fok;
    } else if (mode == 2) {
        request.time_in_force = mlab::TimeInForce::Ioc;
    } else if (mode == 3) {
        request.time_in_force = mlab::TimeInForce::Fok;
    } else if (mode == 4) {
        request.time_in_force = mlab::TimeInForce::Day;
    }
    if ((mode == 5 || mode == 6) &&
        request.time_in_force == mlab::TimeInForce::Gtc) {
        request.post_only = true;
    }
    return request;
}

[[nodiscard]] std::uint64_t sum_reports(std::span<const mlab::ExecutionReport> reports,
                                        mlab::ExecutionReportType type,
                                        mlab::OrderId id) {
    std::uint64_t total = 0;
    for (const auto& report : reports) {
        const auto report_id =
            type == mlab::ExecutionReportType::Fill ? report.taker_id : report.order_id;
        if (report.type == type && report_id == id) {
            total += report.qty;
        }
    }
    return total;
}

template <typename Reference, typename Fast>
int run(const Options& options) {
    auto reference = make_book<Reference>();
    auto fast = make_book<Fast>();
    mlab::MatchingEngine reference_engine{reference};
    mlab::MatchingEngine fast_engine{fast};
    std::array<mlab::ExecutionReport, kReportCapacity> reference_reports{};
    std::array<mlab::ExecutionReport, kReportCapacity> fast_reports{};
    Random random{options.seed};
    std::uint64_t next_id = 1;

    for (std::uint64_t operation = 0; operation < options.operations; ++operation) {
        const auto value = random.next();
        const auto choice = value % 10U;
        mlab::ProcessResult reference_result{};
        mlab::ProcessResult fast_result{};
        mlab::OrderRequest submitted{};
        bool is_submit = false;
        if (choice < 6U) {
            submitted = make_request(next_id++, value);
            is_submit = true;
            reference_result = reference_engine.submit(submitted, reference_reports);
            fast_result = fast_engine.submit(submitted, fast_reports);
        } else if (choice < 8U) {
            const auto id = 1U + ((value >> 19U) % next_id);
            reference_result = reference_engine.cancel(id, reference_reports);
            fast_result = fast_engine.cancel(id, fast_reports);
        } else {
            const auto id = 1U + ((value >> 19U) % next_id);
            const auto price = static_cast<mlab::Price>(95U + ((value >> 31U) % 11U));
            const auto qty = static_cast<mlab::Qty>(1U + ((value >> 39U) % 20U));
            reference_result = reference_engine.modify(id, price, qty, reference_reports);
            fast_result = fast_engine.modify(id, price, qty, fast_reports);
        }

        if (reference_result.status != fast_result.status ||
            reference_result.report_count != fast_result.report_count ||
            reference_result.report_count > kReportCapacity) {
            std::cerr << "result mismatch at operation " << operation << '\n';
            return 1;
        }
        for (std::size_t index = 0; index < fast_result.report_count; ++index) {
            if (reference_reports[index] != fast_reports[index]) {
                std::cerr << "execution report mismatch at operation " << operation << '\n';
                return 1;
            }
        }
        if (is_crossed(reference) || is_crossed(fast)) {
            std::cerr << "crossed book at operation " << operation << '\n';
            return 1;
        }
        if (is_submit) {
            const auto reports = std::span<const mlab::ExecutionReport>{
                fast_reports.data(), fast_result.report_count};
            const auto filled = sum_reports(reports, mlab::ExecutionReportType::Fill,
                                            submitted.id);
            const auto cancelled = sum_reports(reports, mlab::ExecutionReportType::Cancelled,
                                               submitted.id);
            const auto rejected = reports.empty() ||
                                          reports.front().type != mlab::ExecutionReportType::Reject
                                      ? std::uint64_t{0}
                                      : submitted.qty;
            const auto resting_order = fast.find_order(submitted.id);
            const auto resting = resting_order ? resting_order->qty : 0U;
            if (static_cast<std::uint64_t>(submitted.qty) !=
                filled + cancelled + rejected + resting) {
                std::cerr << "submission quantity not conserved at operation " << operation
                          << '\n';
                return 1;
            }
            for (const auto& report : reports) {
                if (report.type == mlab::ExecutionReportType::Fill &&
                    submitted.kind == mlab::OrderKind::Limit &&
                    ((submitted.side == mlab::Side::Buy && report.price > submitted.price) ||
                     (submitted.side == mlab::Side::Sell && report.price < submitted.price))) {
                    std::cerr << "fill exceeded taker limit at operation " << operation << '\n';
                    return 1;
                }
            }
        }
        if ((operation + 1U) % options.dump_interval == 0 &&
            reference.dump() != fast.dump()) {
            std::cerr << "book dump mismatch at operation " << operation << '\n';
            return 1;
        }
    }

    if (reference.dump() != fast.dump()) {
        std::cerr << "final book dump mismatch\n";
        return 1;
    }
    std::cout << "matching differential passed: seed=" << options.seed
              << " operations=" << options.operations << '\n';
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    Options options{};
    if (!parse_options(argc, argv, options)) {
        std::cerr << "usage: matching_engine_differential_test [--seed N] "
                     "[--operations N] [--dump-interval N]\n";
        return 2;
    }
    const auto open_addressing =
        run<mlab::ReferenceBook, mlab::OrderBook<mlab::OpenAddressingIndex>>(options);
    if (open_addressing != 0) {
        return open_addressing;
    }
    return run<mlab::ReferenceBook, mlab::OrderBook<mlab::PagedDirectIndex>>(options);
}
