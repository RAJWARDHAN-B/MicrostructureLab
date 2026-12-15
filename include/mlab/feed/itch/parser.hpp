#pragma once

#include "mlab/feed/itch/messages.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>

namespace mlab::itch {

enum class ParseStatus : std::uint8_t {
    Complete,
    TruncatedLengthPrefix,
    ZeroLengthMessage,
    TruncatedMessage,
    InvalidMessageLength,
    InvalidField,
};

struct ParseResult {
    ParseStatus status{ParseStatus::Complete};
    std::size_t offset{};
    std::size_t message_count{};
    std::size_t unknown_message_count{};

    [[nodiscard]] constexpr bool succeeded() const noexcept {
        return status == ParseStatus::Complete;
    }
};

class Parser {
public:
    template <typename Handler>
    [[nodiscard]] ParseResult parse(std::span<const std::byte> bytes, Handler& handler) const {
        return parse_impl<false>(bytes, handler, 0);
    }

    template <typename Handler>
    [[nodiscard]] ParseResult parse_until(std::span<const std::byte> bytes, Handler& handler,
                                          Timestamp timestamp) const {
        return parse_impl<true>(bytes, handler, timestamp);
    }

private:
    template <bool TimestampLimited, typename Handler>
    [[nodiscard]] ParseResult parse_impl(std::span<const std::byte> bytes, Handler& handler,
                                         Timestamp timestamp_limit) const {
        ParseResult result{};
        std::size_t cursor = 0;
        while (cursor < bytes.size()) {
            const auto frame_offset = cursor;
            if (bytes.size() - cursor < sizeof(std::uint16_t)) {
                result.status = ParseStatus::TruncatedLengthPrefix;
                result.offset = cursor;
                return result;
            }
            const auto message_size = load_be<std::uint16_t>(bytes, cursor);
            if (message_size == 0) {
                result.status = ParseStatus::ZeroLengthMessage;
                result.offset = cursor;
                return result;
            }
            cursor += sizeof(std::uint16_t);
            if constexpr (TimestampLimited) {
                if (message_size < offset::kPayload) {
                    result.status = ParseStatus::InvalidMessageLength;
                    result.offset = frame_offset;
                    return result;
                }
                if (bytes.size() - cursor < offset::kPayload) {
                    result.status = ParseStatus::TruncatedMessage;
                    result.offset = frame_offset;
                    return result;
                }
                if (load_u48(bytes, cursor + offset::kTimestamp) > timestamp_limit) {
                    result.offset = frame_offset;
                    return result;
                }
            }
            if (message_size > bytes.size() - cursor) {
                result.status = ParseStatus::TruncatedMessage;
                result.offset = frame_offset;
                return result;
            }

            const auto message = bytes.subspan(cursor, message_size);
            const auto dispatch_status = dispatch(message, handler);
            if (dispatch_status != ParseStatus::Complete) {
                result.status = dispatch_status;
                result.offset = cursor - sizeof(std::uint16_t);
                return result;
            }
            if (!is_supported_type(std::to_integer<char>(message[offset::kMessageType]))) {
                ++result.unknown_message_count;
            }
            ++result.message_count;
            cursor += message_size;
        }
        result.offset = cursor;
        return result;
    }

    template <typename UInt>
    [[nodiscard]] static UInt load_be(std::span<const std::byte> bytes, std::size_t offset) noexcept {
        static_assert(std::is_unsigned_v<UInt>);
        std::uint64_t value = 0;
        for (std::size_t index = 0; index < sizeof(UInt); ++index) {
            value = (value << 8U) |
                    std::to_integer<std::uint8_t>(bytes[offset + index]);
        }
        return static_cast<UInt>(value);
    }

    [[nodiscard]] static Timestamp load_u48(std::span<const std::byte> bytes,
                                            std::size_t offset) noexcept {
        std::uint64_t value = 0;
        for (std::size_t index = 0; index < 6; ++index) {
            value = (value << 8U) |
                    std::to_integer<std::uint8_t>(bytes[offset + index]);
        }
        return value;
    }

    template <std::size_t Count>
    static void copy_chars(std::span<const std::byte> bytes, std::size_t offset,
                           std::array<char, Count>& destination) noexcept {
        for (std::size_t index = 0; index < Count; ++index) {
            destination[index] = std::to_integer<char>(bytes[offset + index]);
        }
    }

    [[nodiscard]] static Header read_header(std::span<const std::byte> message) noexcept {
        return Header{.locate = load_be<std::uint16_t>(message, offset::kStockLocate),
                      .tracking_number = load_be<std::uint16_t>(message, offset::kTrackingNumber),
                      .timestamp = load_u48(message, offset::kTimestamp)};
    }

    [[nodiscard]] static std::optional<Side> read_side(std::byte value) noexcept {
        switch (std::to_integer<char>(value)) {
            case 'B':
                return Side::Buy;
            case 'S':
                return Side::Sell;
            default:
                return std::nullopt;
        }
    }

    template <typename Handler>
    [[nodiscard]] static ParseStatus dispatch(std::span<const std::byte> message,
                                              Handler& handler) {
        switch (std::to_integer<char>(message[offset::kMessageType])) {
            case 'S': {
                if (!has_length(message, length::kSystemEvent)) {
                    return ParseStatus::InvalidMessageLength;
                }
                handler.on_system_event(SystemEvent{
                    .header = read_header(message),
                    .event_code = std::to_integer<char>(message[11]),
                });
                return ParseStatus::Complete;
            }
            case 'R': {
                if (!has_length(message, length::kStockDirectory)) {
                    return ParseStatus::InvalidMessageLength;
                }
                const auto round_lots_only = std::to_integer<char>(message[25]);
                if (!is_yes_no(round_lots_only)) {
                    return ParseStatus::InvalidField;
                }
                StockDirectory directory{.header = read_header(message),
                                         .market_category = std::to_integer<char>(message[19]),
                                         .financial_status = std::to_integer<char>(message[20]),
                                         .round_lot_size = load_be<std::uint32_t>(message, 21),
                                         .round_lots_only = round_lots_only == 'Y',
                                         .issue_classification = std::to_integer<char>(message[26]),
                                         .authenticity = std::to_integer<char>(message[29]),
                                         .short_sale_threshold = std::to_integer<char>(message[30]),
                                         .ipo_flag = std::to_integer<char>(message[31]),
                                         .luld_reference_tier = std::to_integer<char>(message[32]),
                                         .etp_flag = std::to_integer<char>(message[33]),
                                         .etp_leverage_factor = load_be<std::uint32_t>(message, 34),
                                         .inverse_indicator = std::to_integer<char>(message[38])};
                copy_chars(message, 11, directory.symbol);
                copy_chars(message, 27, directory.issue_subtype);
                handler.on_stock_directory(directory);
                return ParseStatus::Complete;
            }
            case 'H': {
                if (!has_length(message, length::kStockTradingAction)) {
                    return ParseStatus::InvalidMessageLength;
                }
                StockTradingAction action{.header = read_header(message),
                                          .trading_state = std::to_integer<char>(message[19]),
                                          .reserved = std::to_integer<char>(message[20])};
                copy_chars(message, 11, action.symbol);
                copy_chars(message, 21, action.reason);
                handler.on_stock_trading_action(action);
                return ParseStatus::Complete;
            }
            case 'A':
            case 'F': {
                const auto with_mpid =
                    std::to_integer<char>(message[offset::kMessageType]) == 'F';
                if (!has_length(message, with_mpid ? length::kAddOrderWithMpid
                                                   : length::kAddOrder)) {
                    return ParseStatus::InvalidMessageLength;
                }
                const auto side = read_side(message[19]);
                if (!side) {
                    return ParseStatus::InvalidField;
                }
                AddOrder order{.header = read_header(message),
                               .order_reference = load_be<std::uint64_t>(message, 11),
                               .side = *side,
                               .shares = load_be<std::uint32_t>(message, 20),
                               .price = static_cast<Price>(load_be<std::uint32_t>(message, 32))};
                copy_chars(message, 24, order.symbol);
                if (with_mpid) {
                    AddOrderWithMpid attributed{.order = order};
                    copy_chars(message, 36, attributed.mpid);
                    handler.on_add_order_with_mpid(attributed);
                } else {
                    handler.on_add_order(order);
                }
                return ParseStatus::Complete;
            }
            case 'E': {
                if (!has_length(message, length::kOrderExecuted)) {
                    return ParseStatus::InvalidMessageLength;
                }
                handler.on_order_executed(OrderExecuted{
                    .header = read_header(message),
                    .order_reference = load_be<std::uint64_t>(message, 11),
                    .executed_shares = load_be<std::uint32_t>(message, 19),
                    .match_number = load_be<std::uint64_t>(message, 23),
                });
                return ParseStatus::Complete;
            }
            case 'C': {
                if (!has_length(message, length::kOrderExecutedWithPrice)) {
                    return ParseStatus::InvalidMessageLength;
                }
                const auto printable = std::to_integer<char>(message[31]);
                if (!is_yes_no(printable)) {
                    return ParseStatus::InvalidField;
                }
                handler.on_order_executed_with_price(OrderExecutedWithPrice{
                    .execution = OrderExecuted{
                        .header = read_header(message),
                        .order_reference = load_be<std::uint64_t>(message, 11),
                        .executed_shares = load_be<std::uint32_t>(message, 19),
                        .match_number = load_be<std::uint64_t>(message, 23),
                    },
                    .printable = printable == 'Y',
                    .execution_price = static_cast<Price>(load_be<std::uint32_t>(message, 32)),
                });
                return ParseStatus::Complete;
            }
            case 'X': {
                if (!has_length(message, length::kOrderCancel)) {
                    return ParseStatus::InvalidMessageLength;
                }
                handler.on_order_cancel(OrderCancel{
                    .header = read_header(message),
                    .order_reference = load_be<std::uint64_t>(message, 11),
                    .cancelled_shares = load_be<std::uint32_t>(message, 19),
                });
                return ParseStatus::Complete;
            }
            case 'D': {
                if (!has_length(message, length::kOrderDelete)) {
                    return ParseStatus::InvalidMessageLength;
                }
                handler.on_order_delete(OrderDelete{
                    .header = read_header(message),
                    .order_reference = load_be<std::uint64_t>(message, 11),
                });
                return ParseStatus::Complete;
            }
            case 'U': {
                if (!has_length(message, length::kOrderReplace)) {
                    return ParseStatus::InvalidMessageLength;
                }
                handler.on_order_replace(OrderReplace{
                    .header = read_header(message),
                    .original_reference = load_be<std::uint64_t>(message, 11),
                    .new_reference = load_be<std::uint64_t>(message, 19),
                    .shares = load_be<std::uint32_t>(message, 27),
                    .price = static_cast<Price>(load_be<std::uint32_t>(message, 31)),
                });
                return ParseStatus::Complete;
            }
            case 'P': {
                if (!has_length(message, length::kTrade)) {
                    return ParseStatus::InvalidMessageLength;
                }
                const auto side = read_side(message[19]);
                if (!side) {
                    return ParseStatus::InvalidField;
                }
                Trade trade{.header = read_header(message),
                            .order_reference = load_be<std::uint64_t>(message, 11),
                            .side = *side,
                            .shares = load_be<std::uint32_t>(message, 20),
                            .price = static_cast<Price>(load_be<std::uint32_t>(message, 32)),
                            .match_number = load_be<std::uint64_t>(message, 36)};
                copy_chars(message, 24, trade.symbol);
                handler.on_trade(trade);
                return ParseStatus::Complete;
            }
            case 'Q': {
                if (!has_length(message, length::kCrossTrade)) {
                    return ParseStatus::InvalidMessageLength;
                }
                CrossTrade trade{.header = read_header(message),
                                 .shares = load_be<std::uint64_t>(message, 11),
                                 .cross_price = static_cast<Price>(
                                     load_be<std::uint32_t>(message, 27)),
                                 .match_number = load_be<std::uint64_t>(message, 31),
                                 .cross_type = std::to_integer<char>(message[39])};
                copy_chars(message, 19, trade.symbol);
                handler.on_cross_trade(trade);
                return ParseStatus::Complete;
            }
            case 'B': {
                if (!has_length(message, length::kBrokenTrade)) {
                    return ParseStatus::InvalidMessageLength;
                }
                handler.on_broken_trade(BrokenTrade{
                    .header = read_header(message),
                    .match_number = load_be<std::uint64_t>(message, 11),
                });
                return ParseStatus::Complete;
            }
            default:
                if constexpr (requires { handler.on_unknown(message); }) {
                    handler.on_unknown(message);
                }
                return ParseStatus::Complete;
        }
    }

    [[nodiscard]] static bool has_length(std::span<const std::byte> message,
                                         std::size_t expected) noexcept {
        return message.size() == expected;
    }

    [[nodiscard]] static bool is_yes_no(char value) noexcept {
        return value == 'Y' || value == 'N';
    }

    [[nodiscard]] static bool is_supported_type(char type) noexcept {
        switch (type) {
            case 'S':
            case 'R':
            case 'H':
            case 'A':
            case 'F':
            case 'E':
            case 'C':
            case 'X':
            case 'D':
            case 'U':
            case 'P':
            case 'Q':
            case 'B':
                return true;
            default:
                return false;
        }
    }
};

}  // namespace mlab::itch
