#pragma once

#include "mlab/book/reference_book.hpp"
#include "mlab/matching/exec_report.hpp"
#include "mlab/matching/order_types.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace mlab {

enum class ProcessStatus : std::uint8_t {
    Completed,
    OutputBufferTooSmall,
    SequenceExhausted,
    BookOperationFailed,
};

struct ProcessResult {
    ProcessStatus status{ProcessStatus::Completed};
    std::size_t report_count{};
};

template <typename Book>
class MatchingEngine {
public:
    explicit MatchingEngine(Book& book, std::uint64_t first_sequence = 1) noexcept
        : book_(book), next_sequence_(first_sequence) {}

    [[nodiscard]] ProcessResult submit(const OrderRequest& request,
                                       std::span<ExecutionReport> output) {
        const auto validation = validate(request);
        if (validation) {
            return reject(*validation, request.id, request.qty, output);
        }
        if (book_.find_order(request.id)) {
            return reject(RejectReason::DuplicateOrderId, request.id, request.qty, output);
        }

        const auto plan = plan_matches(request);
        if (request.post_only && plan.fill_count != 0) {
            return reject(RejectReason::WouldTake, request.id, request.qty, output);
        }
        if (request.time_in_force == TimeInForce::Fok && plan.remaining != 0) {
            return reject(RejectReason::FillOrKillUnfilled, request.id, request.qty, output);
        }

        const bool can_rest = request.kind == OrderKind::Limit &&
                              (request.time_in_force == TimeInForce::Gtc ||
                               request.time_in_force == TimeInForce::Day);
        if (can_rest && plan.remaining != 0 && book_.available_capacity() == 0 &&
            plan.fully_consumed == 0) {
            return reject(RejectReason::CapacityExceeded, request.id, request.qty, output);
        }

        const auto required_reports =
            std::size_t{1} + plan.fill_count +
            static_cast<std::size_t>(!can_rest && plan.remaining != 0);
        const auto ready = prepare_output(required_reports, output.size());
        if (ready.status != ProcessStatus::Completed) {
            return ready;
        }

        auto written = std::size_t{0};
        emit(output, written, ExecutionReport{.type = ExecutionReportType::Ack,
                                              .order_id = request.id,
                                              .qty = request.qty});
        auto remaining = request.qty;
        while (remaining != 0) {
            const auto maker = book_.best_order(opposite(request.side));
            if (!maker || !is_marketable(request, maker->price)) {
                break;
            }
            const auto fill_qty = std::min(remaining, maker->qty);
            const auto error = book_.execute(maker->id, fill_qty);
            if (error != BookError::None) {
                return {ProcessStatus::BookOperationFailed, written};
            }
            emit(output, written, ExecutionReport{.type = ExecutionReportType::Fill,
                                                  .maker_id = maker->id,
                                                  .taker_id = request.id,
                                                  .price = maker->price,
                                                  .qty = fill_qty});
            remaining -= fill_qty;
        }

        if (remaining != 0 && can_rest) {
            const auto error = book_.add(request.id, request.side, request.price, remaining);
            if (error != BookError::None) {
                return {ProcessStatus::BookOperationFailed, written};
            }
        } else if (remaining != 0) {
            emit(output, written, ExecutionReport{.type = ExecutionReportType::Cancelled,
                                                  .order_id = request.id,
                                                  .price = request.kind == OrderKind::Limit
                                                               ? request.price
                                                               : Price{0},
                                                  .qty = remaining});
        }
        return {ProcessStatus::Completed, written};
    }

    [[nodiscard]] ProcessResult cancel(OrderId id, std::span<ExecutionReport> output) {
        const auto order = book_.find_order(id);
        if (!order) {
            return reject(RejectReason::OrderNotFound, id, 0, output);
        }
        const auto ready = prepare_output(1, output.size());
        if (ready.status != ProcessStatus::Completed) {
            return ready;
        }
        const auto error = book_.remove(id);
        if (error != BookError::None) {
            return reject(map_error(error), id, order->qty, output);
        }
        auto written = std::size_t{0};
        emit(output, written, ExecutionReport{.type = ExecutionReportType::Cancelled,
                                              .order_id = id,
                                              .price = order->price,
                                              .qty = order->qty});
        return {ProcessStatus::Completed, written};
    }

    [[nodiscard]] ProcessResult modify(OrderId id, Price price, Qty qty,
                                       std::span<ExecutionReport> output) {
        if (qty == 0) {
            return reject(RejectReason::InvalidQuantity, id, qty, output);
        }
        const auto order = book_.find_order(id);
        if (!order) {
            return reject(RejectReason::OrderNotFound, id, qty, output);
        }
        OrderRequest replacement{.id = id,
                                 .side = order->side,
                                 .price = price,
                                 .qty = qty,
                                 .kind = OrderKind::Limit,
                                 .time_in_force = TimeInForce::Gtc};
        const auto plan = plan_matches(replacement);
        const auto required_reports = std::size_t{1} + plan.fill_count;
        const auto ready = prepare_output(required_reports, output.size());
        if (ready.status != ProcessStatus::Completed) {
            return ready;
        }
        auto written = std::size_t{0};
        if (plan.fill_count == 0) {
            const auto error = book_.modify(id, price, qty);
            if (error != BookError::None) {
                return reject(map_error(error), id, qty, output);
            }
        } else {
            const auto removed = book_.remove(id);
            if (removed != BookError::None) {
                return reject(map_error(removed), id, qty, output);
            }
        }
        emit(output, written, ExecutionReport{.type = ExecutionReportType::Modified,
                                              .order_id = id,
                                              .price = price,
                                              .qty = qty});
        if (plan.fill_count != 0) {
            auto remaining = qty;
            while (remaining != 0) {
                const auto maker = book_.best_order(opposite(order->side));
                if (!maker || !is_marketable(replacement, maker->price)) {
                    break;
                }
                const auto fill_qty = std::min(remaining, maker->qty);
                const auto error = book_.execute(maker->id, fill_qty);
                if (error != BookError::None) {
                    return {ProcessStatus::BookOperationFailed, written};
                }
                emit(output, written, ExecutionReport{.type = ExecutionReportType::Fill,
                                                      .maker_id = maker->id,
                                                      .taker_id = id,
                                                      .price = maker->price,
                                                      .qty = fill_qty});
                remaining -= fill_qty;
            }
            if (remaining != 0) {
                const auto error = book_.add(id, order->side, price, remaining);
                if (error != BookError::None) {
                    return {ProcessStatus::BookOperationFailed, written};
                }
            }
        }
        return {ProcessStatus::Completed, written};
    }

    [[nodiscard]] std::uint64_t next_sequence() const noexcept {
        return next_sequence_;
    }

private:
    struct MatchPlan {
        std::size_t fill_count{};
        std::size_t fully_consumed{};
        Qty remaining{};
    };

    [[nodiscard]] static std::optional<RejectReason> validate(const OrderRequest& request) noexcept {
        if (request.side != Side::Buy && request.side != Side::Sell) {
            return RejectReason::InvalidSide;
        }
        if (request.qty == 0) {
            return RejectReason::InvalidQuantity;
        }
        if (request.kind != OrderKind::Limit && request.kind != OrderKind::Market) {
            return RejectReason::InvalidOrder;
        }
        if (request.time_in_force != TimeInForce::Gtc &&
            request.time_in_force != TimeInForce::Day &&
            request.time_in_force != TimeInForce::Ioc &&
            request.time_in_force != TimeInForce::Fok) {
            return RejectReason::InvalidOrder;
        }
        if (request.kind == OrderKind::Market &&
            request.time_in_force != TimeInForce::Ioc &&
            request.time_in_force != TimeInForce::Fok) {
            return RejectReason::InvalidOrder;
        }
        if (request.post_only &&
            (request.kind != OrderKind::Limit ||
             (request.time_in_force != TimeInForce::Gtc &&
              request.time_in_force != TimeInForce::Day))) {
            return RejectReason::InvalidOrder;
        }
        return std::nullopt;
    }

    [[nodiscard]] static constexpr Side opposite(Side side) noexcept {
        return side == Side::Buy ? Side::Sell : Side::Buy;
    }

    [[nodiscard]] static bool is_marketable(const OrderRequest& request, Price maker_price) noexcept {
        if (request.kind == OrderKind::Market) {
            return true;
        }
        return request.side == Side::Buy ? maker_price <= request.price
                                         : maker_price >= request.price;
    }

    [[nodiscard]] MatchPlan plan_matches(const OrderRequest& request) const {
        MatchPlan plan{.remaining = request.qty};
        book_.for_each_order_on_side(opposite(request.side), [&request, &plan](const BookOrder& maker) {
            if (plan.remaining == 0 || !is_marketable(request, maker.price)) {
                return false;
            }
            ++plan.fill_count;
            const auto fill_qty = std::min(plan.remaining, maker.qty);
            if (fill_qty == maker.qty) {
                ++plan.fully_consumed;
            }
            plan.remaining -= fill_qty;
            return plan.remaining != 0;
        });
        return plan;
    }

    [[nodiscard]] static RejectReason map_error(BookError error) noexcept {
        switch (error) {
            case BookError::InvalidSide:
                return RejectReason::InvalidSide;
            case BookError::InvalidQuantity:
                return RejectReason::InvalidQuantity;
            case BookError::DuplicateOrderId:
                return RejectReason::DuplicateOrderId;
            case BookError::OrderNotFound:
                return RejectReason::OrderNotFound;
            case BookError::QuantityExceedsResting:
                return RejectReason::QuantityExceedsResting;
            case BookError::CapacityExceeded:
                return RejectReason::CapacityExceeded;
            case BookError::ReplacementIdMatchesOld:
            case BookError::None:
                return RejectReason::InvalidOrder;
        }
        return RejectReason::InvalidOrder;
    }

    [[nodiscard]] ProcessResult prepare_output(std::size_t count,
                                               std::size_t output_capacity) const noexcept {
        if (count > output_capacity) {
            return {ProcessStatus::OutputBufferTooSmall, 0};
        }
        if (count != 0 &&
            (sequence_exhausted_ ||
             count - 1U > std::numeric_limits<std::uint64_t>::max() - next_sequence_)) {
            return {ProcessStatus::SequenceExhausted, 0};
        }
        return {ProcessStatus::Completed, 0};
    }

    [[nodiscard]] ProcessResult reject(RejectReason reason, OrderId id, Qty qty,
                                      std::span<ExecutionReport> output) noexcept {
        const auto ready = prepare_output(1, output.size());
        if (ready.status != ProcessStatus::Completed) {
            return ready;
        }
        auto written = std::size_t{0};
        emit(output, written, ExecutionReport{.type = ExecutionReportType::Reject,
                                              .reason = reason,
                                              .order_id = id,
                                              .qty = qty});
        return {ProcessStatus::Completed, 1};
    }

    void emit(std::span<ExecutionReport> output, std::size_t& written,
              ExecutionReport report) noexcept {
        report.sequence = next_sequence_;
        if (next_sequence_ == std::numeric_limits<std::uint64_t>::max()) {
            sequence_exhausted_ = true;
        } else {
            ++next_sequence_;
        }
        output[written++] = report;
    }

    Book& book_;
    std::uint64_t next_sequence_;
    bool sequence_exhausted_{false};
};

using ReferenceMatchingEngine = MatchingEngine<ReferenceBook>;

}  // namespace mlab
