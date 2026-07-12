#include <gtest/gtest.h>
#include <random>
#include <set>
#include <vector>
#include "lob/engine.hpp"
using namespace lob;
namespace { Command order(OrderId id,Side s,Price p,Quantity q){return{.action=Action::New,.id=id,.side=s,.price=p,.quantity=q};}
TEST(Engine,StrictPriceTimePriority){MatchingEngine e(90,110,1,32);e.process(order(1,Side::Sell,100,5));e.process(order(2,Side::Sell,100,5));e.process(order(3,Side::Sell,99,2));std::vector<Trade>t;EXPECT_EQ(e.process(order(9,Side::Buy,100,10),[&](const Trade&x){t.push_back(x);}),Status::Filled);ASSERT_EQ(t.size(),3u);EXPECT_EQ(t[0].maker_id,3u);EXPECT_EQ(t[1].maker_id,1u);EXPECT_EQ(t[2].maker_id,2u);EXPECT_EQ(e.find(2)->quantity,2u);}
TEST(Engine,ModifyReductionRetainsPriorityAndIncreaseLosesIt){MatchingEngine e(90,110,1,16);e.process(order(1,Side::Sell,100,10));e.process(order(2,Side::Sell,100,10));EXPECT_EQ(e.process({.action=Action::Modify,.id=1,.price=100,.quantity=5}),Status::Modified);EXPECT_EQ(e.book().level(Side::Sell,100).head->id,1u);EXPECT_EQ(e.process({.action=Action::Modify,.id=1,.price=100,.quantity=8}),Status::Modified);EXPECT_EQ(e.book().level(Side::Sell,100).tail->id,1u);}
TEST(Engine,ModifyThatCrossesAndFullyFillsReturnsFilled){MatchingEngine e(90,110,1,8);e.process(order(1,Side::Sell,100,5));e.process(order(2,Side::Buy,99,3));std::vector<Trade>t;EXPECT_EQ(e.process({.action=Action::Modify,.id=2,.price=100,.quantity=3},[&](const Trade&x){t.push_back(x);}),Status::Filled);ASSERT_EQ(t.size(),1u);EXPECT_EQ(t[0].maker_id,1u);EXPECT_EQ(t[0].taker_id,2u);EXPECT_EQ(e.find(2),nullptr);EXPECT_EQ(e.find(1)->quantity,2u);}
TEST(Engine,ModifyThatCrossesAndPartiallyRestsReturnsModified){MatchingEngine e(90,110,1,8);e.process(order(1,Side::Sell,100,3));e.process(order(2,Side::Buy,99,8));std::vector<Trade>t;EXPECT_EQ(e.process({.action=Action::Modify,.id=2,.price=100,.quantity=8},[&](const Trade&x){t.push_back(x);}),Status::Modified);ASSERT_EQ(t.size(),1u);ASSERT_NE(e.find(2),nullptr);EXPECT_EQ(e.find(2)->quantity,5u);EXPECT_EQ(e.find(2)->price,100);}
TEST(Engine,NonCrossingRepriceLosesPriority){MatchingEngine e(90,110,1,8);e.process(order(1,Side::Buy,99,2));e.process(order(2,Side::Buy,100,2));e.process(order(3,Side::Buy,100,2));EXPECT_EQ(e.process({.action=Action::Modify,.id=1,.price=100,.quantity=2}),Status::Modified);EXPECT_EQ(e.book().level(Side::Buy,100).tail->id,1u);}
TEST(Engine,SelfTradeCancelAggressorLeavesRestingOrder){MatchingEngine e(90,110,1,8,SelfTradePolicy::CancelAggressor);e.process({.action=Action::New,.id=1,.side=Side::Sell,.price=100,.quantity=5,.owner_id=7});std::vector<Trade>trades;EXPECT_EQ(e.process({.action=Action::New,.id=2,.side=Side::Buy,.price=100,.quantity=5,.owner_id=7},[&](const Trade&t){trades.push_back(t);}),Status::SelfTradePrevented);EXPECT_TRUE(trades.empty());EXPECT_NE(e.find(1),nullptr);EXPECT_EQ(e.find(2),nullptr);}
TEST(Engine,SelfTradeCancelRestingRemovesMakerAndRestsAggressor){MatchingEngine e(90,110,1,8,SelfTradePolicy::CancelResting);e.process({.action=Action::New,.id=1,.side=Side::Sell,.price=100,.quantity=5,.owner_id=7});EXPECT_EQ(e.process({.action=Action::New,.id=2,.side=Side::Buy,.price=100,.quantity=5,.owner_id=7}),Status::Accepted);EXPECT_EQ(e.find(1),nullptr);ASSERT_NE(e.find(2),nullptr);EXPECT_EQ(e.find(2)->side,Side::Buy);}
TEST(Engine,SelfTradeDecrementBothReducesWithoutTrade){MatchingEngine e(90,110,1,8,SelfTradePolicy::DecrementBoth);e.process({.action=Action::New,.id=1,.side=Side::Sell,.price=100,.quantity=10,.owner_id=7});std::vector<Trade>trades;EXPECT_EQ(e.process({.action=Action::New,.id=2,.side=Side::Buy,.price=100,.quantity=4,.owner_id=7},[&](const Trade&t){trades.push_back(t);}),Status::SelfTradePrevented);EXPECT_TRUE(trades.empty());ASSERT_NE(e.find(1),nullptr);EXPECT_EQ(e.find(1)->quantity,6u);EXPECT_EQ(e.find(2),nullptr);}
TEST(Engine,DefaultSelfTradePolicyAllowsMatch){MatchingEngine e(90,110,1,8);e.process({.action=Action::New,.id=1,.side=Side::Sell,.price=100,.quantity=2,.owner_id=7});EXPECT_EQ(e.process({.action=Action::New,.id=2,.side=Side::Buy,.price=100,.quantity=2,.owner_id=7}),Status::Filled);EXPECT_EQ(e.order_count(),0u);}
TEST(Engine, UnspecifiedOwnerDoesNotTriggerPrevention) {
  MatchingEngine engine(90,110,1,8,SelfTradePolicy::CancelAggressor);
  engine.process({.action=Action::New,.id=1,.side=Side::Sell,.price=100,.quantity=2});
  std::vector<SelfTradePrevention> prevented;
  EXPECT_EQ(engine.process(
      {.action=Action::New,.id=2,.side=Side::Buy,.price=100,.quantity=2},
      NullTradeSink{},
      [&](const SelfTradePrevention& event){prevented.push_back(event);}), Status::Filled);
  EXPECT_TRUE(prevented.empty());
}
TEST(Engine, SelfTradeCallbacksExposeSilentLiquidityChanges) {
  MatchingEngine cancel_resting(90,110,1,16,SelfTradePolicy::CancelResting);
  cancel_resting.process({.action=Action::New,.id=1,.side=Side::Sell,.price=99,.quantity=3,.owner_id=7});
  cancel_resting.process({.action=Action::New,.id=2,.side=Side::Sell,.price=100,.quantity=2,.owner_id=8});
  std::vector<Trade> trades;
  std::vector<SelfTradePrevention> prevented;
  EXPECT_EQ(cancel_resting.process(
      {.action=Action::New,.id=3,.side=Side::Buy,.price=100,.quantity=6,.owner_id=7},
      [&](const Trade& event){trades.push_back(event);},
      [&](const SelfTradePrevention& event){prevented.push_back(event);}), Status::Accepted);
  ASSERT_EQ(prevented.size(),1u);
  EXPECT_EQ(prevented[0].action,SelfTradeAction::CancelResting);
  EXPECT_EQ(prevented[0].resting_id,1u);
  EXPECT_EQ(prevented[0].quantity,3u);
  ASSERT_EQ(trades.size(),1u);
  EXPECT_EQ(trades[0].maker_id,2u);
  EXPECT_EQ(trades[0].quantity,2u);
  ASSERT_NE(cancel_resting.find(3),nullptr);
  EXPECT_EQ(cancel_resting.find(3)->quantity,4u);

  MatchingEngine decrement(90,110,1,16,SelfTradePolicy::DecrementBoth);
  decrement.process({.action=Action::New,.id=10,.side=Side::Sell,.price=99,.quantity=3,.owner_id=7});
  decrement.process({.action=Action::New,.id=11,.side=Side::Sell,.price=100,.quantity=2,.owner_id=8});
  trades.clear(); prevented.clear();
  EXPECT_EQ(decrement.process(
      {.action=Action::New,.id=12,.side=Side::Buy,.price=100,.quantity=6,.owner_id=7},
      [&](const Trade& event){trades.push_back(event);},
      [&](const SelfTradePrevention& event){prevented.push_back(event);}), Status::Accepted);
  ASSERT_EQ(prevented.size(),1u);
  EXPECT_EQ(prevented[0].action,SelfTradeAction::DecrementBoth);
  EXPECT_EQ(prevented[0].quantity,3u);
  ASSERT_EQ(trades.size(),1u);
  EXPECT_EQ(trades[0].maker_id,11u);
  ASSERT_NE(decrement.find(12),nullptr);
  EXPECT_EQ(decrement.find(12)->quantity,1u);
}
TEST(Engine, RejectsInvalidConstructionBounds) {
  EXPECT_THROW(MatchingEngine(100, 90, 1, 8), std::invalid_argument);
  EXPECT_THROW(MatchingEngine(90, 100, 0, 8), std::invalid_argument);
  EXPECT_THROW(MatchingEngine(90, 100, 1, 0), std::invalid_argument);
}
TEST(Engine,BitmapRecoversBestAcrossMaximumBidAndAskGaps){MatchingEngine e(1,200'000,1,8);e.process(order(1,Side::Buy,1,1));e.process(order(2,Side::Buy,200'000,1));EXPECT_EQ(e.process({.action=Action::Cancel,.id=2}),Status::Cancelled);ASSERT_TRUE(e.book().has_best(Side::Buy));EXPECT_EQ(e.book().best(Side::Buy),1);e.process(order(3,Side::Sell,200'000,1));e.process(order(4,Side::Sell,2,1));EXPECT_EQ(e.process({.action=Action::Cancel,.id=4}),Status::Cancelled);ASSERT_TRUE(e.book().has_best(Side::Sell));EXPECT_EQ(e.book().best(Side::Sell),200'000);}
TEST(Engine,BitmapWideRandomizedBestMatchesBruteForce){struct Live{OrderId id;Price price;};auto attack=[](Side side,std::uint64_t seed){MatchingEngine e(1,200'000,1,4096);std::mt19937_64 rng(seed);std::vector<Live>live;std::multiset<Price>prices;OrderId next=1;for(int step=0;step<100'000;++step){const bool add=live.empty()||(live.size()<3000&&(rng()&1));if(add){Price price=static_cast<Price>(1+rng()%200'000);ASSERT_EQ(e.process(order(next,side,price,1)),Status::Accepted);live.push_back({next++,price});prices.insert(price);}else{auto i=rng()%live.size();ASSERT_EQ(e.process({.action=Action::Cancel,.id=live[i].id}),Status::Cancelled);auto found=prices.find(live[i].price);ASSERT_NE(found,prices.end());prices.erase(found);live[i]=live.back();live.pop_back();}ASSERT_EQ(e.book().has_best(side),!prices.empty());if(!prices.empty()){const Price expected=side==Side::Buy?*prices.rbegin():*prices.begin();ASSERT_EQ(e.book().best(side),expected);}}};attack(Side::Buy,0xB17B17);attack(Side::Sell,0x5E115E11);}
TEST(Engine,IdIndexSurvivesLongChurn){MatchingEngine e(90,110,1,4);for(OrderId id=1;id<=100'000;++id){ASSERT_EQ(e.process(order(id,Side::Buy,100,1)),Status::Accepted);ASSERT_EQ(e.process({.action=Action::Cancel,.id=id}),Status::Cancelled);}EXPECT_EQ(e.order_count(),0u);}
TEST(Engine,RandomReplayMaintainsInvariants){MatchingEngine e(1000,1100,1,4096);std::mt19937_64 rng(0xC0FFEE);std::vector<OrderId>live;OrderId next=1;for(int step=0;step<20'000;++step){if(live.empty()||rng()%100<65){auto id=next++;auto s=(rng()&1)?Side::Buy:Side::Sell;auto r=e.process(order(id,s,static_cast<Price>(1000+rng()%101),static_cast<Quantity>(1+rng()%100)));if(r==Status::Accepted)live.push_back(id);}else{auto pos=rng()%live.size();e.process({.action=Action::Cancel,.id=live[pos]});live[pos]=live.back();live.pop_back();}if(e.book().has_best(Side::Buy)&&e.book().has_best(Side::Sell))EXPECT_LT(e.book().best(Side::Buy),e.book().best(Side::Sell));for(Price p=1000;p<=1100;++p)for(Side s:{Side::Buy,Side::Sell}){auto&l=e.book().level(s,p);Quantity sum=0;std::uint32_t count=0;for(auto*n=l.head;n;n=n->next){EXPECT_EQ(n->price,p);EXPECT_EQ(n->side,s);sum+=n->quantity;++count;if(n->next)EXPECT_EQ(n->next->prev,n);}EXPECT_EQ(sum,l.total);EXPECT_EQ(count,l.count);}}}
}
