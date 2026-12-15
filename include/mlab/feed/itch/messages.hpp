#pragma once

#include "mlab/core/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace mlab::itch {

namespace length {
inline constexpr std::size_t kSystemEvent = 12;
inline constexpr std::size_t kStockDirectory = 39;
inline constexpr std::size_t kStockTradingAction = 25;
inline constexpr std::size_t kAddOrder = 36;
inline constexpr std::size_t kAddOrderWithMpid = 40;
inline constexpr std::size_t kOrderExecuted = 31;
inline constexpr std::size_t kOrderExecutedWithPrice = 36;
inline constexpr std::size_t kOrderCancel = 23;
inline constexpr std::size_t kOrderDelete = 19;
inline constexpr std::size_t kOrderReplace = 35;
inline constexpr std::size_t kTrade = 44;
inline constexpr std::size_t kCrossTrade = 40;
inline constexpr std::size_t kBrokenTrade = 19;
}  // namespace length

namespace offset {
inline constexpr std::size_t kMessageType = 0;
inline constexpr std::size_t kStockLocate = 1;
inline constexpr std::size_t kTrackingNumber = 3;
inline constexpr std::size_t kTimestamp = 5;
inline constexpr std::size_t kPayload = 11;
}  // namespace offset

struct Header {
    Locate locate{};
    std::uint16_t tracking_number{};
    Timestamp timestamp{};
};

struct SystemEvent {
    Header header;
    char event_code{};
};

struct StockDirectory {
    Header header;
    std::array<char, 8> symbol{};
    char market_category{};
    char financial_status{};
    std::uint32_t round_lot_size{};
    bool round_lots_only{};
    char issue_classification{};
    std::array<char, 2> issue_subtype{};
    char authenticity{};
    char short_sale_threshold{};
    char ipo_flag{};
    char luld_reference_tier{};
    char etp_flag{};
    std::uint32_t etp_leverage_factor{};
    char inverse_indicator{};
};

struct StockTradingAction {
    Header header;
    std::array<char, 8> symbol{};
    char trading_state{};
    char reserved{};
    std::array<char, 4> reason{};
};

struct AddOrder {
    Header header;
    OrderId order_reference{};
    Side side{Side::Buy};
    Qty shares{};
    std::array<char, 8> symbol{};
    Price price{};
};

struct AddOrderWithMpid {
    AddOrder order;
    std::array<char, 4> mpid{};
};

struct OrderExecuted {
    Header header;
    OrderId order_reference{};
    Qty executed_shares{};
    std::uint64_t match_number{};
};

struct OrderExecutedWithPrice {
    OrderExecuted execution;
    bool printable{};
    Price execution_price{};
};

struct OrderCancel {
    Header header;
    OrderId order_reference{};
    Qty cancelled_shares{};
};

struct OrderDelete {
    Header header;
    OrderId order_reference{};
};

struct OrderReplace {
    Header header;
    OrderId original_reference{};
    OrderId new_reference{};
    Qty shares{};
    Price price{};
};

struct Trade {
    Header header;
    OrderId order_reference{};
    Side side{Side::Buy};
    Qty shares{};
    std::array<char, 8> symbol{};
    Price price{};
    std::uint64_t match_number{};
};

struct CrossTrade {
    Header header;
    std::uint64_t shares{};
    std::array<char, 8> symbol{};
    Price cross_price{};
    std::uint64_t match_number{};
    char cross_type{};
};

struct BrokenTrade {
    Header header;
    std::uint64_t match_number{};
};

}  // namespace mlab::itch
