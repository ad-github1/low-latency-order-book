#include "lob/moldudp64.hpp"

namespace lob::moldudp64 {

std::array<std::byte, 20> encode_request(const Session& session,
                                         std::uint64_t first_sequence,
                                         std::uint16_t message_count) noexcept {
  std::array<std::byte, 20> result{};
  for (std::size_t i = 0; i < session.size(); ++i)
    result[i] = static_cast<std::byte>(session[i]);
  for (std::size_t i = 0; i < 8; ++i) {
    result[17 - i] = static_cast<std::byte>(first_sequence & 0xffU);
    first_sequence >>= 8U;
  }
  result[18] = static_cast<std::byte>(message_count >> 8U);
  result[19] = static_cast<std::byte>(message_count & 0xffU);
  return result;
}

}  // namespace lob::moldudp64
