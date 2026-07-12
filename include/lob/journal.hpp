#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

namespace lob {

enum class JournalStatus {
  Ok,
  End,
  IoError,
  BadMagic,
  InvalidLength,
  ChecksumMismatch,
  NonMonotonicSequence
};

struct JournalRecord {
  std::uint64_t sequence{};
  std::vector<std::byte> payload;
};

std::uint32_t crc32c(std::span<const std::byte> data) noexcept;

class JournalWriter {
 public:
  explicit JournalWriter(const std::string& path);
  ~JournalWriter();
  JournalWriter(const JournalWriter&) = delete;
  JournalWriter& operator=(const JournalWriter&) = delete;

  JournalStatus append(std::uint64_t sequence,
                       std::span<const std::byte> payload,
                       bool durable = false) noexcept;
  JournalStatus flush(bool durable = true) noexcept;
  [[nodiscard]] bool good() const noexcept { return file_ != nullptr; }

 private:
  std::FILE* file_{};
  std::uint64_t last_sequence_{};
  bool has_sequence_{};
};

class JournalReader {
 public:
  explicit JournalReader(const std::string& path);
  ~JournalReader();
  JournalReader(const JournalReader&) = delete;
  JournalReader& operator=(const JournalReader&) = delete;

  JournalStatus next(JournalRecord& record) noexcept;
  [[nodiscard]] JournalStatus status() const noexcept { return status_; }

  template <class Handler>
  JournalStatus replay_after(std::uint64_t sequence, Handler&& handler) {
    JournalRecord record;
    while (true) {
      const auto result = next(record);
      if (result == JournalStatus::End) return JournalStatus::Ok;
      if (result != JournalStatus::Ok) return result;
      if (record.sequence > sequence) handler(record);
    }
  }

 private:
  std::FILE* file_{};
  JournalStatus status_{JournalStatus::Ok};
  std::uint64_t last_sequence_{};
  bool has_sequence_{};
};

}  // namespace lob
