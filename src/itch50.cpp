#include "lob/itch50.hpp"

#include <algorithm>
#include <type_traits>

namespace lob::itch50 {
namespace {

std::uint16_t u16(std::span<const std::byte> b, std::size_t at) noexcept {
  return (std::to_integer<std::uint16_t>(b[at]) << 8U) |
         std::to_integer<std::uint16_t>(b[at + 1]);
}

std::uint32_t u32(std::span<const std::byte> b, std::size_t at) noexcept {
  std::uint32_t result = 0;
  for (std::size_t i = 0; i < 4; ++i)
    result = (result << 8U) | std::to_integer<std::uint32_t>(b[at + i]);
  return result;
}

std::uint64_t u48(std::span<const std::byte> b, std::size_t at) noexcept {
  std::uint64_t result = 0;
  for (std::size_t i = 0; i < 6; ++i)
    result = (result << 8U) | std::to_integer<std::uint64_t>(b[at + i]);
  return result;
}

std::uint64_t u64(std::span<const std::byte> b, std::size_t at) noexcept {
  std::uint64_t result = 0;
  for (std::size_t i = 0; i < 8; ++i)
    result = (result << 8U) | std::to_integer<std::uint64_t>(b[at + i]);
  return result;
}

template <std::size_t N>
std::array<char, N> chars(std::span<const std::byte> b,
                          std::size_t at) noexcept {
  std::array<char, N> result{};
  for (std::size_t i = 0; i < N; ++i)
    result[i] = static_cast<char>(std::to_integer<unsigned char>(b[at + i]));
  return result;
}

}  // namespace

std::string stock_string(const std::array<char, 8>& stock) {
  std::string result(stock.begin(), stock.end());
  while (!result.empty() && result.back() == ' ') result.pop_back();
  return result;
}

bool parse_message(std::span<const std::byte> body, Message& output) noexcept {
  if (body.empty()) return false;
  const char type = static_cast<char>(std::to_integer<unsigned char>(body[0]));
  const std::uint16_t locate = body.size() >= 3 ? u16(body, 1)
                                                : std::uint16_t{0};
  switch (type) {
    case 'A':
    case 'F': {
      const std::size_t expected = type == 'A' ? 36 : 40;
      if (body.size() != expected) return false;
      AddOrder add{.stock_locate = locate,
                   .timestamp = u48(body, 5),
                   .order_reference = u64(body, 11),
                   .side = std::to_integer<unsigned char>(body[19]) == 'B'
                               ? Side::Buy
                               : Side::Sell,
                   .shares = u32(body, 20),
                   .stock = chars<8>(body, 24),
                   .price = static_cast<Price>(u32(body, 32)),
                   .has_attribution = type == 'F'};
      if (type == 'F') add.attribution = chars<4>(body, 36);
      output = add;
      return true;
    }
    case 'E':
    case 'C': {
      const std::size_t expected = type == 'E' ? 31 : 36;
      if (body.size() != expected) return false;
      output = OrderExecuted{.stock_locate = locate,
                             .timestamp = u48(body, 5),
                             .order_reference = u64(body, 11),
                             .executed_shares = u32(body, 19),
                             .match_number = u64(body, 23),
                             .has_execution_price = type == 'C',
                             .execution_price = type == 'C'
                                                    ? static_cast<Price>(u32(body, 32))
                                                    : 0,
                             .printable = type != 'C' ||
                                          std::to_integer<unsigned char>(body[31]) == 'Y'};
      return true;
    }
    case 'X':
      if (body.size() != 23) return false;
      output = OrderCancel{.stock_locate = locate,
                           .timestamp = u48(body, 5),
                           .order_reference = u64(body, 11),
                           .cancelled_shares = u32(body, 19)};
      return true;
    case 'D':
      if (body.size() != 19) return false;
      output = OrderDelete{.stock_locate = locate,
                           .timestamp = u48(body, 5),
                           .order_reference = u64(body, 11)};
      return true;
    case 'U':
      if (body.size() != 35) return false;
      output = OrderReplace{.stock_locate = locate,
                            .timestamp = u48(body, 5),
                            .original_reference = u64(body, 11),
                            .new_reference = u64(body, 19),
                            .shares = u32(body, 27),
                            .price = static_cast<Price>(u32(body, 31))};
      return true;
    case 'S':
      if (body.size() != 12) return false;
      output = SystemEvent{.stock_locate = locate,
                           .timestamp = u48(body, 5),
                           .event_code = static_cast<char>(
                               std::to_integer<unsigned char>(body[11]))};
      return true;
    default:
      output = Unsupported{.type = type,
                           .stock_locate = locate,
                           .length = static_cast<std::uint16_t>(body.size())};
      return true;
  }
}

}  // namespace lob::itch50
