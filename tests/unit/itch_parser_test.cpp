#ifdef NDEBUG
#undef NDEBUG
#endif

#include "mlab/feed/itch/itch_to_book.hpp"
#include "mlab/feed/itch/parser.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {

using namespace mlab::itch;

class RecordingHandler {
public:
    void on_system_event(const SystemEvent& message) {
        system_event = message;
        ++message_count;
    }

    void on_stock_directory(const StockDirectory& message) {
        stock_directory = message;
        ++message_count;
    }

    void on_stock_trading_action(const StockTradingAction& message) {
        trading_action = message;
        ++message_count;
    }

    void on_add_order(const AddOrder& message) {
        add_order = message;
        ++message_count;
    }

    void on_add_order_with_mpid(const AddOrderWithMpid& message) {
        attributed_add = message;
        ++message_count;
    }

    void on_order_executed(const OrderExecuted& message) {
        execution = message;
        ++message_count;
    }

    void on_order_executed_with_price(const OrderExecutedWithPrice& message) {
        execution_with_price = message;
        ++message_count;
    }

    void on_order_cancel(const OrderCancel& message) {
        cancel = message;
        ++message_count;
    }

    void on_order_delete(const OrderDelete& message) {
        deletion = message;
        ++message_count;
    }

    void on_order_replace(const OrderReplace& message) {
        replacement = message;
        ++message_count;
    }

    void on_trade(const Trade& message) {
        trade = message;
        ++message_count;
    }

    void on_cross_trade(const CrossTrade& message) {
        cross_trade = message;
        ++message_count;
    }

    void on_broken_trade(const BrokenTrade& message) {
        broken_trade = message;
        ++message_count;
    }

    void on_unknown(std::span<const std::byte> message) {
        unknown_type = std::to_integer<char>(message[0]);
        ++message_count;
    }

    std::size_t message_count{};
    char unknown_type{};
    SystemEvent system_event{};
    StockDirectory stock_directory{};
    StockTradingAction trading_action{};
    AddOrder add_order{};
    AddOrderWithMpid attributed_add{};
    OrderExecuted execution{};
    OrderExecutedWithPrice execution_with_price{};
    OrderCancel cancel{};
    OrderDelete deletion{};
    OrderReplace replacement{};
    Trade trade{};
    CrossTrade cross_trade{};
    BrokenTrade broken_trade{};
};

void put_be(std::vector<std::byte>& message, std::size_t offset, std::uint64_t value,
            std::size_t width) {
    for (std::size_t index = 0; index < width; ++index) {
        const auto shift = static_cast<unsigned int>((width - index - 1U) * 8U);
        message[offset + index] = static_cast<std::byte>((value >> shift) & 0xffU);
    }
}

void put_chars(std::vector<std::byte>& message, std::size_t offset, const char* text,
               std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        message[offset + index] =
            static_cast<std::byte>(static_cast<unsigned char>(text[index]));
    }
}

[[nodiscard]] std::vector<std::byte> make_message(std::size_t size, char type) {
    assert(size >= offset::kPayload);
    std::vector<std::byte> message(size);
    message[0] = static_cast<std::byte>(type);
    put_be(message, 1, 17, 2);
    put_be(message, 3, 29, 2);
    put_be(message, 5, 0x010203040506ULL, 6);
    return message;
}

void append_frame(std::vector<std::byte>& output, std::span<const std::byte> message) {
    const auto offset = output.size();
    output.resize(offset + 2U + message.size());
    put_be(output, offset, message.size(), 2);
    for (std::size_t index = 0; index < message.size(); ++index) {
        output[offset + 2U + index] = message[index];
    }
}

void test_decodes_all_book_and_trade_messages() {
    std::vector<std::byte> bytes;

    auto system = make_message(length::kSystemEvent, 'S');
    system[11] = std::byte{'O'};
    append_frame(bytes, system);

    auto directory = make_message(length::kStockDirectory, 'R');
    put_chars(directory, 11, "AAPL    ", 8);
    directory[19] = std::byte{'Q'};
    directory[20] = std::byte{'N'};
    put_be(directory, 21, 100, 4);
    directory[25] = std::byte{'Y'};
    directory[26] = std::byte{'C'};
    put_chars(directory, 27, "EQ", 2);
    directory[29] = std::byte{'P'};
    directory[30] = std::byte{'N'};
    directory[31] = std::byte{'N'};
    directory[32] = std::byte{'1'};
    directory[33] = std::byte{'Y'};
    put_be(directory, 34, 3, 4);
    directory[38] = std::byte{'N'};
    append_frame(bytes, directory);

    auto action = make_message(length::kStockTradingAction, 'H');
    put_chars(action, 11, "AAPL    ", 8);
    action[19] = std::byte{'H'};
    put_chars(action, 21, "NEWS", 4);
    append_frame(bytes, action);

    auto add = make_message(length::kAddOrder, 'A');
    put_be(add, 11, 0x0102030405060708ULL, 8);
    add[19] = std::byte{'B'};
    put_be(add, 20, 250, 4);
    put_chars(add, 24, "AAPL    ", 8);
    put_be(add, 32, 123456, 4);
    append_frame(bytes, add);

    auto attributed = make_message(length::kAddOrderWithMpid, 'F');
    put_be(attributed, 11, 77, 8);
    attributed[19] = std::byte{'S'};
    put_be(attributed, 20, 50, 4);
    put_chars(attributed, 24, "AAPL    ", 8);
    put_be(attributed, 32, 123400, 4);
    put_chars(attributed, 36, "MPID", 4);
    append_frame(bytes, attributed);

    auto executed = make_message(length::kOrderExecuted, 'E');
    put_be(executed, 11, 77, 8);
    put_be(executed, 19, 20, 4);
    put_be(executed, 23, 987654, 8);
    append_frame(bytes, executed);

    auto executed_with_price = make_message(length::kOrderExecutedWithPrice, 'C');
    put_be(executed_with_price, 11, 77, 8);
    put_be(executed_with_price, 19, 10, 4);
    put_be(executed_with_price, 23, 987655, 8);
    executed_with_price[31] = std::byte{'Y'};
    put_be(executed_with_price, 32, 123450, 4);
    append_frame(bytes, executed_with_price);

    auto cancel = make_message(length::kOrderCancel, 'X');
    put_be(cancel, 11, 77, 8);
    put_be(cancel, 19, 5, 4);
    append_frame(bytes, cancel);

    auto deletion = make_message(length::kOrderDelete, 'D');
    put_be(deletion, 11, 77, 8);
    append_frame(bytes, deletion);

    auto replacement = make_message(length::kOrderReplace, 'U');
    put_be(replacement, 11, 77, 8);
    put_be(replacement, 19, 78, 8);
    put_be(replacement, 27, 30, 4);
    put_be(replacement, 31, 123500, 4);
    append_frame(bytes, replacement);

    auto trade = make_message(length::kTrade, 'P');
    put_be(trade, 11, 77, 8);
    trade[19] = std::byte{'S'};
    put_be(trade, 20, 10, 4);
    put_chars(trade, 24, "AAPL    ", 8);
    put_be(trade, 32, 123450, 4);
    put_be(trade, 36, 987656, 8);
    append_frame(bytes, trade);

    auto cross = make_message(length::kCrossTrade, 'Q');
    put_be(cross, 11, 1000, 8);
    put_chars(cross, 19, "AAPL    ", 8);
    put_be(cross, 27, 123400, 4);
    put_be(cross, 31, 987657, 8);
    cross[39] = std::byte{'O'};
    append_frame(bytes, cross);

    auto broken = make_message(length::kBrokenTrade, 'B');
    put_be(broken, 11, 987657, 8);
    append_frame(bytes, broken);

    const std::array unknown{std::byte{'Z'}};
    append_frame(bytes, unknown);

    RecordingHandler handler;
    const auto result = Parser{}.parse(bytes, handler);
    assert(result.succeeded());
    assert(result.message_count == 14);
    assert(result.unknown_message_count == 1);
    assert(handler.message_count == 14);
    assert(handler.unknown_type == 'Z');
    assert(handler.system_event.event_code == 'O');
    assert(handler.system_event.header.timestamp == 0x010203040506ULL);
    assert(handler.stock_directory.symbol[0] == 'A');
    assert(handler.stock_directory.round_lot_size == 100);
    assert(handler.stock_directory.round_lots_only);
    assert(handler.stock_directory.issue_subtype[0] == 'E');
    assert(handler.stock_directory.issue_subtype[1] == 'Q');
    assert(handler.trading_action.trading_state == 'H');
    assert(handler.add_order.order_reference == 0x0102030405060708ULL);
    assert(handler.add_order.side == mlab::Side::Buy);
    assert(handler.add_order.shares == 250);
    assert(handler.add_order.price == 123456);
    assert(handler.attributed_add.mpid[0] == 'M');
    assert(handler.execution.match_number == 987654);
    assert(handler.execution_with_price.printable);
    assert(handler.execution_with_price.execution_price == 123450);
    assert(handler.cancel.cancelled_shares == 5);
    assert(handler.deletion.order_reference == 77);
    assert(handler.replacement.new_reference == 78);
    assert(handler.trade.match_number == 987656);
    assert(handler.cross_trade.shares == 1000);
    assert(handler.cross_trade.cross_type == 'O');
    assert(handler.broken_trade.match_number == 987657);
    assert(result.offset == bytes.size());
}

void test_rejects_malformed_frames_and_fields() {
    const Parser parser;
    RecordingHandler handler;
    const std::array one_byte{std::byte{0}};
    assert(parser.parse(one_byte, handler).status == ParseStatus::TruncatedLengthPrefix);

    const std::array zero_length{std::byte{0}, std::byte{0}};
    assert(parser.parse(zero_length, handler).status == ParseStatus::ZeroLengthMessage);

    const std::array truncated{std::byte{0}, std::byte{3}, std::byte{'S'}};
    assert(parser.parse(truncated, handler).status == ParseStatus::TruncatedMessage);

    std::vector<std::byte> wrong_length;
    append_frame(wrong_length, make_message(11, 'S'));
    auto result = parser.parse(wrong_length, handler);
    assert(result.status == ParseStatus::InvalidMessageLength);
    assert(result.offset == 0);

    auto invalid_side = make_message(length::kAddOrder, 'A');
    invalid_side[19] = std::byte{'?'};
    std::vector<std::byte> invalid_side_frame;
    append_frame(invalid_side_frame, invalid_side);
    result = parser.parse(invalid_side_frame, handler);
    assert(result.status == ParseStatus::InvalidField);

    auto invalid_directory = make_message(length::kStockDirectory, 'R');
    invalid_directory[25] = std::byte{'?'};
    std::vector<std::byte> invalid_directory_frame;
    append_frame(invalid_directory_frame, invalid_directory);
    result = parser.parse(invalid_directory_frame, handler);
    assert(result.status == ParseStatus::InvalidField);
}

void test_empty_input_is_valid() {
    RecordingHandler handler;
    const auto result = Parser{}.parse(std::span<const std::byte>{}, handler);
    assert(result.succeeded());
    assert(result.message_count == 0);
    assert(result.offset == 0);
}

void test_parse_until_stops_before_later_truncated_frame() {
    std::vector<std::byte> bytes;
    auto first = make_message(length::kSystemEvent, 'S');
    put_be(first, offset::kTimestamp, 10, 6);
    append_frame(bytes, first);

    auto later = make_message(length::kAddOrder, 'A');
    put_be(later, offset::kTimestamp, 11, 6);
    const auto later_offset = bytes.size();
    bytes.resize(later_offset + 2U + offset::kPayload);
    put_be(bytes, later_offset, later.size(), 2);
    for (std::size_t index = 0; index < offset::kPayload; ++index) {
        bytes[later_offset + 2U + index] = later[index];
    }

    RecordingHandler handler;
    const auto result = Parser{}.parse_until(bytes, handler, 10);
    assert(result.succeeded());
    assert(result.message_count == 1);
    assert(result.offset == later_offset);
    assert(handler.message_count == 1);
}

void test_replay_preserves_display_price_and_printability() {
    std::vector<std::byte> bytes;
    auto directory = make_message(length::kStockDirectory, 'R');
    put_chars(directory, 11, "AAPL    ", 8);
    directory[25] = std::byte{'N'};
    append_frame(bytes, directory);

    auto add = make_message(length::kAddOrderWithMpid, 'F');
    put_be(add, 11, 77, 8);
    add[19] = std::byte{'S'};
    put_be(add, 20, 10, 4);
    put_chars(add, 24, "AAPL    ", 8);
    put_be(add, 32, 123400, 4);
    append_frame(bytes, add);

    auto execution = make_message(length::kOrderExecutedWithPrice, 'C');
    put_be(execution, 11, 77, 8);
    put_be(execution, 19, 3, 4);
    put_be(execution, 23, 100, 8);
    execution[31] = std::byte{'N'};
    put_be(execution, 32, 123401, 4);
    append_frame(bytes, execution);
    put_be(execution, 23, 101, 8);
    execution[31] = std::byte{'Y'};
    append_frame(bytes, execution);

    auto regular = make_message(length::kOrderExecuted, 'E');
    put_be(regular, 11, 77, 8);
    put_be(regular, 19, 1, 4);
    put_be(regular, 23, 102, 8);
    append_frame(bytes, regular);

    std::vector<TradePrint> trades;
    ItchToBook replay{[&trades](const TradePrint& trade) { trades.push_back(trade); }};
    const auto result = Parser{}.parse(bytes, replay);
    assert(result.succeeded());
    assert(replay.statistics().errors == 0);
    assert(trades.size() == 2);
    assert(trades[0].match_number == 101 && trades[0].price == 123401 && trades[0].shares == 3);
    assert(trades[1].match_number == 102 && trades[1].price == 123400 && trades[1].shares == 1);
    assert((replay.instruments().at(17).book.best_ask() == mlab::BookLevel{123400, 3, 1}));
}

void test_replay_routes_updates_and_reports_unknown_orders() {
    constexpr Header first{.locate = 17};
    constexpr Header second{.locate = 29};
    constexpr std::array first_symbol{'A', 'A', 'P', 'L', ' ', ' ', ' ', ' '};
    constexpr std::array second_symbol{'M', 'S', 'F', 'T', ' ', ' ', ' ', ' '};
    ItchToBook replay;
    replay.on_stock_directory({.header = first, .symbol = first_symbol});
    replay.on_stock_directory({.header = second, .symbol = second_symbol});
    replay.on_add_order({.header = first, .order_reference = 1, .shares = 5,
                         .symbol = first_symbol, .price = 100});
    replay.on_add_order({.header = second, .order_reference = 2, .shares = 7,
                         .symbol = second_symbol, .price = 200});
    replay.on_order_replace({first, 1, 3, 6, 101});
    replay.on_order_cancel({first, 3, 2});
    replay.on_order_delete({second, 3});
    const auto& stats = replay.statistics();
    assert(stats.errors == 1 && stats.unknown_orders == 1);
    assert(stats.first_error && stats.first_error->header.locate == 29);
    assert(stats.first_error->order_reference == 3);
    const auto& first_book = replay.instruments().at(17).book;
    assert(!first_book.find_order(1));
    assert((first_book.best_bid() == mlab::BookLevel{101, 4, 1}));
    assert((replay.instruments().at(29).book.best_bid() == mlab::BookLevel{200, 7, 1}));
    replay.on_order_delete({first, 3});
    assert(!first_book.best_bid());
}

void test_replay_flags_crosses_only_during_continuous_trading() {
    constexpr Header header{.locate = 17};
    constexpr std::array symbol{'A', 'A', 'P', 'L', ' ', ' ', ' ', ' '};
    ItchToBook replay;
    replay.on_stock_directory({.header = header, .symbol = symbol});
    replay.on_stock_trading_action({.header = header, .symbol = symbol, .trading_state = 'T'});
    replay.on_add_order({header, 1, mlab::Side::Buy, 1, symbol, 101});
    replay.on_add_order({header, 2, mlab::Side::Sell, 1, symbol, 100});
    assert(replay.statistics().crossed_updates == 0);

    replay.on_system_event({{}, 'Q'});
    replay.on_add_order({header, 3, mlab::Side::Sell, 1, symbol, 100});
    replay.on_stock_trading_action({.header = header, .symbol = symbol, .trading_state = 'H'});
    replay.on_add_order({header, 4, mlab::Side::Sell, 1, symbol, 100});

    const auto& stats = replay.statistics();
    assert(stats.errors == 0 && stats.crossed_updates == 1);
    assert(stats.first_cross && stats.first_cross->header.locate == 17);
    assert(stats.first_cross->bid == 101 && stats.first_cross->ask == 100);
}

}  // namespace

int main() {
    test_decodes_all_book_and_trade_messages();
    test_rejects_malformed_frames_and_fields();
    test_empty_input_is_valid();
    test_parse_until_stops_before_later_truncated_frame();
    test_replay_preserves_display_price_and_printability();
    test_replay_routes_updates_and_reports_unknown_orders();
    test_replay_flags_crosses_only_during_continuous_trading();
}
