#include <chrono>
#include <cstdint>
#include <iostream>
#include <string_view>

#include "lob/hdr_histogram.hpp"
#include "lob/linear_tick_book.hpp"
#include "lob/tick_book.hpp"

#if defined(__x86_64__) || defined(_M_X64)
#include <x86intrin.h>
static inline std::uint64_t ticks() noexcept {
  unsigned aux;
  _mm_lfence();
  const auto result = __rdtscp(&aux);
  _mm_lfence();
  return result;
}
static constexpr std::string_view timing_unit = "cycles";
#else
static inline std::uint64_t ticks() noexcept {
  return std::chrono::steady_clock::now().time_since_epoch().count();
}
static constexpr std::string_view timing_unit = "clock_ticks";
#endif

template <class Book>
lob::HdrHistogram measure(std::size_t gap, std::uint64_t& checksum) {
  using namespace lob;
  Book book(1, static_cast<Price>(gap + 1), 1);
  OrderNode low{.id = 1, .price = 1, .quantity = 1, .side = Side::Buy};
  OrderNode top{.id = 2, .price = static_cast<Price>(gap + 1),
                .quantity = 1, .side = Side::Buy};
  book.level(Side::Buy, low.price).push_back(&low);
  book.on_add(Side::Buy, low.price, true);
  auto& top_level = book.level(Side::Buy, top.price);
  top_level.push_back(&top);
  book.on_add(Side::Buy, top.price, true);

  HdrHistogram histogram;
  for (int i = 0; i < 20'000; ++i) {
    top_level.erase(&top);
    const auto begin = ticks();
    book.on_empty(Side::Buy, top.price);
    const auto end = ticks();
    histogram.record(end - begin);
    checksum += static_cast<std::uint64_t>(book.best(Side::Buy));
    top_level.push_back(&top);
    book.on_add(Side::Buy, top.price, true);
  }
  return histogram;
}

void print(std::string_view implementation, std::size_t gap,
           const lob::HdrHistogram& histogram) {
  std::cout << implementation << " gap=" << gap << ' ' << timing_unit
            << " p50=" << histogram.percentile(50)
            << " p99=" << histogram.percentile(99)
            << " p99.9=" << histogram.percentile(99.9)
            << " max=" << histogram.max() << '\n';
}

int main() {
  std::uint64_t checksum = 0;
  for (const std::size_t gap : {1'000U, 10'000U, 100'000U, 199'999U}) {
    auto before = measure<lob::LinearTickBook>(gap, checksum);
    auto after = measure<lob::TickBook>(gap, checksum);
    print("linear_before", gap, before);
    print("bitmap_after", gap, after);
  }
  std::cout << "checksum=" << checksum << '\n';
}
