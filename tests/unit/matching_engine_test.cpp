#ifdef NDEBUG
#undef NDEBUG
#endif

#include "mlab/book/order_book.hpp"
#include "mlab/matching/matching_engine.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace {

using mlab::ExecutionReport;
using mlab::ExecutionReportType;
using mlab::OrderKind;
using mlab::OrderRequest;
using mlab::RejectReason;
using mlab::Side;
using mlab::TimeInForce;

template <typename Book>
Book make_book() {
    return Book{32};
}

template <typename Book>
void test_walks_levels_and_preserves_fifo() {
    auto book = make_book<Book>();
    mlab::MatchingEngine engine{book};
    std::array<ExecutionReport, 16> reports{};

    assert(book.add(10, Side::Sell, 101, 2) == mlab::BookError::None);
    assert(book.add(11, Side::Sell, 101, 3) == mlab::BookError::None);
    assert(book.add(12, Side::Sell, 102, 4) == mlab::BookError::None);
    const auto result = engine.submit(
        OrderRequest{.id = 20, .side = Side::Buy, .price = 102, .qty = 7},
        reports);
    assert(result.status == mlab::ProcessStatus::Completed);
    assert(result.report_count == 4);
    assert(reports[0].type == ExecutionReportType::Ack);
    assert(reports[1] == (ExecutionReport{.sequence = 2,
                                           .type = ExecutionReportType::Fill,
                                           .maker_id = 10,
                                           .taker_id = 20,
                                           .price = 101,
                                           .qty = 2}));
    assert(reports[2] == (ExecutionReport{.sequence = 3,
                                           .type = ExecutionReportType::Fill,
                                           .maker_id = 11,
                                           .taker_id = 20,
                                           .price = 101,
                                           .qty = 3}));
    assert(reports[3] == (ExecutionReport{.sequence = 4,
                                           .type = ExecutionReportType::Fill,
                                           .maker_id = 12,
                                           .taker_id = 20,
                                           .price = 102,
                                           .qty = 2}));
    assert((book.best_order(Side::Sell) ==
            std::optional<mlab::BookOrder>{{12, Side::Sell, 102, 2}}));
    assert(!book.best_bid());
    assert(book.best_ask()->price == 102);
}

template <typename Book>
void test_partial_fill_rests_limit_remainder_at_maker_price() {
    auto book = make_book<Book>();
    mlab::MatchingEngine engine{book};
    std::array<ExecutionReport, 8> reports{};
    assert(book.add(1, Side::Sell, 101, 2) == mlab::BookError::None);

    const auto result = engine.submit(
        OrderRequest{.id = 2, .side = Side::Buy, .price = 101, .qty = 5},
        reports);
    assert(result.status == mlab::ProcessStatus::Completed);
    assert(result.report_count == 2);
    assert(reports[1].type == ExecutionReportType::Fill);
    assert(reports[1].price == 101);
    assert(reports[1].qty == 2);
    assert((book.find_order(2) == std::optional<mlab::BookOrder>{{2, Side::Buy, 101, 3}}));
    assert(!book.best_ask());
    assert((book.best_bid() == std::optional<mlab::BookLevel>{{101, 3, 1}}));
}

template <typename Book>
void test_fok_post_only_ioc_and_atomic_output_capacity() {
    auto book = make_book<Book>();
    mlab::MatchingEngine engine{book};
    std::array<ExecutionReport, 8> reports{};
    assert(book.add(1, Side::Sell, 101, 3) == mlab::BookError::None);
    const auto original = book.dump();

    auto result = engine.submit(
        OrderRequest{.id = 2,
                     .side = Side::Buy,
                     .price = 101,
                     .qty = 4,
                     .kind = OrderKind::Limit,
                     .time_in_force = TimeInForce::Fok},
        reports);
    assert(result.report_count == 1);
    assert(reports[0].type == ExecutionReportType::Reject);
    assert(reports[0].reason == RejectReason::FillOrKillUnfilled);
    assert(book.dump() == original);

    result = engine.submit(
        OrderRequest{.id = 3, .side = Side::Buy, .price = 101, .qty = 1, .post_only = true},
        reports);
    assert(result.report_count == 1);
    assert(reports[0].reason == RejectReason::WouldTake);
    assert(book.dump() == original);

    const auto sequence_before_small_buffer = engine.next_sequence();
    result = engine.submit(
        OrderRequest{.id = 4,
                     .side = Side::Buy,
                     .price = 101,
                     .qty = 4,
                     .time_in_force = TimeInForce::Ioc},
        std::span<ExecutionReport>{reports.data(), 2});
    assert(result.status == mlab::ProcessStatus::OutputBufferTooSmall);
    assert(result.report_count == 0);
    assert(engine.next_sequence() == sequence_before_small_buffer);
    assert(book.dump() == original);

    result = engine.submit(
        OrderRequest{.id = 4,
                     .side = Side::Buy,
                     .price = 101,
                     .qty = 4,
                     .time_in_force = TimeInForce::Ioc},
        reports);
    assert(result.report_count == 3);
    assert(reports[0].type == ExecutionReportType::Ack);
    assert(reports[1].type == ExecutionReportType::Fill);
    assert(reports[1].price == 101);
    assert(reports[1].qty == 3);
    assert(reports[2].type == ExecutionReportType::Cancelled);
    assert(reports[2].qty == 1);
    assert(!book.find_order(4));
}

template <typename Book>
void test_market_fok_and_cancel_reports() {
    auto book = make_book<Book>();
    mlab::MatchingEngine engine{book};
    std::array<ExecutionReport, 8> reports{};
    assert(book.add(1, Side::Sell, 101, 2) == mlab::BookError::None);
    assert(book.add(2, Side::Sell, 102, 3) == mlab::BookError::None);

    auto result = engine.submit(
        OrderRequest{.id = 3,
                     .side = Side::Buy,
                     .qty = 5,
                     .kind = OrderKind::Market,
                     .time_in_force = TimeInForce::Fok},
        reports);
    assert(result.status == mlab::ProcessStatus::Completed);
    assert(result.report_count == 3);
    assert(reports[1].type == ExecutionReportType::Fill && reports[1].price == 101);
    assert(reports[2].type == ExecutionReportType::Fill && reports[2].price == 102);
    assert(!book.best_ask());

    result = engine.submit(OrderRequest{.id = 4, .side = Side::Buy, .price = 99, .qty = 6},
                           reports);
    assert(result.report_count == 1 && reports[0].type == ExecutionReportType::Ack);
    const auto expected_sequence = engine.next_sequence();
    result = engine.cancel(4, reports);
    assert(result.report_count == 1);
    assert(reports[0].type == ExecutionReportType::Cancelled);
    assert(reports[0].sequence == expected_sequence);
    assert(reports[0].qty == 6);
    assert(engine.next_sequence() == expected_sequence + 1U);
}

template <typename Book>
void test_modify_priority_and_cross_rejection() {
    auto book = make_book<Book>();
    mlab::MatchingEngine engine{book};
    std::array<ExecutionReport, 8> reports{};
    assert(book.add(1, Side::Sell, 101, 10) == mlab::BookError::None);
    assert(book.add(2, Side::Sell, 101, 5) == mlab::BookError::None);
    assert(book.add(3, Side::Buy, 100, 2) == mlab::BookError::None);

    auto result = engine.modify(1, 101, 7, reports);
    assert(result.report_count == 1 && reports[0].type == ExecutionReportType::Modified);
    assert(book.queue_position(2) == 7);
    result = engine.modify(1, 101, 8, reports);
    assert(result.report_count == 1);
    assert(book.queue_position(2) == 0);
    assert(book.queue_position(1) == 5);

    const auto before_crossing_modify = book.dump();
    result = engine.modify(2, 100, 5, reports);
    assert(result.report_count == 2);
    assert(reports[0].type == ExecutionReportType::Modified);
    assert(reports[1].type == ExecutionReportType::Fill);
    assert(reports[1].maker_id == 3);
    assert(reports[1].taker_id == 2);
    assert(reports[1].price == 100);
    assert(reports[1].qty == 2);
    assert(book.dump() != before_crossing_modify);
    assert((book.find_order(2) == std::optional<mlab::BookOrder>{{2, Side::Sell, 100, 3}}));

    result = engine.modify(1, 102, 8, reports);
    assert(result.report_count == 1 && reports[0].type == ExecutionReportType::Modified);
    assert(book.best_ask()->price == 100);
}

void test_reference_and_fast_book_behave_identically() {
    mlab::ReferenceBook reference;
    mlab::OrderBook<mlab::OpenAddressingIndex> fast{32};
    mlab::ReferenceMatchingEngine reference_engine{reference};
    mlab::MatchingEngine fast_engine{fast};
    std::array<ExecutionReport, 32> reference_reports{};
    std::array<ExecutionReport, 32> fast_reports{};
    const std::array requests{
        OrderRequest{.id = 1, .side = Side::Sell, .price = 100, .qty = 5},
        OrderRequest{.id = 2, .side = Side::Sell, .price = 101, .qty = 4},
        OrderRequest{.id = 3, .side = Side::Buy, .price = 101, .qty = 7},
        OrderRequest{.id = 4,
                     .side = Side::Buy,
                     .price = 100,
                     .qty = 3,
                     .time_in_force = TimeInForce::Ioc},
    };
    for (const auto& request : requests) {
        const auto expected = reference_engine.submit(request, reference_reports);
        const auto actual = fast_engine.submit(request, fast_reports);
        assert(actual.status == expected.status);
        assert(actual.report_count == expected.report_count);
        for (std::size_t index = 0; index < actual.report_count; ++index) {
            assert(fast_reports[index] == reference_reports[index]);
        }
        assert(fast.dump() == reference.dump());
        assert(fast.best_bid() == reference.best_bid());
        assert(fast.best_ask() == reference.best_ask());
    }
}

}  // namespace

int main() {
    test_walks_levels_and_preserves_fifo<mlab::ReferenceBook>();
    test_walks_levels_and_preserves_fifo<mlab::OrderBook<mlab::OpenAddressingIndex>>();
    test_partial_fill_rests_limit_remainder_at_maker_price<mlab::ReferenceBook>();
    test_partial_fill_rests_limit_remainder_at_maker_price<
        mlab::OrderBook<mlab::OpenAddressingIndex>>();
    test_fok_post_only_ioc_and_atomic_output_capacity<mlab::ReferenceBook>();
    test_fok_post_only_ioc_and_atomic_output_capacity<mlab::OrderBook<mlab::OpenAddressingIndex>>();
    test_market_fok_and_cancel_reports<mlab::ReferenceBook>();
    test_market_fok_and_cancel_reports<mlab::OrderBook<mlab::OpenAddressingIndex>>();
    test_modify_priority_and_cross_rejection<mlab::ReferenceBook>();
    test_modify_priority_and_cross_rejection<mlab::OrderBook<mlab::OpenAddressingIndex>>();
    test_reference_and_fast_book_behave_identically();
}
