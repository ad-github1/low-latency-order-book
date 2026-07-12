#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#include "lob/itch50.hpp"
#include "lob/journal.hpp"
#include "lob/moldudp64.hpp"
#include "lob/sharded_market.hpp"

namespace {
using namespace lob;

void put(std::vector<std::byte>&bytes,std::size_t at,std::uint64_t value,std::size_t width){for(std::size_t i=0;i<width;++i){bytes[at+width-i-1]=static_cast<std::byte>(value&0xffU);value>>=8U;}}
std::vector<std::byte> mold(std::uint64_t sequence,std::span<const std::vector<std::byte>>messages){std::vector<std::byte>bytes(20);const char session[]="LIVEPIPE01";for(int i=0;i<10;++i)bytes[i]=static_cast<std::byte>(session[i]);put(bytes,10,sequence,8);put(bytes,18,messages.size(),2);for(const auto&message:messages){auto offset=bytes.size();bytes.resize(offset+2+message.size());put(bytes,offset,message.size(),2);std::copy(message.begin(),message.end(),bytes.begin()+static_cast<std::ptrdiff_t>(offset+2));}return bytes;}

TEST(LivePipeline, GapRetransmitJournalAndShardAreExactlyOnce) {
  std::ifstream input(std::string(LOB_SOURCE_DIR)+"/samples/01302019.AAPL.ITCH50.subset",std::ios::binary);
  ASSERT_TRUE(input.good());itch50::Parser parser;std::vector<std::vector<std::byte>>raw;
  parser.parse_with_raw(input,[&](const itch50::Message&,std::span<const std::byte>message){raw.emplace_back(message.begin(),message.end());return raw.size()<10;});
  ASSERT_EQ(raw.size(),10u);
  const std::string path="/tmp/lob-live-pipeline.wal";JournalWriter writer(path);ASSERT_TRUE(writer.good());
  ShardedMarket<2,16> market(128);moldudp64::Sequencer sequencer;std::vector<moldudp64::Gap>gaps;
  auto consume=[&](const std::vector<std::byte>&packet){return sequencer.consume(packet,[&](std::uint64_t sequence,std::span<const std::byte>payload){ASSERT_EQ(writer.append(sequence,payload),JournalStatus::Ok);itch50::Message message;ASSERT_TRUE(itch50::parse_message(payload,message));market.submit_blocking(message);},[&](const moldudp64::Gap&gap){gaps.push_back(gap);});};
  EXPECT_EQ(consume(mold(1,std::span<const std::vector<std::byte>>(raw.data(),2))),moldudp64::PacketStatus::Applied);
  EXPECT_EQ(consume(mold(4,std::span<const std::vector<std::byte>>(raw.data()+3,1))),moldudp64::PacketStatus::Gap);
  EXPECT_EQ(consume(mold(3,std::span<const std::vector<std::byte>>(raw.data()+2,2))),moldudp64::PacketStatus::Applied);
  EXPECT_EQ(consume(mold(5,std::span<const std::vector<std::byte>>(raw.data()+4,6))),moldudp64::PacketStatus::Applied);
  ASSERT_EQ(writer.flush(true),JournalStatus::Ok);market.stop();
  ASSERT_EQ(gaps.size(),1u);EXPECT_EQ(gaps[0].expected,3u);EXPECT_EQ(gaps[0].missing,1u);
  EXPECT_EQ(market.metrics().submitted,10u);EXPECT_EQ(market.metrics().processed,10u);EXPECT_EQ(market.metrics().worker_errors,0u);
  JournalReader reader(path);JournalRecord record;std::uint64_t count{};while(reader.next(record)==JournalStatus::Ok)++count;EXPECT_EQ(count,10u);
  std::remove(path.c_str());
}

}  // namespace
