#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace lob {

template <class T, std::size_t Capacity>
class SpscQueue {
  static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0,
                "SPSC capacity must be a power of two");
  static_assert(std::is_default_constructible_v<T>);

 public:
  bool try_push(const T& value) noexcept(std::is_nothrow_copy_assignable_v<T>) {
    const auto tail = tail_.value.load(std::memory_order_relaxed);
    const auto head = head_.value.load(std::memory_order_acquire);
    if (tail - head == Capacity) return false;
    slots_[tail & mask_] = value;
    tail_.value.store(tail + 1, std::memory_order_release);
    return true;
  }

  bool try_push(T&& value) noexcept(std::is_nothrow_move_assignable_v<T>) {
    const auto tail = tail_.value.load(std::memory_order_relaxed);
    const auto head = head_.value.load(std::memory_order_acquire);
    if (tail - head == Capacity) return false;
    slots_[tail & mask_] = std::move(value);
    tail_.value.store(tail + 1, std::memory_order_release);
    return true;
  }

  bool try_pop(T& output) noexcept(std::is_nothrow_move_assignable_v<T>) {
    const auto head = head_.value.load(std::memory_order_relaxed);
    const auto tail = tail_.value.load(std::memory_order_acquire);
    if (head == tail) return false;
    output = std::move(slots_[head & mask_]);
    head_.value.store(head + 1, std::memory_order_release);
    return true;
  }

  [[nodiscard]] std::size_t size_approx() const noexcept {
    const auto tail = tail_.value.load(std::memory_order_acquire);
    const auto head = head_.value.load(std::memory_order_acquire);
    return tail - head;
  }
  static constexpr std::size_t capacity() noexcept { return Capacity; }

 private:
  static constexpr std::size_t mask_ = Capacity - 1;
  struct alignas(64) Cursor { std::atomic<std::size_t> value{}; };
  Cursor head_;
  Cursor tail_;
  std::array<T, Capacity> slots_{};
};

}  // namespace lob
