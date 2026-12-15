#pragma once

#include "mlab/book/reference_book.hpp"
#include "mlab/feed/itch/messages.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <utility>

namespace mlab::itch {

struct TradePrint {
    Header header;
    char message_type;
    std::uint64_t match_number;
    std::uint64_t shares;
    Price price;
};

class ItchToBook {
public:
    struct Instrument {
        StockDirectory directory;
        ReferenceBook book{};
        char trading_state{};
    };

    enum class ErrorKind : std::uint8_t { InvalidDirectory, UnknownLocate, SymbolMismatch, Book };

    struct Error {
        ErrorKind kind;
        char message_type;
        Header header;
        OrderId order_reference;
        BookError book_error;
    };

    struct CrossedBook {
        Header header;
        Price bid;
        Price ask;
    };

    struct Statistics {
        std::size_t errors{};
        std::size_t unknown_orders{};
        std::size_t trade_prints{};
        std::size_t broken_trades{};
        std::size_t crossed_updates{};
        std::optional<Error> first_error;
        std::optional<CrossedBook> first_cross;
    };

    using TradeSink = std::function<void(const TradePrint&)>;

    /// One handler per trading day. Dispatched book errors are counted without stopping parsing.
    explicit ItchToBook(TradeSink trades = {}) : trades_(std::move(trades)) {}

    [[nodiscard]] const auto& instruments() const noexcept { return instruments_; }
    [[nodiscard]] const Statistics& statistics() const noexcept { return stats_; }
    [[nodiscard]] char last_session_event() const noexcept { return last_session_event_; }

    void on_system_event(const SystemEvent& message) {
        last_session_event_ = message.event_code;
        switch (message.event_code) {
            case 'Q':
                market_hours_ = true;
                break;
            case 'M':
            case 'E':
            case 'C':
                market_hours_ = false;
                break;
            default:
                break;
        }
    }

    void on_stock_directory(const StockDirectory& message) {
        if (message.header.locate == 0 ||
            !instruments_.try_emplace(message.header.locate, Instrument{message}).second) {
            record_error(ErrorKind::InvalidDirectory, 'R', message.header);
        }
    }

    void on_stock_trading_action(const StockTradingAction& message) {
        if (auto* instrument = resolve('H', message.header, 0, &message.symbol)) {
            instrument->trading_state = message.trading_state;
        }
    }

    void on_add_order(const AddOrder& message) { add('A', message); }
    void on_add_order_with_mpid(const AddOrderWithMpid& message) { add('F', message.order); }

    void on_order_executed(const OrderExecuted& message) {
        execute('E', message, true, std::nullopt);
    }

    void on_order_executed_with_price(const OrderExecutedWithPrice& message) {
        execute('C', message.execution, message.printable, message.execution_price);
    }

    void on_order_cancel(const OrderCancel& message) {
        mutate('X', message.header, message.order_reference, [&message](ReferenceBook& book) {
            return book.cancel(message.order_reference, message.cancelled_shares);
        });
    }

    void on_order_delete(const OrderDelete& message) {
        mutate('D', message.header, message.order_reference, [&message](ReferenceBook& book) {
            return book.remove(message.order_reference);
        });
    }

    void on_order_replace(const OrderReplace& message) {
        mutate('U', message.header, message.original_reference, [&message](ReferenceBook& book) {
            return book.replace(message.original_reference, message.new_reference,
                                message.price, message.shares);
        });
    }

    void on_trade(const Trade& message) {
        if (resolve('P', message.header, message.order_reference, &message.symbol)) {
            print({message.header, 'P', message.match_number, message.shares, message.price});
        }
    }

    void on_cross_trade(const CrossTrade& message) {
        if (resolve('Q', message.header, 0, &message.symbol)) {
            print({message.header, 'Q', message.match_number, message.shares, message.cross_price});
        }
    }

    void on_broken_trade(const BrokenTrade&) { ++stats_.broken_trades; }

private:
    void record_error(ErrorKind kind, char type, Header header, OrderId id = 0,
                      BookError book_error = BookError::None) {
        ++stats_.errors;
        if (book_error == BookError::OrderNotFound) {
            ++stats_.unknown_orders;
        }
        if (!stats_.first_error) {
            stats_.first_error = Error{kind, type, header, id, book_error};
        }
    }

    [[nodiscard]] Instrument* resolve(char type, Header header, OrderId id,
                                      const std::array<char, 8>* symbol = nullptr) {
        const auto found = instruments_.find(header.locate);
        if (found == instruments_.end()) {
            record_error(ErrorKind::UnknownLocate, type, header, id);
            return nullptr;
        }
        if (symbol && *symbol != found->second.directory.symbol) {
            record_error(ErrorKind::SymbolMismatch, type, header, id);
            return nullptr;
        }
        return &found->second;
    }

    template <typename Operation>
    bool mutate(char type, Header header, OrderId id, Operation operation,
                const std::array<char, 8>* symbol = nullptr) {
        auto* instrument = resolve(type, header, id, symbol);
        if (!instrument) {
            return false;
        }
        const auto error = operation(instrument->book);
        if (!succeeded(error)) {
            record_error(ErrorKind::Book, type, header, id, error);
            return false;
        }
        if (market_hours_ && instrument->trading_state == 'T') {
            const auto bid = instrument->book.best_bid();
            const auto ask = instrument->book.best_ask();
            if (bid && ask && bid->price >= ask->price) {
                ++stats_.crossed_updates;
                if (!stats_.first_cross) {
                    stats_.first_cross = CrossedBook{header, bid->price, ask->price};
                }
            }
        }
        return true;
    }

    void add(char type, const AddOrder& message) {
        mutate(type, message.header, message.order_reference, [&message](ReferenceBook& book) {
            return book.add(message.order_reference, message.side, message.price, message.shares);
        }, &message.symbol);
    }

    void execute(char type, const OrderExecuted& message, bool printable,
                 std::optional<Price> price) {
        const auto executed = mutate(type, message.header, message.order_reference,
                                     [&message, &price](ReferenceBook& book) {
            if (!price) {
                const auto order = book.find_order(message.order_reference);
                if (!order) {
                    return BookError::OrderNotFound;
                }
                price = order->price;
            }
            return book.execute(message.order_reference, message.executed_shares);
        });
        if (executed && printable && price) {
            print({message.header, type, message.match_number, message.executed_shares, *price});
        }
    }

    void print(const TradePrint& trade) {
        ++stats_.trade_prints;
        if (trades_) {
            trades_(trade);
        }
    }

    std::map<Locate, Instrument> instruments_;
    Statistics stats_{};
    TradeSink trades_;
    char last_session_event_{};
    bool market_hours_{};
};

}  // namespace mlab::itch
