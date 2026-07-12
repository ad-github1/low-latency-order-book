#pragma once

#include <cstdint>
#include <limits>
#include <optional>

namespace lob {

enum class SequenceStatus { Accepted, Gap, DuplicateOrOld, InvalidCount };

struct SequenceGap {
  std::uint64_t expected{};
  std::uint64_t received{};
  std::uint64_t missing{};
};

// Tracks the sequence carried by a transport envelope such as MoldUDP64.
// ITCH's two-byte tracking number is deliberately not treated as a sequence.
class SequenceTracker {
 public:
  SequenceStatus accept(std::uint64_t first_sequence,
                        std::uint32_t message_count = 1) noexcept {
    if (message_count == 0) return SequenceStatus::InvalidCount;
    if (first_sequence > std::numeric_limits<std::uint64_t>::max() - message_count)
      return SequenceStatus::InvalidCount;
    if (!expected_) {
      expected_ = first_sequence + message_count;
      return SequenceStatus::Accepted;
    }
    if (first_sequence < *expected_) return SequenceStatus::DuplicateOrOld;
    if (first_sequence > *expected_) {
      gap_ = SequenceGap{.expected = *expected_, .received = first_sequence,
                         .missing = first_sequence - *expected_};
      return SequenceStatus::Gap;
    }
    expected_ = first_sequence + message_count;
    gap_.reset();
    return SequenceStatus::Accepted;
  }

  void resynchronize(std::uint64_t next_sequence) noexcept {
    expected_ = next_sequence;
    gap_.reset();
  }
  [[nodiscard]] std::optional<std::uint64_t> expected() const noexcept {
    return expected_;
  }
  [[nodiscard]] std::optional<SequenceGap> gap() const noexcept { return gap_; }

 private:
  std::optional<std::uint64_t> expected_;
  std::optional<SequenceGap> gap_;
};

}  // namespace lob
