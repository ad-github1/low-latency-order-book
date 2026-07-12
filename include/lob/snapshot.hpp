#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <ostream>
#include <optional>
#include <string_view>

#include "lob/engine.hpp"

namespace lob {

enum class SnapshotStatus {
  Ok,
  IoError,
  BadMagic,
  UnsupportedVersion,
  ConfigurationMismatch,
  EngineNotEmpty,
  InvalidRecord,
  RestoreRejected
};

struct SnapshotMetadata {
  Price min_price{};
  Price max_price{};
  Price tick_size{};
  SelfTradePolicy self_trade_policy{};
  std::uint64_t order_count{};
  std::optional<std::uint64_t> last_sequence;
};

constexpr std::string_view to_string(SnapshotStatus status) noexcept {
  switch (status) {
    case SnapshotStatus::Ok: return "ok";
    case SnapshotStatus::IoError: return "io_error";
    case SnapshotStatus::BadMagic: return "bad_magic";
    case SnapshotStatus::UnsupportedVersion: return "unsupported_version";
    case SnapshotStatus::ConfigurationMismatch: return "configuration_mismatch";
    case SnapshotStatus::EngineNotEmpty: return "engine_not_empty";
    case SnapshotStatus::InvalidRecord: return "invalid_record";
    case SnapshotStatus::RestoreRejected: return "restore_rejected";
  }
  return "unknown";
}

namespace snapshot_detail {
inline constexpr std::array<char, 8> magic{'L','O','B','S','N','P','1','\0'};

inline bool write_bytes(std::ostream& out, const void* data, std::size_t size) {
  out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
  return static_cast<bool>(out);
}
inline bool read_bytes(std::istream& in, void* data, std::size_t size) {
  in.read(static_cast<char*>(data), static_cast<std::streamsize>(size));
  return in.gcount() == static_cast<std::streamsize>(size);
}
template <class UInt>
bool write_unsigned(std::ostream& out, UInt value) {
  std::array<unsigned char, sizeof(UInt)> bytes{};
  std::uint64_t working = static_cast<std::uint64_t>(value);
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    bytes[bytes.size() - i - 1] = static_cast<unsigned char>(working & 0xffU);
    working >>= 8U;
  }
  return write_bytes(out, bytes.data(), bytes.size());
}
template <class UInt>
bool read_unsigned(std::istream& in, UInt& value) {
  std::array<unsigned char, sizeof(UInt)> bytes{};
  if (!read_bytes(in, bytes.data(), bytes.size())) return false;
  std::uint64_t working = 0;
  for (const auto byte : bytes) working = (working << 8U) | byte;
  value = static_cast<UInt>(working);
  return true;
}
inline bool write_price(std::ostream& out, Price price) {
  return write_unsigned(out, std::bit_cast<std::uint64_t>(price));
}
inline bool read_price(std::istream& in, Price& price) {
  std::uint64_t bits{};
  if (!read_unsigned(in, bits)) return false;
  price = std::bit_cast<Price>(bits);
  return true;
}
}  // namespace snapshot_detail

inline SnapshotStatus read_snapshot_metadata(std::istream& input,
                                             SnapshotMetadata& metadata) {
  using namespace snapshot_detail;
  std::array<char, 8> found_magic{};
  if (!read_bytes(input, found_magic.data(), found_magic.size()))
    return SnapshotStatus::IoError;
  if (found_magic != magic) return SnapshotStatus::BadMagic;
  std::uint16_t version{};
  std::uint8_t policy{};
  if (!read_unsigned(input, version) || !read_price(input, metadata.min_price) ||
      !read_price(input, metadata.max_price) ||
      !read_price(input, metadata.tick_size) ||
      !read_unsigned(input, policy) ||
      !read_unsigned(input, metadata.order_count))
    return SnapshotStatus::IoError;
  if (version != 1 && version != 2) return SnapshotStatus::UnsupportedVersion;
  if (policy > static_cast<std::uint8_t>(SelfTradePolicy::DecrementBoth))
    return SnapshotStatus::InvalidRecord;
  metadata.self_trade_policy = static_cast<SelfTradePolicy>(policy);
  if (version == 2) {
    std::uint8_t has_sequence{};
    std::uint64_t sequence{};
    if (!read_unsigned(input, has_sequence) ||
        !read_unsigned(input, sequence))
      return SnapshotStatus::IoError;
    if (has_sequence > 1) return SnapshotStatus::InvalidRecord;
    if (has_sequence == 1) metadata.last_sequence = sequence;
  }
  return SnapshotStatus::Ok;
}

template <class Engine>
SnapshotStatus save_snapshot(
    const Engine& engine, std::ostream& output,
    std::optional<std::uint64_t> last_sequence = std::nullopt) {
  // Format contract: records belonging to the same (side, price) are emitted
  // and restored in head-to-tail queue order. Book implementations must keep
  // for_each_order FIFO-stable within every level; global level order may vary.
  using namespace snapshot_detail;
  if (!write_bytes(output, magic.data(), magic.size()) ||
      !write_unsigned<std::uint16_t>(output, 2) ||
      !write_price(output, engine.book().min_price()) ||
      !write_price(output, engine.book().max_price()) ||
      !write_price(output, engine.book().tick_size()) ||
      !write_unsigned<std::uint8_t>(output,
          static_cast<std::uint8_t>(engine.self_trade_policy())) ||
      !write_unsigned<std::uint64_t>(output, engine.order_count()) ||
      !write_unsigned<std::uint8_t>(output, last_sequence.has_value() ? 1 : 0) ||
      !write_unsigned<std::uint64_t>(output, last_sequence.value_or(0)))
    return SnapshotStatus::IoError;
  bool ok = true;
  engine.book().for_each_order([&](const OrderNode& order) {
    if (!ok) return;
    ok = write_unsigned<std::uint64_t>(output, order.id) &&
         write_unsigned<std::uint64_t>(output, order.owner_id) &&
         write_unsigned<std::uint8_t>(output, static_cast<std::uint8_t>(order.side)) &&
         write_price(output, order.price) &&
         write_unsigned<std::uint32_t>(output, order.quantity);
  });
  return ok ? SnapshotStatus::Ok : SnapshotStatus::IoError;
}

template <class Engine>
SnapshotStatus load_snapshot(Engine& engine, std::istream& input) {
  using namespace snapshot_detail;
  if (engine.order_count() != 0) return SnapshotStatus::EngineNotEmpty;
  SnapshotMetadata metadata;
  const auto metadata_status = read_snapshot_metadata(input, metadata);
  if (metadata_status != SnapshotStatus::Ok) return metadata_status;
  if (metadata.min_price != engine.book().min_price() ||
      metadata.max_price != engine.book().max_price() ||
      metadata.tick_size != engine.book().tick_size() ||
      metadata.self_trade_policy != engine.self_trade_policy())
    return SnapshotStatus::ConfigurationMismatch;
  for (std::uint64_t i = 0; i < metadata.order_count; ++i) {
    std::uint64_t id{}, owner{};
    std::uint8_t side{};
    Price price{};
    std::uint32_t quantity{};
    if (!read_unsigned(input, id) || !read_unsigned(input, owner) ||
        !read_unsigned(input, side) || !read_price(input, price) ||
        !read_unsigned(input, quantity))
      return SnapshotStatus::IoError;
    if (side > 1 || quantity == 0 || !engine.book().valid(price))
      return SnapshotStatus::InvalidRecord;
    const Side order_side = static_cast<Side>(side);
    const Side maker_side = order_side == Side::Buy ? Side::Sell : Side::Buy;
    if (engine.book().has_best(maker_side) &&
        (order_side == Side::Buy ? price >= engine.book().best(maker_side)
                                 : price <= engine.book().best(maker_side)))
      return SnapshotStatus::InvalidRecord;
    const auto status = engine.process(
        {.action = Action::AddResting, .id = id,
         .side = order_side, .price = price,
         .quantity = quantity, .owner_id = owner});
    if (status != Status::Accepted) return SnapshotStatus::RestoreRejected;
  }
  return engine.order_count() == metadata.order_count
      ? SnapshotStatus::Ok : SnapshotStatus::InvalidRecord;
}

}  // namespace lob
