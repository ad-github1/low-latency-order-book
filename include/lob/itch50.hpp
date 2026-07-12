#pragma once

#include <array>
#include <algorithm>
#include <functional>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <span>
#include <string>
#include <variant>
#include <type_traits>

#include "lob/engine.hpp"

namespace lob::itch50 {

using Timestamp = std::uint64_t;

struct AddOrder {
  std::uint16_t stock_locate{};
  Timestamp timestamp{};
  OrderId order_reference{};
  Side side{};
  Quantity shares{};
  std::array<char, 8> stock{};
  Price price{};  // ITCH price4: dollars * 10,000.
  bool has_attribution{};
  std::array<char, 4> attribution{};
};

struct OrderExecuted {
  std::uint16_t stock_locate{};
  Timestamp timestamp{};
  OrderId order_reference{};
  Quantity executed_shares{};
  std::uint64_t match_number{};
  bool has_execution_price{};
  Price execution_price{};
  bool printable{true};
};

struct OrderCancel {
  std::uint16_t stock_locate{};
  Timestamp timestamp{};
  OrderId order_reference{};
  Quantity cancelled_shares{};
};

struct OrderDelete {
  std::uint16_t stock_locate{};
  Timestamp timestamp{};
  OrderId order_reference{};
};

struct OrderReplace {
  std::uint16_t stock_locate{};
  Timestamp timestamp{};
  OrderId original_reference{};
  OrderId new_reference{};
  Quantity shares{};
  Price price{};
};

struct SystemEvent {
  std::uint16_t stock_locate{};
  Timestamp timestamp{};
  char event_code{};
};

struct Unsupported {
  char type{};
  std::uint16_t stock_locate{};
  std::uint16_t length{};
};

using Message = std::variant<AddOrder, OrderExecuted, OrderCancel, OrderDelete,
                             OrderReplace, SystemEvent, Unsupported>;

struct ParseStats {
  std::uint64_t messages{};
  std::uint64_t unsupported{};
  std::uint64_t malformed{};
  std::uint64_t bytes{};
};

[[nodiscard]] std::string stock_string(const std::array<char, 8>& stock);

// Parses one ITCH message body. The two-byte Soup/file length prefix is not
// part of body. Returns false for a recognized type with an invalid length.
[[nodiscard]] bool parse_message(std::span<const std::byte> body,
                                 Message& output) noexcept;

class Parser {
 public:
  template <class Handler>
  ParseStats parse(std::istream& input, Handler&& handler) const {
    return parse_with_raw(input,
        [&](const Message& message, std::span<const std::byte>) {
          handler(message);
          return true;
        });
  }

  // The raw span is valid only for the duration of the callback. Returning
  // false stops cleanly after the current complete record.
  template <class Handler>
  ParseStats parse_with_raw(std::istream& input, Handler&& handler) const {
    ParseStats stats;
    std::array<std::byte, 65'535> body{};
    while (true) {
      std::array<unsigned char, 2> prefix{};
      input.read(reinterpret_cast<char*>(prefix.data()), 2);
      if (input.gcount() == 0 && input.eof()) break;
      if (input.gcount() != 2) {
        ++stats.malformed;
        break;
      }
      const auto length = static_cast<std::uint16_t>(
          (static_cast<std::uint16_t>(prefix[0]) << 8U) | prefix[1]);
      stats.bytes += 2;
      if (length == 0) {
        ++stats.malformed;
        continue;
      }
      input.read(reinterpret_cast<char*>(body.data()), length);
      if (input.gcount() != length) {
        ++stats.malformed;
        break;
      }
      stats.bytes += length;
      Message message;
      if (!parse_message(std::span<const std::byte>(body.data(), length),
                         message)) {
        ++stats.malformed;
        continue;
      }
      ++stats.messages;
      if (std::holds_alternative<Unsupported>(message)) ++stats.unsupported;
      if (!handler(message,
                   std::span<const std::byte>(body.data(), length)))
        break;
    }
    return stats;
  }
};

struct ReplayStats {
  std::uint64_t system_events{};
  std::uint64_t add_messages{};
  std::uint64_t adds{};
  std::uint64_t execution_messages{};
  std::uint64_t executions{};
  std::uint64_t cancel_messages{};
  std::uint64_t cancels{};
  std::uint64_t delete_messages{};
  std::uint64_t deletes{};
  std::uint64_t replace_messages{};
  std::uint64_t replaces{};
  std::uint64_t ignored{};
  std::uint64_t rejected{};
  std::uint64_t locked_or_crossed{};
  std::uint64_t executed_shares{};
  bool operator==(const ReplayStats&) const = default;
};

// Reconstructs one displayed stock. ITCH execution/cancel messages reduce the
// existing order in place, preserving queue priority; deletes remove it; a
// replace uses the new reference and loses priority as required by ITCH.
template <class Engine>
class BasicBookReplayer {
 public:
  using ExecutionSink = std::function<void(const OrderExecuted&)>;

  BasicBookReplayer(Engine& engine, std::string stock,
                    std::uint16_t stock_locate = 0,
                    ExecutionSink execution_sink = {})
      : engine_(engine), stock_(std::move(stock)), locate_(stock_locate),
        execution_sink_(std::move(execution_sink)) {}

  void process(const Message& message) {
    std::visit([this](const auto& event) { this->process_event(event); }, message);
  }
  [[nodiscard]] const ReplayStats& stats() const noexcept { return stats_; }
  [[nodiscard]] std::uint16_t stock_locate() const noexcept { return locate_; }

 private:
  static constexpr Side opposite(Side side) noexcept {
    return side == Side::Buy ? Side::Sell : Side::Buy;
  }

  [[nodiscard]] bool locked_or_crossed(Side side, Price price) const noexcept {
    const Side maker_side = opposite(side);
    return engine_.book().has_best(maker_side) &&
           (side == Side::Buy ? price >= engine_.book().best(maker_side)
                              : price <= engine_.book().best(maker_side));
  }

  bool reduce(OrderId id, Quantity quantity, bool execution) {
    if (execution) ++stats_.execution_messages;
    else ++stats_.cancel_messages;
    const auto* order = engine_.find(id);
    if (!order || quantity == 0 || quantity > order->quantity) {
      ++stats_.rejected;
      return false;
    }
    const Status status = quantity == order->quantity
        ? engine_.process({.action = Action::Cancel, .id = id})
        : engine_.process({.action = Action::Modify, .id = id,
                           .price = order->price,
                           .quantity = order->quantity - quantity});
    if (status != Status::Cancelled && status != Status::Modified) {
      ++stats_.rejected;
      return false;
    }
    if (execution) {
      ++stats_.executions;
      stats_.executed_shares += quantity;
    } else {
      ++stats_.cancels;
    }
    return true;
  }

  void process_event(const AddOrder& event) {
    if (stock_string(event.stock) != stock_) {
      ++stats_.ignored;
      return;
    }
    ++stats_.add_messages;
    if (locate_ == 0) locate_ = event.stock_locate;
    if (event.stock_locate != locate_ ||
        locked_or_crossed(event.side, event.price)) {
      ++stats_.rejected;
      if (event.stock_locate == locate_) ++stats_.locked_or_crossed;
      return;
    }
    const auto status = engine_.process(
        {.action = Action::AddResting, .id = event.order_reference,
         .side = event.side, .price = event.price,
         .quantity = event.shares});
    if (status == Status::Accepted) ++stats_.adds;
    else ++stats_.rejected;
  }

  void process_event(const OrderExecuted& event) {
    if (event.stock_locate == locate_) {
      if (reduce(event.order_reference, event.executed_shares, true) &&
          execution_sink_)
        execution_sink_(event);
    }
    else ++stats_.ignored;
  }

  void process_event(const OrderCancel& event) {
    if (event.stock_locate == locate_) reduce(event.order_reference,
                                              event.cancelled_shares, false);
    else ++stats_.ignored;
  }

  void process_event(const OrderDelete& event) {
    if (event.stock_locate != locate_) {
      ++stats_.ignored;
      return;
    }
    ++stats_.delete_messages;
    if (engine_.process({.action = Action::Cancel,
                         .id = event.order_reference}) == Status::Cancelled)
      ++stats_.deletes;
    else
      ++stats_.rejected;
  }

  void process_event(const OrderReplace& event) {
    if (event.stock_locate != locate_) {
      ++stats_.ignored;
      return;
    }
    ++stats_.replace_messages;
    const auto* original = engine_.find(event.original_reference);
    if (!original || locked_or_crossed(original->side, event.price)) {
      ++stats_.rejected;
      if (original) ++stats_.locked_or_crossed;
      return;
    }
    const Side side = original->side;
    if (engine_.process({.action = Action::Cancel,
                         .id = event.original_reference}) != Status::Cancelled) {
      ++stats_.rejected;
      return;
    }
    const auto status = engine_.process(
        {.action = Action::AddResting, .id = event.new_reference,
         .side = side, .price = event.price, .quantity = event.shares});
    if (status == Status::Accepted) ++stats_.replaces;
    else ++stats_.rejected;
  }

  void process_event(const SystemEvent&) { ++stats_.system_events; }
  void process_event(const Unsupported&) { ++stats_.ignored; }

  Engine& engine_;
  std::string stock_;
  std::uint16_t locate_{};
  ExecutionSink execution_sink_;
  ReplayStats stats_;
};

using BookReplayer = BasicBookReplayer<MatchingEngine>;

}  // namespace lob::itch50
