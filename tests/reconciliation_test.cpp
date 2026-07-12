#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "lob/itch50.hpp"
#include "lob/journal.hpp"
#include "lob/map_book.hpp"
#include "lob/snapshot.hpp"

namespace {
using namespace lob;
using namespace lob::itch50;

constexpr Price min_price = 948'700;
constexpr Price max_price = 2'260'000;
constexpr std::size_t capacity = 2'048;

std::string fixture_path() {
  return std::string(LOB_SOURCE_DIR) +
      "/samples/01302019.AAPL.ITCH50.subset";
}

using ExecutionRecord =
    std::tuple<OrderId, Quantity, std::uint64_t, bool, Price, bool>;
using QueueRecord = std::tuple<OrderId, OwnerId, Quantity>;
using CanonicalBook = std::map<std::pair<Side, Price>, std::vector<QueueRecord>>;

ExecutionRecord execution_record(const OrderExecuted& event) {
  return {event.order_reference, event.executed_shares, event.match_number,
          event.has_execution_price, event.execution_price, event.printable};
}

template <class Engine>
CanonicalBook canonical_book(const Engine& engine) {
  CanonicalBook result;
  engine.book().for_each_order([&](const OrderNode& order) {
    result[{order.side, order.price}].push_back(
        {order.id, order.owner_id, order.quantity});
  });
  return result;
}

template <class Engine>
std::string snapshot_bytes(const Engine& engine) {
  std::ostringstream output(std::ios::binary);
  EXPECT_EQ(save_snapshot(engine, output), SnapshotStatus::Ok);
  return output.str();
}

template <class Engine>
ReplayStats replay_all(Engine& engine, std::vector<ExecutionRecord>& executions) {
  std::ifstream input(fixture_path(), std::ios::binary);
  EXPECT_TRUE(input.good());
  BasicBookReplayer<Engine> replayer(
      engine, "AAPL", 0,
      [&](const OrderExecuted& event) {
        executions.push_back(execution_record(event));
      });
  Parser parser;
  const auto parsed = parser.parse(input,
      [&](const Message& message) { replayer.process(message); });
  EXPECT_EQ(parsed.messages, 303u);
  EXPECT_EQ(parsed.malformed, 0u);
  EXPECT_EQ(replayer.stats().rejected, 0u);
  return replayer.stats();
}

TEST(Reconciliation, RealFixtureIsDeterministicAcrossRepeatedReplay) {
  MatchingEngine first(min_price, max_price, 1, capacity);
  MatchingEngine second(min_price, max_price, 1, capacity);
  std::vector<ExecutionRecord> first_executions;
  std::vector<ExecutionRecord> second_executions;
  const auto first_stats = replay_all(first, first_executions);
  const auto second_stats = replay_all(second, second_executions);
  EXPECT_EQ(first_stats, second_stats);
  EXPECT_EQ(first_executions, second_executions);
  EXPECT_EQ(canonical_book(first), canonical_book(second));
  EXPECT_EQ(snapshot_bytes(first), snapshot_bytes(second));
}

TEST(Reconciliation, MidpointSnapshotRestoreEqualsStraightThroughReplay) {
  MatchingEngine straight(min_price, max_price, 1, capacity);
  std::vector<ExecutionRecord> straight_executions;
  replay_all(straight, straight_executions);

  std::ifstream input(fixture_path(), std::ios::binary);
  ASSERT_TRUE(input.good());
  MatchingEngine before_snapshot(min_price, max_price, 1, capacity);
  std::vector<ExecutionRecord> resumed_executions;
  BasicBookReplayer<MatchingEngine> first_half(
      before_snapshot, "AAPL", 0,
      [&](const OrderExecuted& event) {
        resumed_executions.push_back(execution_record(event));
      });
  Parser parser;
  std::size_t processed{};
  const auto first_parse = parser.parse_with_raw(
      input, [&](const Message& message, std::span<const std::byte>) {
        first_half.process(message);
        return ++processed < 151;
      });
  ASSERT_EQ(first_parse.malformed, 0u);
  ASSERT_EQ(processed, 151u);

  std::stringstream checkpoint(std::ios::in | std::ios::out | std::ios::binary);
  ASSERT_EQ(save_snapshot(before_snapshot, checkpoint), SnapshotStatus::Ok);
  MatchingEngine restored(min_price, max_price, 1, capacity);
  checkpoint.seekg(0);
  ASSERT_EQ(load_snapshot(restored, checkpoint), SnapshotStatus::Ok);

  BasicBookReplayer<MatchingEngine> second_half(
      restored, "AAPL", first_half.stock_locate(),
      [&](const OrderExecuted& event) {
        resumed_executions.push_back(execution_record(event));
      });
  const auto second_parse = parser.parse(input,
      [&](const Message& message) { second_half.process(message); });
  EXPECT_EQ(second_parse.malformed, 0u);
  EXPECT_EQ(first_parse.messages + second_parse.messages, 303u);
  EXPECT_EQ(first_half.stats().rejected + second_half.stats().rejected, 0u);
  EXPECT_EQ(resumed_executions, straight_executions);
  EXPECT_EQ(canonical_book(restored), canonical_book(straight));
  EXPECT_EQ(snapshot_bytes(restored), snapshot_bytes(straight));
}

TEST(Reconciliation, FlatAndSparseBooksReachIdenticalFifoState) {
  MatchingEngine flat(min_price, max_price, 1, capacity);
  BasicMatchingEngine<MapBook> sparse(min_price, max_price, 1, capacity);
  std::vector<ExecutionRecord> flat_executions;
  std::vector<ExecutionRecord> sparse_executions;
  const auto flat_stats = replay_all(flat, flat_executions);
  const auto sparse_stats = replay_all(sparse, sparse_executions);
  EXPECT_EQ(flat_stats, sparse_stats);
  EXPECT_EQ(flat_executions, sparse_executions);
  EXPECT_EQ(canonical_book(flat), canonical_book(sparse));
  EXPECT_EQ(flat.order_count(), sparse.order_count());
  EXPECT_EQ(flat.book().best(Side::Buy), sparse.book().best(Side::Buy));
  EXPECT_EQ(flat.book().best(Side::Sell), sparse.book().best(Side::Sell));
}

TEST(Reconciliation, JournalSnapshotAndResumeEqualsStraightThroughReplay) {
  const std::string journal_path="/tmp/lob-aapl-reconciliation.wal";
  {
    JournalWriter writer(journal_path);ASSERT_TRUE(writer.good());
    std::ifstream input(fixture_path(),std::ios::binary);Parser parser;
    std::uint64_t sequence{};
    const auto parsed=parser.parse_with_raw(input,[&](const Message&,std::span<const std::byte>raw){EXPECT_EQ(writer.append(++sequence,raw),JournalStatus::Ok);return true;});
    ASSERT_EQ(parsed.messages,303u);ASSERT_EQ(writer.flush(true),JournalStatus::Ok);
  }

  MatchingEngine straight(min_price,max_price,1,capacity);
  std::vector<ExecutionRecord> ignored;replay_all(straight,ignored);

  MatchingEngine partial(min_price,max_price,1,capacity);
  BasicBookReplayer<MatchingEngine> first(partial,"AAPL");
  JournalReader first_reader(journal_path);JournalRecord record;
  for(std::uint64_t i=1;i<=151;++i){ASSERT_EQ(first_reader.next(record),JournalStatus::Ok);Message message;ASSERT_TRUE(parse_message(record.payload,message));first.process(message);}
  std::stringstream checkpoint(std::ios::in|std::ios::out|std::ios::binary);
  ASSERT_EQ(save_snapshot(partial,checkpoint,151),SnapshotStatus::Ok);

  SnapshotMetadata metadata;checkpoint.seekg(0);
  ASSERT_EQ(read_snapshot_metadata(checkpoint,metadata),SnapshotStatus::Ok);
  ASSERT_EQ(metadata.last_sequence,151u);
  MatchingEngine resumed(min_price,max_price,1,capacity);checkpoint.clear();checkpoint.seekg(0);
  ASSERT_EQ(load_snapshot(resumed,checkpoint),SnapshotStatus::Ok);
  BasicBookReplayer<MatchingEngine> remainder(resumed,"AAPL",first.stock_locate());
  JournalReader remainder_reader(journal_path);
  ASSERT_EQ(remainder_reader.replay_after(*metadata.last_sequence,[&](const JournalRecord&entry){Message message;ASSERT_TRUE(parse_message(entry.payload,message));remainder.process(message);}),JournalStatus::Ok);
  EXPECT_EQ(canonical_book(resumed),canonical_book(straight));
  EXPECT_EQ(snapshot_bytes(resumed),snapshot_bytes(straight));
  std::remove(journal_path.c_str());
}

}  // namespace
