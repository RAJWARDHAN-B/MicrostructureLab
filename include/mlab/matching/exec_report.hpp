#pragma once

#include "mlab/core/types.hpp"

#include <cstdint>

namespace mlab {

enum class ExecutionReportType : std::uint8_t { Ack, Reject, Fill, Cancelled, Modified };

enum class RejectReason : std::uint8_t {
    None,
    InvalidSide,
    InvalidQuantity,
    DuplicateOrderId,
    OrderNotFound,
    QuantityExceedsResting,
    CapacityExceeded,
    WouldTake,
    FillOrKillUnfilled,
    InvalidOrder,
};

struct ExecutionReport {
    std::uint64_t sequence{};
    ExecutionReportType type{ExecutionReportType::Reject};
    RejectReason reason{RejectReason::None};
    OrderId order_id{};
    OrderId maker_id{};
    OrderId taker_id{};
    Price price{};
    Qty qty{};

    friend constexpr bool operator==(const ExecutionReport&, const ExecutionReport&) = default;
};

}  // namespace mlab
