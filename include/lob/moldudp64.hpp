#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

namespace lob::moldudp64 {

using Session = std::array<char, 10>;

struct Header {
  Session session{};
  std::uint64_t first_sequence{};
  std::uint16_t message_count{};
};

enum class PacketStatus {
  Applied,
  Heartbeat,
  EndSession,
  Duplicate,
  Gap,
  SessionChanged,
  Malformed
};

struct Gap {
  Session session{};
  std::uint64_t expected{};
  std::uint64_t received{};
  std::uint64_t missing{};
};

struct Metrics {
  std::uint64_t packets{};
  std::uint64_t messages{};
  std::uint64_t heartbeats{};
  std::uint64_t duplicates{};
  std::uint64_t gaps{};
  std::uint64_t malformed{};
};

namespace detail {
inline std::uint16_t u16(std::span<const std::byte> bytes,
                         std::size_t offset) noexcept {
  return static_cast<std::uint16_t>(
      (std::to_integer<std::uint16_t>(bytes[offset]) << 8U) |
      std::to_integer<std::uint16_t>(bytes[offset + 1]));
}
inline std::uint64_t u64(std::span<const std::byte> bytes,
                         std::size_t offset) noexcept {
  std::uint64_t value{};
  for (std::size_t i = 0; i < 8; ++i)
    value = (value << 8U) | std::to_integer<std::uint64_t>(bytes[offset + i]);
  return value;
}
}  // namespace detail

// Validates the entire datagram before invoking the handler, preventing a
// malformed tail from causing partial application.
template <class Handler>
PacketStatus parse_packet(std::span<const std::byte> datagram, Header& header,
                          Handler&& handler) {
  if (datagram.size() < 20) return PacketStatus::Malformed;
  for (std::size_t i = 0; i < header.session.size(); ++i)
    header.session[i] = static_cast<char>(
        std::to_integer<unsigned char>(datagram[i]));
  header.first_sequence = detail::u64(datagram, 10);
  header.message_count = detail::u16(datagram, 18);
  if (header.message_count == 0)
    return datagram.size() == 20 ? PacketStatus::Heartbeat
                                 : PacketStatus::Malformed;
  if (header.message_count == std::numeric_limits<std::uint16_t>::max())
    return datagram.size() == 20 ? PacketStatus::EndSession
                                 : PacketStatus::Malformed;
  if (header.first_sequence > std::numeric_limits<std::uint64_t>::max() -
                                  header.message_count)
    return PacketStatus::Malformed;

  std::size_t offset = 20;
  for (std::uint16_t i = 0; i < header.message_count; ++i) {
    if (offset + 2 > datagram.size()) return PacketStatus::Malformed;
    const auto length = detail::u16(datagram, offset);
    offset += 2;
    if (length == 0 || offset + length > datagram.size())
      return PacketStatus::Malformed;
    offset += length;
  }
  if (offset != datagram.size()) return PacketStatus::Malformed;

  offset = 20;
  for (std::uint16_t i = 0; i < header.message_count; ++i) {
    const auto length = detail::u16(datagram, offset);
    offset += 2;
    handler(header.first_sequence + i,
            datagram.subspan(offset, length));
    offset += length;
  }
  return PacketStatus::Applied;
}

class Sequencer {
 public:
  template <class MessageHandler, class GapHandler>
  PacketStatus consume(std::span<const std::byte> datagram,
                       MessageHandler&& message_handler,
                       GapHandler&& gap_handler) {
    Header header;
    const auto validated = parse_packet(datagram, header,
        [](std::uint64_t, std::span<const std::byte>) {});
    ++metrics_.packets;
    if (validated == PacketStatus::Malformed) {
      ++metrics_.malformed;
      return validated;
    }
    if (session_ && *session_ != header.session) {
      session_ = header.session;
      expected_ = header.first_sequence;
      return PacketStatus::SessionChanged;
    }
    if (!session_) session_ = header.session;
    if (validated == PacketStatus::Heartbeat) {
      ++metrics_.heartbeats;
      if (!expected_) expected_ = header.first_sequence;
      if (header.first_sequence > *expected_) {
        const Gap gap{.session=header.session,.expected=*expected_,
                      .received=header.first_sequence,
                      .missing=header.first_sequence-*expected_};
        ++metrics_.gaps;
        gap_handler(gap);
        return PacketStatus::Gap;
      }
      return PacketStatus::Heartbeat;
    }
    if (validated == PacketStatus::EndSession) return PacketStatus::EndSession;
    if (!expected_) expected_ = header.first_sequence;
    if (header.first_sequence > *expected_) {
      const Gap gap{.session=header.session,.expected=*expected_,
                    .received=header.first_sequence,
                    .missing=header.first_sequence-*expected_};
      ++metrics_.gaps;
      gap_handler(gap);
      return PacketStatus::Gap;
    }
    const std::uint64_t packet_end = header.first_sequence +
                                     header.message_count;
    if (packet_end <= *expected_) {
      ++metrics_.duplicates;
      return PacketStatus::Duplicate;
    }
    const std::uint64_t skip = *expected_ > header.first_sequence
        ? *expected_ - header.first_sequence : 0;
    std::uint64_t index{};
    const auto status = parse_packet(datagram, header,
        [&](std::uint64_t sequence, std::span<const std::byte> message) {
          if (index++ < skip) return;
          message_handler(sequence, message);
          ++metrics_.messages;
        });
    if (status != PacketStatus::Applied) {
      ++metrics_.malformed;
      return PacketStatus::Malformed;
    }
    expected_ = packet_end;
    return PacketStatus::Applied;
  }

  void reset(Session session, std::uint64_t next_sequence) noexcept {
    session_ = session;
    expected_ = next_sequence;
  }
  [[nodiscard]] const Metrics& metrics() const noexcept { return metrics_; }
  [[nodiscard]] std::optional<std::uint64_t> expected() const noexcept {
    return expected_;
  }
  [[nodiscard]] std::optional<Session> session() const noexcept { return session_; }

 private:
  std::optional<Session> session_;
  std::optional<std::uint64_t> expected_;
  Metrics metrics_;
};

// MoldUDP64 retransmission request: session(10), sequence(8), count(2).
std::array<std::byte, 20> encode_request(const Session& session,
                                         std::uint64_t first_sequence,
                                         std::uint16_t message_count) noexcept;

}  // namespace lob::moldudp64
