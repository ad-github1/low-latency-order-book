#pragma once

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

#include "lob/node.hpp"

namespace lob {

// Direct-addressed price levels plus a hierarchical occupancy bitmap.
// Layer 0 has one bit per price tick. Every higher layer has one bit per
// non-empty word in the layer below, so best-price recovery touches at most
// O(log_64(price_range)) words rather than scanning a data-dependent gap.
class TickBook {
 public:
  static constexpr bool operations_noexcept = true;
  TickBook(Price min_price, Price max_price, Price tick)
      : min_(min_price), max_(max_price), tick_(tick),
        levels_(level_count(min_price, max_price, tick)),
        best_ask_(static_cast<std::int64_t>(levels_.size())) {
    for (auto& side : occupied_) {
      std::size_t bits = levels_.size();
      do {
        side.emplace_back((bits + 63) / 64);
        bits = side.back().size();
      } while (bits > 1);
    }
  }

  [[nodiscard]] bool valid(Price price) const noexcept {
    return price >= min_ && price <= max_ && (price - min_) % tick_ == 0;
  }

  Level& level(Side side, Price price) noexcept {
    return levels_[index(price)].side[side == Side::Sell];
  }

  const Level& level(Side side, Price price) const noexcept {
    return levels_[index(price)].side[side == Side::Sell];
  }

  void on_add(Side side, Price price, bool was_empty) noexcept {
    const auto i = index(price);
    if (was_empty) {
      set_occupied(side, i);
      ++active_[side == Side::Sell];
    }
    if (side == Side::Buy) {
      if (static_cast<std::int64_t>(i) > best_bid_)
        best_bid_ = static_cast<std::int64_t>(i);
    } else if (static_cast<std::int64_t>(i) < best_ask_) {
      best_ask_ = static_cast<std::int64_t>(i);
    }
  }

  void on_empty(Side side, Price price) noexcept {
    const auto old = index(price);
    clear_occupied(side, old);
    auto& active = active_[side == Side::Sell];
    --active;
    if (active == 0) {
      if (side == Side::Buy) best_bid_ = -1;
      else best_ask_ = static_cast<std::int64_t>(levels_.size());
      return;
    }
    if (side == Side::Buy && static_cast<std::int64_t>(old) == best_bid_) {
      const auto recovered = previous_set(occupied_[0], 0, old);
      assert(recovered.has_value());
      best_bid_ = static_cast<std::int64_t>(*recovered);
    } else if (side == Side::Sell && static_cast<std::int64_t>(old) == best_ask_) {
      const auto recovered = next_set(occupied_[1], 0, old);
      assert(recovered.has_value());
      best_ask_ = static_cast<std::int64_t>(*recovered);
    }
  }
  void discard_empty_level(Side, Price) noexcept {}

  [[nodiscard]] bool has_best(Side side) const noexcept {
    return side == Side::Buy ? best_bid_ >= 0
                             : best_ask_ < static_cast<std::int64_t>(levels_.size());
  }

  [[nodiscard]] Price best(Side side) const noexcept {
    return min_ + (side == Side::Buy ? best_bid_ : best_ask_) * tick_;
  }

  [[nodiscard]] Price min_price() const noexcept { return min_; }
  [[nodiscard]] Price max_price() const noexcept { return max_; }
  [[nodiscard]] Price tick_size() const noexcept { return tick_; }

  template <class Visitor>
  void for_each_order(Visitor&& visitor) const {
    for (const auto& both : levels_) {
      for (const auto& level : both.side) {
        for (auto* order = level.head; order; order = order->next)
          visitor(*order);
      }
    }
  }

 private:
  struct BothSides { Level side[2]; };
  using Bitmap = std::vector<std::vector<std::uint64_t>>;

  static std::size_t level_count(Price min_price, Price max_price, Price tick) {
    if (tick <= 0 || max_price < min_price)
      throw std::invalid_argument("invalid tick-book price configuration");
    const auto span = static_cast<std::uint64_t>(max_price) -
                      static_cast<std::uint64_t>(min_price);
    const auto count = span / static_cast<std::uint64_t>(tick) + 1;
    if (count == 0 || count > std::numeric_limits<std::size_t>::max())
      throw std::length_error("tick-book range is too large");
    return static_cast<std::size_t>(count);
  }

  [[nodiscard]] std::size_t index(Price price) const noexcept {
    return static_cast<std::size_t>((price - min_) / tick_);
  }

  void set_occupied(Side side, std::size_t bit_index) noexcept {
    auto& bitmap = occupied_[side == Side::Sell];
    for (auto& layer : bitmap) {
      const auto word_index = bit_index / 64;
      const auto mask = std::uint64_t{1} << (bit_index % 64);
      const bool word_was_nonempty = layer[word_index] != 0;
      layer[word_index] |= mask;
      if (word_was_nonempty) break;
      bit_index = word_index;
    }
  }

  void clear_occupied(Side side, std::size_t bit_index) noexcept {
    auto& bitmap = occupied_[side == Side::Sell];
    for (auto& layer : bitmap) {
      const auto word_index = bit_index / 64;
      layer[word_index] &= ~(std::uint64_t{1} << (bit_index % 64));
      if (layer[word_index] != 0) break;
      bit_index = word_index;
    }
  }

  static std::optional<std::size_t> previous_set(
      const Bitmap& bitmap, std::size_t layer_index,
      std::size_t before) noexcept {
    if (before == 0) return std::nullopt;
    const auto& layer = bitmap[layer_index];
    const auto position = before - 1;
    const auto word_index = position / 64;
    const auto bit = position % 64;
    const auto low_mask = bit == 63 ? ~std::uint64_t{0}
                                    : (std::uint64_t{1} << (bit + 1)) - 1;
    const auto candidates = layer[word_index] & low_mask;
    if (candidates != 0) {
      return word_index * 64 + (63U - std::countl_zero(candidates));
    }
    if (layer_index + 1 == bitmap.size()) return std::nullopt;
    const auto previous_word = previous_set(bitmap, layer_index + 1, word_index);
    if (!previous_word) return std::nullopt;
    const auto word = layer[*previous_word];
    return *previous_word * 64 + (63U - std::countl_zero(word));
  }

  static std::optional<std::size_t> next_set(
      const Bitmap& bitmap, std::size_t layer_index,
      std::size_t after) noexcept {
    const auto& layer = bitmap[layer_index];
    const auto position = after + 1;
    if (position >= layer.size() * 64) return std::nullopt;
    const auto word_index = position / 64;
    const auto bit = position % 64;
    const auto candidates = layer[word_index] & (~std::uint64_t{0} << bit);
    if (candidates != 0) {
      return word_index * 64 + std::countr_zero(candidates);
    }
    if (layer_index + 1 == bitmap.size()) return std::nullopt;
    const auto next_word = next_set(bitmap, layer_index + 1, word_index);
    if (!next_word) return std::nullopt;
    const auto word = layer[*next_word];
    return *next_word * 64 + std::countr_zero(word);
  }

  Price min_;
  Price max_;
  Price tick_;
  std::vector<BothSides> levels_;
  Bitmap occupied_[2];
  std::int64_t best_bid_{-1};
  std::int64_t best_ask_;
  std::size_t active_[2]{};
};

}  // namespace lob
