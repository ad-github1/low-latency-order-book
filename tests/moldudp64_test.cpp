#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "lob/moldudp64.hpp"

namespace {
using namespace lob::moldudp64;

void put(std::vector<std::byte>& bytes, std::size_t at,
         std::uint64_t value, std::size_t width) {
  for (std::size_t i=0;i<width;++i) {
    bytes[at+width-i-1]=static_cast<std::byte>(value&0xffU);
    value>>=8U;
  }
}

std::vector<std::byte> packet(std::uint64_t sequence,
                              std::initializer_list<std::vector<std::byte>> messages) {
  std::vector<std::byte> bytes(20);
  const char session[]="SESSION001";
  for(int i=0;i<10;++i)bytes[i]=static_cast<std::byte>(session[i]);
  put(bytes,10,sequence,8);put(bytes,18,messages.size(),2);
  for(const auto&message:messages){const auto old=bytes.size();bytes.resize(old+2+message.size());put(bytes,old,message.size(),2);std::copy(message.begin(),message.end(),bytes.begin()+static_cast<std::ptrdiff_t>(old+2));}
  return bytes;
}

TEST(MoldUdp64, ValidatesBeforeDeliveryAndRejectsTrailingBytes) {
  auto bytes=packet(10,{{std::byte{'A'}},{std::byte{'B'},std::byte{'C'}}});
  Header header;std::vector<std::uint64_t>sequences;
  EXPECT_EQ(parse_packet(bytes,header,[&](auto sequence,auto){sequences.push_back(sequence);}),PacketStatus::Applied);
  EXPECT_EQ(sequences,(std::vector<std::uint64_t>{10,11}));
  bytes.push_back(std::byte{});sequences.clear();
  EXPECT_EQ(parse_packet(bytes,header,[&](auto sequence,auto){sequences.push_back(sequence);}),PacketStatus::Malformed);
  EXPECT_TRUE(sequences.empty());
}

TEST(MoldUdp64, DetectsGapSuppressesDuplicatesAndAppliesOverlap) {
  Sequencer sequencer;std::vector<std::uint64_t>applied;std::vector<Gap>gaps;
  auto first=packet(100,{{std::byte{'A'}},{std::byte{'B'}}});
  EXPECT_EQ(sequencer.consume(first,[&](auto seq,auto){applied.push_back(seq);},[&](const Gap&gap){gaps.push_back(gap);}),PacketStatus::Applied);
  EXPECT_EQ(sequencer.expected(),102u);
  EXPECT_EQ(sequencer.consume(first,[&](auto seq,auto){applied.push_back(seq);},[&](const Gap&gap){gaps.push_back(gap);}),PacketStatus::Duplicate);
  auto gap_packet=packet(104,{{std::byte{'X'}}});
  EXPECT_EQ(sequencer.consume(gap_packet,[&](auto seq,auto){applied.push_back(seq);},[&](const Gap&gap){gaps.push_back(gap);}),PacketStatus::Gap);
  ASSERT_EQ(gaps.size(),1u);EXPECT_EQ(gaps[0].missing,2u);
  auto overlap=packet(101,{{std::byte{'B'}},{std::byte{'C'}},{std::byte{'D'}}});
  EXPECT_EQ(sequencer.consume(overlap,[&](auto seq,auto){applied.push_back(seq);},[&](const Gap&gap){gaps.push_back(gap);}),PacketStatus::Applied);
  EXPECT_EQ(applied,(std::vector<std::uint64_t>{100,101,102,103}));
}

TEST(MoldUdp64, EncodesRetransmissionRequestInNetworkOrder) {
  Session session{'S','E','S','S','I','O','N','0','0','1'};
  const auto request=encode_request(session,0x0102030405060708ULL,0x090a);
  EXPECT_EQ(std::to_integer<unsigned>(request[10]),1u);
  EXPECT_EQ(std::to_integer<unsigned>(request[17]),8u);
  EXPECT_EQ(std::to_integer<unsigned>(request[18]),9u);
  EXPECT_EQ(std::to_integer<unsigned>(request[19]),10u);
}

TEST(MoldUdp64, SessionChangeStopsBeforeApplyingNewSession) {
  Sequencer sequencer;std::vector<std::uint64_t>applied;std::vector<Gap>gaps;
  auto first=packet(1,{{std::byte{'A'}}});
  ASSERT_EQ(sequencer.consume(first,[&](auto seq,auto){applied.push_back(seq);},[&](const Gap&gap){gaps.push_back(gap);}),PacketStatus::Applied);
  auto changed=packet(1,{{std::byte{'B'}}});
  changed[0]=std::byte{'N'};
  EXPECT_EQ(sequencer.consume(changed,[&](auto seq,auto){applied.push_back(seq);},[&](const Gap&gap){gaps.push_back(gap);}),PacketStatus::SessionChanged);
  EXPECT_EQ(applied,(std::vector<std::uint64_t>{1}));
}

}  // namespace
