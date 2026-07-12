#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>

#include "lob/spsc_queue.hpp"

namespace {
using namespace lob;

TEST(SpscQueue, ReportsFullAndEmptyWithoutOverwriting) {
  SpscQueue<std::uint64_t, 4> queue;
  std::uint64_t value{};
  EXPECT_FALSE(queue.try_pop(value));
  EXPECT_TRUE(queue.try_push(1)); EXPECT_TRUE(queue.try_push(2));
  EXPECT_TRUE(queue.try_push(3)); EXPECT_TRUE(queue.try_push(4));
  EXPECT_FALSE(queue.try_push(5));
  for (std::uint64_t expected=1; expected<=4; ++expected) {
    ASSERT_TRUE(queue.try_pop(value)); EXPECT_EQ(value, expected);
  }
  EXPECT_FALSE(queue.try_pop(value));
}

TEST(SpscQueue, PublishesFullyWrittenSlotsAcrossThreads) {
  constexpr std::uint64_t count = 500'000;
  SpscQueue<std::uint64_t, 1024> queue;
  std::atomic<bool> failed{false};
  std::thread producer([&] {
    for (std::uint64_t i=1; i<=count; ++i)
      while (!queue.try_push(i)) std::this_thread::yield();
  });
  std::thread consumer([&] {
    for (std::uint64_t expected=1; expected<=count; ++expected) {
      std::uint64_t value{};
      while (!queue.try_pop(value)) std::this_thread::yield();
      if (value != expected) failed.store(true, std::memory_order_relaxed);
    }
  });
  producer.join(); consumer.join();
  EXPECT_FALSE(failed.load());
  EXPECT_EQ(queue.size_approx(), 0u);
}

}  // namespace
