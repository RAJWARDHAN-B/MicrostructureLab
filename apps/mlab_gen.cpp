#include "mlab/feed/itch/messages.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <random>
#include <string_view>
#include <system_error>

namespace {

namespace length = mlab::itch::length;
constexpr std::array kSymbol{'T', 'E', 'S', 'T', ' ', ' ', ' ', ' '};
constexpr mlab::Locate kLocate = 1;
constexpr mlab::Timestamp kNanosecondsPerSecond = 1'000'000'000ULL;

struct Options {
    std::uint64_t seed{1};
    std::uint64_t events{1000};
};

[[nodiscard]] bool parse_options(int argc, char** argv, Options& options) {
    for (int i = 2; i < argc; ++i) {
        const std::string_view option = argv[i];
        if (i + 1 == argc || (option != "--seed" && option != "--events")) {
            return false;
        }
        const std::string_view value = argv[++i];
        const auto* end = value.data() + value.size();
        auto& target = option == "--seed" ? options.seed : options.events;
        const auto result = std::from_chars(value.data(), end, target);
        if (result.ec != std::errc{} || result.ptr != end) {
            return false;
        }
    }
    return options.events > 0 && options.events <= 1'000'000'000ULL;
}

template <std::size_t Length>
struct Frame {
    std::array<char, Length + 2U> bytes{};

    Frame(char type, mlab::Locate locate, mlab::Timestamp time) {
        bytes[0] = static_cast<char>(Length >> 8U);
        bytes[1] = static_cast<char>(Length & 0xffU);
        bytes[2] = type;
        number(1, 2, locate);
        number(5, 6, time);
    }

    void number(std::size_t offset, std::size_t width, std::uint64_t value) {
        for (auto index = width; index > 0; --index) {
            bytes[2U + offset + index - 1U] = static_cast<char>(value & 0xffU);
            value >>= 8U;
        }
    }

    void text(std::size_t offset, std::string_view value) {
        std::copy(value.begin(), value.end(), bytes.data() + 2U + offset);
    }

    void symbol(std::size_t offset) { text(offset, {kSymbol.data(), kSymbol.size()}); }

    void write(std::ostream& out) const {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
};

void system_event(std::ostream& out, mlab::Timestamp time, char code) {
    Frame<length::kSystemEvent> frame{'S', 0, time};
    frame.bytes[13] = code;
    frame.write(out);
}

void generate(std::ostream& out, const Options& options) {
    system_event(out, 0, 'O');
    system_event(out, 1, 'S');
    Frame<length::kStockDirectory> directory{'R', kLocate, 2};
    directory.symbol(11);
    directory.text(19, "QN");
    directory.number(21, 4, 100);
    directory.text(25, "NC  PNN N");
    directory.text(38, "N");
    directory.write(out);
    Frame<length::kStockTradingAction> action{'H', kLocate, 3};
    action.symbol(11);
    action.text(19, "T     ");
    action.write(out);

    auto time = 34200U * kNanosecondsPerSecond;
    system_event(out, time++, 'Q');
    std::mt19937_64 random{options.seed};
    mlab::OrderId id = 0;
    std::uint64_t price = 0;
    for (std::uint64_t event = 0; event < options.events; ++event, ++time) {
        switch (event % 6U) {
            case 0: {
                const auto sample = random();
                price = 1'000'000U + sample % 100U;
                Frame<length::kAddOrder> frame{'A', kLocate, time};
                frame.number(11, 8, ++id);
                frame.text(19, (sample & 1U) == 0 ? "B" : "S");
                frame.number(20, 4, 10);
                frame.symbol(24);
                frame.number(32, 4, price);
                frame.write(out);
                break;
            }
            case 1:
            case 4: {
                Frame<length::kOrderCancel> frame{'X', kLocate, time};
                frame.number(11, 8, id);
                frame.number(19, 4, 2);
                frame.write(out);
                break;
            }
            case 2: {
                Frame<length::kOrderExecuted> frame{'E', kLocate, time};
                frame.number(11, 8, id);
                frame.number(19, 4, 3);
                frame.number(23, 8, event);
                frame.write(out);
                break;
            }
            case 3: {
                Frame<length::kOrderReplace> frame{'U', kLocate, time};
                frame.number(11, 8, id);
                frame.number(19, 8, ++id);
                frame.number(27, 4, 8);
                frame.number(31, 4, price + 1U);
                frame.write(out);
                break;
            }
            case 5: {
                Frame<length::kOrderDelete> frame{'D', kLocate, time};
                frame.number(11, 8, id);
                frame.write(out);
                break;
            }
        }
    }
    time = 57600U * kNanosecondsPerSecond;
    system_event(out, time++, 'M');
    system_event(out, time++, 'E');
    system_event(out, time, 'C');
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    if (argc < 2 || !parse_options(argc, argv, options)) {
        std::cerr << "usage: mlab-gen <output-file> [--seed N] [--events N (1..1000000000)]\n";
        return 2;
    }

    try {
        std::ofstream out;
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out.open(argv[1], std::ios::binary);
        generate(out, options);
        out.close();
    } catch (const std::ios_base::failure& error) {
        std::cerr << "Cannot write " << argv[1] << ": " << error.what() << '\n';
        return 1;
    }
}
