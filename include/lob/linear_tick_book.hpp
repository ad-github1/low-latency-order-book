#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

#include "lob/node.hpp"

namespace lob {

// The original implementation retained only as a pathological-gap benchmark
// baseline. Production code uses TickBook's hierarchical occupancy bitmap.
class LinearTickBook {
 public:
  static constexpr bool operations_noexcept = true;
  LinearTickBook(Price min_price, Price max_price, Price tick)
      : min_(min_price), max_(max_price), tick_(tick),
        levels_(level_count(min_price, max_price, tick)),
        best_ask_(static_cast<std::int64_t>(levels_.size())) {}

  [[nodiscard]] bool valid(Price p) const noexcept {
    return p >= min_ && p <= max_ && (p - min_) % tick_ == 0;
  }
  Level& level(Side s, Price p) noexcept { return levels_[index(p)].side[s == Side::Sell]; }
  const Level& level(Side s, Price p) const noexcept { return levels_[index(p)].side[s == Side::Sell]; }
  void on_add(Side s, Price p, bool was_empty) noexcept {
    const auto i = static_cast<std::int64_t>(index(p));
    if (was_empty) ++active_[s == Side::Sell];
    if (s == Side::Buy) { if (i > best_bid_) best_bid_ = i; }
    else if (i < best_ask_) best_ask_ = i;
  }
  void on_empty(Side s, Price p) noexcept {
    const auto old = static_cast<std::int64_t>(index(p));
    auto& active = active_[s == Side::Sell];
    --active;
    if (active == 0) {
      if (s == Side::Buy) best_bid_ = -1;
      else best_ask_ = static_cast<std::int64_t>(levels_.size());
      return;
    }
    if (s == Side::Buy && old == best_bid_) {
      do { --best_bid_; } while (best_bid_ >= 0 && levels_[best_bid_].side[0].empty());
    } else if (s == Side::Sell && old == best_ask_) {
      do { ++best_ask_; } while (best_ask_ < static_cast<std::int64_t>(levels_.size()) && levels_[best_ask_].side[1].empty());
    }
  }
  void discard_empty_level(Side, Price) noexcept {}
  [[nodiscard]] bool has_best(Side s) const noexcept {
    return s == Side::Buy ? best_bid_ >= 0 : best_ask_ < static_cast<std::int64_t>(levels_.size());
  }
  [[nodiscard]] Price best(Side s) const noexcept {
    return min_ + (s == Side::Buy ? best_bid_ : best_ask_) * tick_;
  }

 private:
  struct BothSides { Level side[2]; };
  static std::size_t level_count(Price min_price, Price max_price, Price tick) {
    if (tick <= 0 || max_price < min_price)
      throw std::invalid_argument("invalid linear-book price configuration");
    const auto span = static_cast<std::uint64_t>(max_price) -
                      static_cast<std::uint64_t>(min_price);
    const auto count = span / static_cast<std::uint64_t>(tick) + 1;
    if (count == 0 || count > std::numeric_limits<std::size_t>::max())
      throw std::length_error("linear-book range is too large");
    return static_cast<std::size_t>(count);
  }
  [[nodiscard]] std::size_t index(Price p) const noexcept {
    return static_cast<std::size_t>((p - min_) / tick_);
  }
  Price min_, max_, tick_;
  std::vector<BothSides> levels_;
  std::int64_t best_bid_{-1};
  std::int64_t best_ask_;
  std::size_t active_[2]{};
};

}  // namespace lob
