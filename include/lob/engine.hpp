#pragma once

#include <cstddef>

#include "lob/id_index.hpp"
#include "lob/pool.hpp"
#include "lob/tick_book.hpp"

namespace lob {

struct NullTradeSink {
  constexpr void operator()(const Trade&) const noexcept {}
};

struct NullPreventionSink {
  constexpr void operator()(const SelfTradePrevention&) const noexcept {}
};

template <class Book = TickBook>
class BasicMatchingEngine {
 public:
  BasicMatchingEngine(Price min_price, Price max_price, Price tick,
                      std::size_t capacity,
                      SelfTradePolicy self_trade_policy = SelfTradePolicy::Allow)
      : book_(min_price, max_price, tick),
        pool_(capacity), index_(capacity), self_trade_policy_(self_trade_policy) {}

  template <class TradeSink = NullTradeSink,
            class PreventionSink = NullPreventionSink>
  Status process(const Command& command, TradeSink&& trade_sink = {},
                 PreventionSink&& prevention_sink = {})
      noexcept(Book::operations_noexcept) {
    switch (command.action) {
      case Action::New: return add(command, trade_sink, prevention_sink);
      case Action::Cancel: return cancel(command.id);
      case Action::Modify: return modify(command, trade_sink, prevention_sink);
      case Action::AddResting: return add_resting(command);
    }
    return Status::RejectedUnknown;
  }

  [[nodiscard]] const Book& book() const noexcept { return book_; }
  [[nodiscard]] std::size_t order_count() const noexcept { return index_.size(); }
  [[nodiscard]] const OrderNode* find(OrderId id) const noexcept {
    return index_.find(id);
  }
  [[nodiscard]] SelfTradePolicy self_trade_policy() const noexcept {
    return self_trade_policy_;
  }

 private:
  static constexpr Side opposite(Side side) noexcept {
    return side == Side::Buy ? Side::Sell : Side::Buy;
  }
  static constexpr bool crosses(Side side, Price limit,
                                Price resting) noexcept {
    return side == Side::Buy ? limit >= resting : limit <= resting;
  }

  [[nodiscard]] Status validate_new(const Command& command) const noexcept {
    if (command.quantity == 0) [[unlikely]] return Status::RejectedQuantity;
    if (!book_.valid(command.price)) [[unlikely]] return Status::RejectedPrice;
    if (index_.find(command.id)) [[unlikely]] return Status::RejectedDuplicate;
    return Status::Accepted;
  }

  Status rest(const Command& command, Quantity quantity)
      noexcept(Book::operations_noexcept) {
    auto* node = pool_.acquire();
    if (!node) [[unlikely]] return Status::RejectedCapacity;
    *node = {.id = command.id, .owner_id = command.owner_id,
             .price = command.price, .quantity = quantity,
             .side = command.side};
    try {
      auto& level = book_.level(command.side, command.price);
      if (!index_.insert(command.id, node)) [[unlikely]] {
        pool_.release(node);
        book_.discard_empty_level(command.side, command.price);
        return Status::RejectedCapacity;
      }
      const bool was_empty = level.empty();
      level.push_back(node);
      book_.on_add(command.side, command.price, was_empty);
      return Status::Accepted;
    } catch (...) {
      pool_.release(node);
      throw;
    }
  }

  Status add_resting(const Command& command) noexcept(Book::operations_noexcept) {
    const auto validation = validate_new(command);
    if (validation != Status::Accepted) return validation;
    return rest(command, command.quantity);
  }

  template <class TradeSink, class PreventionSink>
  Status add(const Command& command, TradeSink& trade_sink,
             PreventionSink& prevention_sink) noexcept(Book::operations_noexcept) {
    const auto validation = validate_new(command);
    if (validation != Status::Accepted) return validation;
    Quantity remaining = command.quantity;
    bool self_trade_prevented = false;
    const Side maker_side = opposite(command.side);
    while (remaining && book_.has_best(maker_side) &&
           crosses(command.side, command.price, book_.best(maker_side))) {
      const Price trade_price = book_.best(maker_side);
      auto& level = book_.level(maker_side, trade_price);
      auto* maker = level.head;
      if (self_trade_policy_ != SelfTradePolicy::Allow &&
          command.owner_id != 0 && command.owner_id == maker->owner_id) [[unlikely]] {
        if (self_trade_policy_ == SelfTradePolicy::CancelAggressor)
        {
          prevention_sink(SelfTradePrevention{
              .action=SelfTradeAction::CancelAggressor,
              .resting_id=maker->id,.aggressor_id=command.id,
              .owner_id=command.owner_id,.price=trade_price,
              .quantity=remaining});
          return Status::SelfTradePrevented;
        }
        if (self_trade_policy_ == SelfTradePolicy::CancelResting) {
          prevention_sink(SelfTradePrevention{
              .action=SelfTradeAction::CancelResting,
              .resting_id=maker->id,.aggressor_id=command.id,
              .owner_id=command.owner_id,.price=trade_price,
              .quantity=maker->quantity});
          level.erase(maker);
          index_.erase(maker->id);
          pool_.release(maker);
          if (level.empty()) book_.on_empty(maker_side, trade_price);
          continue;
        }
        const Quantity prevented = remaining < maker->quantity
                                     ? remaining : maker->quantity;
        prevention_sink(SelfTradePrevention{
            .action=SelfTradeAction::DecrementBoth,
            .resting_id=maker->id,.aggressor_id=command.id,
            .owner_id=command.owner_id,.price=trade_price,
            .quantity=prevented});
        remaining -= prevented;
        maker->quantity -= prevented;
        level.total -= prevented;
        self_trade_prevented = true;
        if (maker->quantity == 0) {
          level.erase(maker);
          index_.erase(maker->id);
          pool_.release(maker);
          if (level.empty()) book_.on_empty(maker_side, trade_price);
        }
        continue;
      }
      const Quantity executed = remaining < maker->quantity
                                    ? remaining : maker->quantity;
      trade_sink(Trade{.maker_id = maker->id, .taker_id = command.id,
                       .price = trade_price, .quantity = executed});
      remaining -= executed;
      maker->quantity -= executed;
      level.total -= executed;
      if (maker->quantity == 0) {
        level.erase(maker);
        index_.erase(maker->id);
        pool_.release(maker);
        if (level.empty()) book_.on_empty(maker_side, trade_price);
      }
    }
    if (remaining == 0)
      return self_trade_prevented ? Status::SelfTradePrevented : Status::Filled;
    return rest(command, remaining);
  }

  Status cancel(OrderId id) noexcept(Book::operations_noexcept) {
    auto* node = index_.find(id);
    if (!node) [[unlikely]] return Status::RejectedUnknown;
    auto& level = book_.level(node->side, node->price);
    const Side side = node->side;
    const Price price = node->price;
    level.erase(node);
    index_.erase(id);
    if (level.empty()) book_.on_empty(side, price);
    pool_.release(node);
    return Status::Cancelled;
  }

  template <class TradeSink, class PreventionSink>
  Status modify(const Command& command, TradeSink& trade_sink,
                PreventionSink& prevention_sink) noexcept(Book::operations_noexcept) {
    auto* node = index_.find(command.id);
    if (!node) return Status::RejectedUnknown;
    if (command.quantity == 0) return cancel(command.id);
    if (!book_.valid(command.price)) return Status::RejectedPrice;
    if (command.price == node->price && command.quantity <= node->quantity) {
      auto& level = book_.level(node->side, node->price);
      level.total -= node->quantity - command.quantity;
      node->quantity = command.quantity;
      return Status::Modified;
    }
    const Side side = node->side;
    const OwnerId owner_id = node->owner_id;
    cancel(command.id);  // Releases one slot before replacement acquisition.
    Command replacement{.action = Action::New, .id = command.id,
                        .side = side, .price = command.price,
                        .quantity = command.quantity, .owner_id = owner_id};
    const auto result = add(replacement, trade_sink, prevention_sink);
    return result == Status::Accepted ? Status::Modified : result;
  }

  Book book_;
  OrderPool pool_;
  IdIndex index_;
  SelfTradePolicy self_trade_policy_;
};

using MatchingEngine = BasicMatchingEngine<TickBook>;

}  // namespace lob
