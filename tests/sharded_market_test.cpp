#include <gtest/gtest.h>

#include <fstream>

#include "lob/sharded_market.hpp"

namespace {
using namespace lob;
using namespace lob::itch50;

TEST(ShardedMarket, ReplaysRealFixtureOnSingleOwnerShard) {
  ShardedMarket<4,64> market(2048);Parser parser;
  std::ifstream input(std::string(LOB_SOURCE_DIR)+"/samples/01302019.AAPL.ITCH50.subset",std::ios::binary);
  ASSERT_TRUE(input.good());const auto stats=parser.parse(input,[&](const Message&message){market.submit_blocking(message);});
  ASSERT_EQ(stats.malformed,0u);market.stop();const auto metrics=market.metrics();
  EXPECT_EQ(metrics.submitted,303u);EXPECT_EQ(metrics.processed,303u);
  const auto summaries=market.summaries();ASSERT_EQ(summaries.size(),1u);
  EXPECT_EQ(summaries[0].stock,"AAPL");EXPECT_EQ(summaries[0].resting_orders,101u);
  EXPECT_EQ(summaries[0].best_bid,1627300);EXPECT_EQ(summaries[0].best_ask,1628000);
  EXPECT_EQ(summaries[0].replay.rejected,0u);
}

TEST(ShardedMarket, RoutesIndependentInstrumentsToDifferentOwners) {
  ShardedMarket<2,16> market(32);
  AddOrder aapl{.stock_locate=14,.order_reference=1,.side=Side::Buy,.shares=10,.stock={'A','A','P','L',' ',' ',' ',' '},.price=100};
  AddOrder msft{.stock_locate=15,.order_reference=2,.side=Side::Sell,.shares=20,.stock={'M','S','F','T',' ',' ',' ',' '},.price=200};
  market.submit_blocking(Message{aapl});market.submit_blocking(Message{msft});market.stop();
  const auto summaries=market.summaries();ASSERT_EQ(summaries.size(),2u);
  EXPECT_EQ(market.metrics().processed,2u);
}

}  // namespace
