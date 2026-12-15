#include "mlab/feed/itch/itch_to_book.hpp"
#include "mlab/feed/itch/parser.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    mlab::itch::ItchToBook replay;
    const auto bytes = std::as_bytes(std::span{data, size});
    static_cast<void>(mlab::itch::Parser{}.parse(bytes, replay));
    return 0;
}
