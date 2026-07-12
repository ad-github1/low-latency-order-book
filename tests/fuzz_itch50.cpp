#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>

#include "lob/itch50.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                       std::size_t size) {
  const std::size_t body_size = size > 65'535 ? 65'535 : size;
  const auto* bytes = reinterpret_cast<const std::byte*>(data);
  lob::itch50::Message message;
  if (lob::itch50::parse_message({bytes, body_size}, message)) {
    if (const auto* add = std::get_if<lob::itch50::AddOrder>(&message))
      (void)lob::itch50::stock_string(add->stock);
  }
  std::string framed(reinterpret_cast<const char*>(data), size);
  std::istringstream input(framed);
  lob::itch50::Parser parser;
  (void)parser.parse(input, [](const lob::itch50::Message&) {});
  return 0;
}
