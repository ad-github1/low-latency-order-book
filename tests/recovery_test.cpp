#include <gtest/gtest.h>

#include <sstream>

#include "lob/map_book.hpp"
#include "lob/sequence_tracker.hpp"
#include "lob/snapshot.hpp"

namespace {
using namespace lob;

TEST(Snapshot, RoundTripPreservesFifoOwnersAndQuantities) {
  MatchingEngine source(90, 110, 1, 16, SelfTradePolicy::CancelAggressor);
  source.process({.action=Action::AddResting,.id=1,.side=Side::Buy,.price=100,.quantity=5,.owner_id=11});
  source.process({.action=Action::AddResting,.id=2,.side=Side::Buy,.price=100,.quantity=7,.owner_id=12});
  source.process({.action=Action::AddResting,.id=3,.side=Side::Sell,.price=105,.quantity=9,.owner_id=13});
  std::stringstream bytes(std::ios::in | std::ios::out | std::ios::binary);
  ASSERT_EQ(save_snapshot(source, bytes), SnapshotStatus::Ok);
  MatchingEngine restored(90, 110, 1, 16, SelfTradePolicy::CancelAggressor);
  bytes.seekg(0);
  ASSERT_EQ(load_snapshot(restored, bytes), SnapshotStatus::Ok);
  EXPECT_EQ(restored.order_count(), 3u);
  const auto& bids = restored.book().level(Side::Buy, 100);
  ASSERT_NE(bids.head, nullptr);
  EXPECT_EQ(bids.head->id, 1u);
  EXPECT_EQ(bids.head->owner_id, 11u);
  ASSERT_NE(bids.head->next, nullptr);
  EXPECT_EQ(bids.head->next->id, 2u);
  EXPECT_EQ(bids.head->next->quantity, 7u);
  EXPECT_EQ(restored.book().best(Side::Buy), 100);
  EXPECT_EQ(restored.book().best(Side::Sell), 105);
}

TEST(Snapshot, RejectsConfigurationMismatchAndNonEmptyTarget) {
  MatchingEngine source(90, 110, 1, 4);
  source.process({.action=Action::AddResting,.id=1,.side=Side::Buy,.price=100,.quantity=1});
  std::stringstream bytes(std::ios::in | std::ios::out | std::ios::binary);
  ASSERT_EQ(save_snapshot(source, bytes), SnapshotStatus::Ok);
  MatchingEngine wrong_range(80, 110, 1, 4);
  bytes.seekg(0);
  EXPECT_EQ(load_snapshot(wrong_range, bytes), SnapshotStatus::ConfigurationMismatch);
  bytes.clear(); bytes.seekg(0);
  MatchingEngine nonempty(90, 110, 1, 4);
  nonempty.process({.action=Action::AddResting,.id=9,.side=Side::Buy,.price=99,.quantity=1});
  EXPECT_EQ(load_snapshot(nonempty, bytes), SnapshotStatus::EngineNotEmpty);
}

TEST(Snapshot, SupportsSparseEngineAndHighPrices) {
  using SparseEngine = BasicMatchingEngine<MapBook>;
  constexpr Price high = 4'294'967'295LL;
  SparseEngine source(2'147'490'000LL, high, 1, 8);
  ASSERT_EQ(source.process({.action=Action::AddResting,.id=1,.side=Side::Sell,
                            .price=high,.quantity=2}), Status::Accepted);
  std::stringstream bytes(std::ios::in | std::ios::out | std::ios::binary);
  ASSERT_EQ(save_snapshot(source, bytes), SnapshotStatus::Ok);
  SparseEngine restored(2'147'490'000LL, high, 1, 8);
  bytes.seekg(0);
  ASSERT_EQ(load_snapshot(restored, bytes), SnapshotStatus::Ok);
  EXPECT_EQ(restored.book().best(Side::Sell), high);
}

TEST(Snapshot, PersistsJournalResumeSequence) {
  MatchingEngine source(90,110,1,4);
  source.process({.action=Action::AddResting,.id=1,.side=Side::Buy,.price=100,.quantity=1});
  std::stringstream bytes(std::ios::in|std::ios::out|std::ios::binary);
  ASSERT_EQ(save_snapshot(source,bytes,12345),SnapshotStatus::Ok);
  bytes.seekg(0);SnapshotMetadata metadata;
  ASSERT_EQ(read_snapshot_metadata(bytes,metadata),SnapshotStatus::Ok);
  ASSERT_TRUE(metadata.last_sequence.has_value());
  EXPECT_EQ(*metadata.last_sequence,12345u);
}

TEST(SequenceTracker, DetectsGapAndRequiresExplicitResynchronization) {
  SequenceTracker tracker;
  EXPECT_EQ(tracker.accept(100, 3), SequenceStatus::Accepted);
  ASSERT_EQ(tracker.expected(), 103u);
  EXPECT_EQ(tracker.accept(105, 1), SequenceStatus::Gap);
  ASSERT_TRUE(tracker.gap().has_value());
  EXPECT_EQ(tracker.gap()->missing, 2u);
  EXPECT_EQ(tracker.accept(102, 1), SequenceStatus::DuplicateOrOld);
  tracker.resynchronize(105);
  EXPECT_EQ(tracker.accept(105, 2), SequenceStatus::Accepted);
  EXPECT_EQ(tracker.expected(), 107u);
  EXPECT_EQ(tracker.accept(std::numeric_limits<std::uint64_t>::max(), 1),
            SequenceStatus::InvalidCount);
}

}  // namespace
