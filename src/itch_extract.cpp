#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <span>
#include <string>
#include <type_traits>

#include "lob/itch50.hpp"

int main(int argc, char** argv) {
  using namespace lob::itch50;
  if (argc < 3) {
    std::cerr << "usage: lob_itch_extract <stock> <output-file> [max-messages] [--allow-truncated-input]\n"
              << "Reads decompressed length-prefixed ITCH from stdin.\n";
    return 1;
  }
  const std::string stock = argv[1];
  const std::uint64_t limit = argc >= 4
      ? std::strtoull(argv[3], nullptr, 10) : 100'000;
  const bool allow_truncated = argc >= 5 &&
      std::string_view(argv[4]) == "--allow-truncated-input";
  std::ofstream output(argv[2], std::ios::binary);
  if (!output || limit == 0) return 1;
  std::uint16_t locate{};
  std::uint64_t written{};
  Parser parser;
  const auto stats = parser.parse_with_raw(
      std::cin, [&](const Message& message, std::span<const std::byte> raw) {
        std::visit([&](const auto& event) {
          using Event = std::decay_t<decltype(event)>;
          if constexpr (std::is_same_v<Event, AddOrder>) {
            if (locate == 0 && stock_string(event.stock) == stock)
              locate = event.stock_locate;
          }
          if (locate == 0 || event.stock_locate != locate) return;
          const auto length = static_cast<std::uint16_t>(raw.size());
          const unsigned char prefix[2]{
              static_cast<unsigned char>(length >> 8U),
              static_cast<unsigned char>(length & 0xffU)};
          output.write(reinterpret_cast<const char*>(prefix), 2);
          output.write(reinterpret_cast<const char*>(raw.data()),
                       static_cast<std::streamsize>(raw.size()));
          ++written;
        }, message);
        return written < limit;
      });
  std::cerr << "stock=" << stock << " locate=" << locate
            << " scanned=" << stats.messages << " written=" << written
            << " malformed=" << stats.malformed << '\n';
  return locate != 0 && written != 0 &&
         (stats.malformed == 0 || allow_truncated) ? 0 : 2;
}
