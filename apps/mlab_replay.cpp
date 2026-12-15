#include "mlab/feed/itch/itch_to_book.hpp"
#include "mlab/feed/itch/parser.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace {

class MappedFile {
public:
    explicit MappedFile(const char* path) {
        const auto fd = ::open(path, O_RDONLY);
        if (fd == -1) {
            throw std::system_error(errno, std::generic_category(), "open");
        }
        struct CloseFile {
            int descriptor;
            ~CloseFile() { ::close(descriptor); }
        } file{fd};
        struct stat info {};
        if (::fstat(file.descriptor, &info) == -1) {
            throw std::system_error(errno, std::generic_category(), "fstat");
        }
        if (!S_ISREG(info.st_mode) || info.st_size <= 0 ||
            !std::in_range<std::size_t>(info.st_size)) {
            throw std::runtime_error("expected a nonempty regular file that fits in the address space");
        }
        size_ = static_cast<std::size_t>(info.st_size);
        address_ = ::mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, file.descriptor, 0);
        if (address_ == MAP_FAILED) {
            throw std::system_error(errno, std::generic_category(), "mmap");
        }
    }

    ~MappedFile() { ::munmap(address_, size_); }
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    [[nodiscard]] std::span<const std::byte> bytes() const noexcept {
        return {static_cast<const std::byte*>(address_), size_};
    }

private:
    void* address_{};
    std::size_t size_{};
};

struct Options {
    std::string_view symbols;
    std::size_t depth{};
    bool stats{};
    bool type_counts{};
    bool resting{};
    std::optional<mlab::Timestamp> timestamp;
};

[[nodiscard]] bool parse_options(int argc, char** argv, Options& options) {
    for (int i = 2; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (option == "--stats") {
            options.stats = true;
        } else if (option == "--type-counts") {
            options.type_counts = true;
        } else if (option == "--resting") {
            options.resting = true;
        } else if (option == "--symbols" && i + 1 < argc) {
            options.symbols = argv[++i];
            if (options.symbols.empty()) {
                return false;
            }
        } else if (option == "--dump-top" && i + 1 < argc) {
            const std::string_view count = argv[++i];
            const auto* end = count.data() + count.size();
            const auto result = std::from_chars(count.data(), end, options.depth);
            if (result.ec != std::errc{} || result.ptr != end || options.depth == 0) {
                return false;
            }
            if (i + 1 < argc && std::string_view{argv[i + 1]} == "at") {
                if (i + 2 >= argc) {
                    return false;
                }
                const std::string_view value = argv[i + 2];
                mlab::Timestamp timestamp{};
                const auto* timestamp_end = value.data() + value.size();
                const auto timestamp_result =
                    std::from_chars(value.data(), timestamp_end, timestamp);
                if (timestamp_result.ec != std::errc{} || timestamp_result.ptr != timestamp_end ||
                    timestamp > 0x0000'ffff'ffff'ffffULL) {
                    return false;
                }
                options.timestamp = timestamp;
                i += 2;
            }
        } else {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool selected(std::string_view list, std::string_view symbol) {
    if (list.empty()) {
        return true;
    }
    while (!list.empty()) {
        const auto comma = list.find(',');
        if (list.substr(0, comma) == symbol) {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        list.remove_prefix(comma + 1U);
    }
    return false;
}

[[nodiscard]] std::string_view trimmed_symbol(const std::array<char, 8>& field) {
    const std::string_view padded{field.data(), field.size()};
    const auto last = padded.find_last_not_of(' ');
    return padded.substr(0, last == std::string_view::npos ? 0 : last + 1U);
}

// Summarizes orders still resting in each book, for end-of-day validation.
void print_resting(const mlab::itch::ItchToBook& replay, std::string_view symbols) {
    struct SideTotals {
        std::uint64_t orders{};
        std::uint64_t shares{};
    };
    std::size_t nonempty = 0;
    std::uint64_t total_orders = 0;
    std::uint64_t total_shares = 0;
    std::ostringstream details;
    for (const auto& [locate, instrument] : replay.instruments()) {
        std::array<SideTotals, 2> sides{};
        instrument.book.for_each_order([&sides](const mlab::BookOrder& order) {
            auto& totals = sides[order.side == mlab::Side::Buy ? 0U : 1U];
            ++totals.orders;
            totals.shares += order.qty;
        });
        const auto orders = sides[0].orders + sides[1].orders;
        if (orders == 0) {
            continue;
        }
        ++nonempty;
        total_orders += orders;
        total_shares += sides[0].shares + sides[1].shares;
        const auto symbol = trimmed_symbol(instrument.directory.symbol);
        if (!selected(symbols, symbol)) {
            continue;
        }
        const auto bid = instrument.book.best_bid();
        const auto ask = instrument.book.best_ask();
        details << symbol << " locate=" << locate << " trading_state="
                << (instrument.trading_state == '\0' ? '-' : instrument.trading_state)
                << " bid_orders=" << sides[0].orders << " bid_shares=" << sides[0].shares
                << " ask_orders=" << sides[1].orders << " ask_shares=" << sides[1].shares
                << " best_bid=";
        if (bid) {
            details << bid->price;
        } else {
            details << '-';
        }
        details << " best_ask=";
        if (ask) {
            details << ask->price;
        } else {
            details << '-';
        }
        details << " crossed=" << (bid && ask && bid->price >= ask->price ? 'Y' : 'N') << '\n';
    }
    std::cout << "resting books=" << replay.instruments().size() << " nonempty=" << nonempty
              << " orders=" << total_orders << " shares=" << total_shares << '\n'
              << details.str();
}

// Called only after a successful parse, so every frame is known to be complete.
void print_type_counts(std::span<const std::byte> bytes) {
    std::array<std::uint64_t, 256> counts{};
    std::uint64_t total = 0;
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto length = (std::to_integer<std::size_t>(bytes[offset]) << 8U) |
                            std::to_integer<std::size_t>(bytes[offset + 1U]);
        ++counts[std::to_integer<std::size_t>(bytes[offset + 2U])];
        ++total;
        offset += 2U + length;
    }
    for (std::size_t type = 0; type < counts.size(); ++type) {
        if (counts[type] != 0) {
            std::cout << static_cast<char>(type) << ' ' << counts[type] << '\n';
        }
    }
    std::cout << "total " << total << '\n';
}

int replay_file(const char* path, const Options& options) {
    const MappedFile file{path};
    mlab::itch::ItchToBook replay;
    const auto parser = mlab::itch::Parser{};
    const auto parsed = options.timestamp
                            ? parser.parse_until(file.bytes(), replay, *options.timestamp)
                            : parser.parse(file.bytes(), replay);
    if (!parsed.succeeded()) {
        std::cerr << "ITCH parse error " << static_cast<int>(parsed.status)
                  << " at byte " << parsed.offset << '\n';
        return 1;
    }

    const auto& stats = replay.statistics();
    if (stats.first_error) {
        const auto& error = *stats.first_error;
        std::cerr << "Replay errors: " << stats.errors << ", unknown orders: " << stats.unknown_orders
                  << "; first error: type=" << error.message_type << " locate=" << error.header.locate
                  << " timestamp=" << error.header.timestamp << " order=" << error.order_reference
                  << " kind=" << static_cast<int>(error.kind)
                  << " book_error=" << static_cast<int>(error.book_error) << '\n';
    }
    if (stats.first_cross) {
        const auto& cross = *stats.first_cross;
        std::cerr << "Crossed updates: " << stats.crossed_updates << "; first: locate="
                  << cross.header.locate << " timestamp=" << cross.header.timestamp
                  << " bid=" << cross.bid << " ask=" << cross.ask << '\n';
    }

    if (options.type_counts) {
        print_type_counts(file.bytes().first(parsed.offset));
    }
    if (options.stats || (options.depth == 0 && !options.type_counts && !options.resting)) {
        const auto session_event = replay.last_session_event();
        std::cout << "messages=" << parsed.message_count << " unsupported=" << parsed.unknown_message_count
                  << " symbols=" << replay.instruments().size() << " trade_prints=" << stats.trade_prints
                  << " broken_trades=" << stats.broken_trades << " errors=" << stats.errors
                  << " unknown_orders=" << stats.unknown_orders << " crossed_updates=" << stats.crossed_updates
                  << " session_event=" << (session_event == '\0' ? '-' : session_event) << '\n';
    }
    if (options.resting) {
        print_resting(replay, options.symbols);
    }
    if (options.depth != 0) {
        for (const auto& [locate, instrument] : replay.instruments()) {
            const auto symbol = trimmed_symbol(instrument.directory.symbol);
            if (!selected(options.symbols, symbol)) {
                continue;
            }
            std::cout << symbol << " locate=" << locate << '\n';
            for (const auto side : {mlab::Side::Buy, mlab::Side::Sell}) {
                std::cout << (side == mlab::Side::Buy ? "BIDS\n" : "ASKS\n");
                for (const auto& level : instrument.book.depth(side, options.depth)) {
                    std::cout << level.price << ' ' << level.total_qty << ' ' << level.order_count << '\n';
                }
            }
        }
    }
    return stats.errors == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    if (argc < 2 || !parse_options(argc, argv, options)) {
        std::cerr << "usage: mlab-replay <raw-itch-file> [--stats] [--type-counts] [--resting] "
                     "[--dump-top N [at T]] [--symbols AAPL,MSFT]\n";
        return 2;
    }
    try {
        return replay_file(argv[1], options);
    } catch (const std::system_error& error) {
        std::cerr << argv[1] << ": " << error.what() << '\n';
    } catch (const std::runtime_error& error) {
        std::cerr << argv[1] << ": " << error.what() << '\n';
    }
    return 1;
}
