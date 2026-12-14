#pragma once

#include "mlab/core/types.hpp"

#include <cstdint>

namespace mlab {

enum class OrderKind : std::uint8_t { Limit, Market };
enum class TimeInForce : std::uint8_t { Gtc, Day, Ioc, Fok };

struct OrderRequest {
    OrderId id{};
    Side side{Side::Buy};
    Price price{};
    Qty qty{};
    OrderKind kind{OrderKind::Limit};
    TimeInForce time_in_force{TimeInForce::Gtc};
    bool post_only{false};
};

}  // namespace mlab
