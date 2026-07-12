#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "lob/journal.hpp"

namespace {
using namespace lob;

std::string temporary_path(const char* name){return std::string("/tmp/")+name;}

TEST(Journal, DurableRoundTripAndResumeSequence) {
  const auto path=temporary_path("lob-journal-roundtrip.bin");
  {JournalWriter writer(path);ASSERT_TRUE(writer.good());
   const std::array<std::byte,2>a{std::byte{1},std::byte{2}};
   const std::array<std::byte,1>b{std::byte{3}};
   const std::array<std::byte,3>c{std::byte{4},std::byte{5},std::byte{6}};
   EXPECT_EQ(writer.append(100,a),JournalStatus::Ok);
   EXPECT_EQ(writer.append(101,b),JournalStatus::Ok);
   EXPECT_EQ(writer.append(102,c,true),JournalStatus::Ok);}
  JournalReader reader(path);std::vector<std::uint64_t>sequences;
  EXPECT_EQ(reader.replay_after(100,[&](const JournalRecord&record){sequences.push_back(record.sequence);}),JournalStatus::Ok);
  EXPECT_EQ(sequences,(std::vector<std::uint64_t>{101,102}));
  std::remove(path.c_str());
}

TEST(Journal, RejectsNonMonotonicAppendAndPayloadCorruption) {
  const auto path=temporary_path("lob-journal-corrupt.bin");
  {JournalWriter writer(path);const std::array<std::byte,1>payload{std::byte{7}};
   ASSERT_EQ(writer.append(1,payload,true),JournalStatus::Ok);
   EXPECT_EQ(writer.append(3,payload),JournalStatus::NonMonotonicSequence);}
  {std::fstream file(path,std::ios::in|std::ios::out|std::ios::binary);ASSERT_TRUE(file.good());file.seekp(-1,std::ios::end);char bad=0;file.write(&bad,1);}
  JournalReader reader(path);JournalRecord record;
  EXPECT_EQ(reader.next(record),JournalStatus::ChecksumMismatch);
  std::remove(path.c_str());
}

}  // namespace
