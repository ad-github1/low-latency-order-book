#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <sstream>
#include <vector>

#include "lob/itch50.hpp"
#include "lob/map_book.hpp"

namespace {
using namespace lob;
using namespace lob::itch50;

void put(std::vector<std::byte>& bytes, std::size_t at,
         std::uint64_t value, std::size_t width) {
  for (std::size_t i = 0; i < width; ++i) {
    bytes[at + width - i - 1] = static_cast<std::byte>(value & 0xffU);
    value >>= 8U;
  }
}

std::vector<std::byte> add_message(char type = 'A') {
  std::vector<std::byte> bytes(type == 'A' ? 36 : 40);
  bytes[0] = static_cast<std::byte>(type);
  put(bytes, 1, 42, 2);
  put(bytes, 5, 123'456, 6);
  put(bytes, 11, 9001, 8);
  bytes[19] = static_cast<std::byte>('B');
  put(bytes, 20, 250, 4);
  const char stock[] = "AAPL    ";
  for (int i = 0; i < 8; ++i) bytes[24 + i] = static_cast<std::byte>(stock[i]);
  put(bytes, 32, 1'875'000, 4);
  if (type == 'F') {
    const char mpid[] = "ABCD";
    for (int i = 0; i < 4; ++i) bytes[36 + i] = static_cast<std::byte>(mpid[i]);
  }
  return bytes;
}

TEST(Itch50, ParsesAddAndAttributedAddUsingNetworkByteOrder) {
  for (char type : {'A', 'F'}) {
    Message message;
    const auto bytes = add_message(type);
    ASSERT_TRUE(parse_message(bytes, message));
    const auto& add = std::get<AddOrder>(message);
    EXPECT_EQ(add.stock_locate, 42);
    EXPECT_EQ(add.timestamp, 123'456u);
    EXPECT_EQ(add.order_reference, 9001u);
    EXPECT_EQ(add.side, Side::Buy);
    EXPECT_EQ(add.shares, 250u);
    EXPECT_EQ(stock_string(add.stock), "AAPL");
    EXPECT_EQ(add.price, 1'875'000);
    EXPECT_EQ(add.has_attribution, type == 'F');
  }
}

TEST(Itch50, RejectsRecognizedMessageWithWrongLength) {
  auto bytes = add_message();
  bytes.pop_back();
  Message message;
  EXPECT_FALSE(parse_message(bytes, message));
}

TEST(Itch50, Price4Uses64BitsAndDoesNotOverflowAboveSigned32Range) {
  auto bytes = add_message();
  put(bytes, 32, 4'294'967'295ULL, 4);
  Message message;
  ASSERT_TRUE(parse_message(bytes, message));
  EXPECT_EQ(std::get<AddOrder>(message).price, 4'294'967'295LL);
  EXPECT_GT(std::get<AddOrder>(message).price, 0);
}

TEST(Itch50, StreamParserHandlesFramingAndUnsupportedMessages) {
  const auto add = add_message();
  std::string wire;
  wire.push_back(0); wire.push_back(static_cast<char>(add.size()));
  wire.append(reinterpret_cast<const char*>(add.data()), add.size());
  wire.push_back(0); wire.push_back(3);
  wire.push_back('R'); wire.push_back(0); wire.push_back(42);
  std::istringstream input(wire);
  std::vector<Message> parsed;
  Parser parser;
  const auto stats = parser.parse(input, [&](const Message& m) { parsed.push_back(m); });
  EXPECT_EQ(stats.messages, 2u);
  EXPECT_EQ(stats.unsupported, 1u);
  EXPECT_EQ(stats.malformed, 0u);
  ASSERT_EQ(parsed.size(), 2u);
  EXPECT_TRUE(std::holds_alternative<AddOrder>(parsed[0]));
  EXPECT_TRUE(std::holds_alternative<Unsupported>(parsed[1]));
}

TEST(Itch50, ReplayPreservesPriorityForPartialExecutionAndCancel) {
  MatchingEngine engine(1'800'000, 1'900'000, 1, 16);
  BookReplayer replay(engine, "AAPL");
  Message parsed;
  auto bytes = add_message();
  ASSERT_TRUE(parse_message(bytes, parsed));
  auto first = std::get<AddOrder>(parsed);
  first.order_reference = 1;
  first.shares = 100;
  auto second = first; second.order_reference = 2;
  replay.process(Message{first});
  replay.process(Message{second});
  replay.process(Message{OrderExecuted{.stock_locate = 42,
                                       .order_reference = 1,
                                       .executed_shares = 40}});
  replay.process(Message{OrderCancel{.stock_locate = 42,
                                     .order_reference = 1,
                                     .cancelled_shares = 10}});
  const auto& level = engine.book().level(Side::Buy, first.price);
  ASSERT_EQ(level.head->id, 1u);
  EXPECT_EQ(level.head->quantity, 50u);
  EXPECT_EQ(level.tail->id, 2u);
  EXPECT_EQ(replay.stats().executed_shares, 40u);
  EXPECT_EQ(replay.stats().rejected, 0u);
}

TEST(Itch50, ReplaceChangesReferenceAndLosesPriority) {
  MatchingEngine engine(1'800'000, 1'900'000, 1, 16);
  BookReplayer replay(engine, "AAPL");
  Message parsed; auto bytes = add_message(); ASSERT_TRUE(parse_message(bytes, parsed));
  auto first = std::get<AddOrder>(parsed); first.order_reference = 1;
  auto second = first; second.order_reference = 2;
  replay.process(Message{first}); replay.process(Message{second});
  replay.process(Message{OrderReplace{.stock_locate = 42,
                                      .original_reference = 1,
                                      .new_reference = 3,
                                      .shares = 200,
                                      .price = first.price}});
  const auto& level = engine.book().level(Side::Buy, first.price);
  EXPECT_EQ(level.head->id, 2u);
  EXPECT_EQ(level.tail->id, 3u);
  EXPECT_EQ(engine.find(1), nullptr);
  EXPECT_NE(engine.find(3), nullptr);
}

TEST(Itch50, CrossedDisplayedAddIsRejectedWithoutMutatingBook) {
  MatchingEngine engine(1'800'000, 1'900'000, 1, 16);
  BookReplayer replay(engine, "AAPL");
  Message parsed;
  auto bytes = add_message();
  ASSERT_TRUE(parse_message(bytes, parsed));
  auto sell = std::get<AddOrder>(parsed);
  sell.order_reference = 1;
  sell.side = Side::Sell;
  auto crossed_buy = sell;
  crossed_buy.order_reference = 2;
  crossed_buy.side = Side::Buy;
  replay.process(Message{sell});
  replay.process(Message{crossed_buy});
  EXPECT_EQ(replay.stats().rejected, 1u);
  EXPECT_EQ(replay.stats().locked_or_crossed, 1u);
  EXPECT_EQ(replay.stats().add_messages, 2u);
  EXPECT_EQ(replay.stats().adds, 1u);
  EXPECT_EQ(engine.order_count(), 1u);
  EXPECT_NE(engine.find(1), nullptr);
  EXPECT_EQ(engine.find(2), nullptr);
}

TEST(Itch50, SparseReplayHandlesMaximumPrice4WithoutFlatAllocation) {
  using SparseEngine = BasicMatchingEngine<MapBook>;
  constexpr Price low = 2'147'490'000LL;
  constexpr Price high = 4'294'967'295LL;
  SparseEngine engine(low, high, 1, 8);
  BasicBookReplayer<SparseEngine> replay(engine, "BRK.A");
  AddOrder add{.stock_locate=77,.order_reference=1,.side=Side::Buy,
               .shares=1,.stock={'B','R','K','.','A',' ',' ',' '},.price=high};
  replay.process(Message{add});
  EXPECT_EQ(replay.stats().rejected, 0u);
  ASSERT_NE(engine.find(1), nullptr);
  EXPECT_EQ(engine.find(1)->price, high);
  EXPECT_EQ(engine.book().best(Side::Buy), high);
}

TEST(Itch50, RejectedReduceIsNotCountedAsApplied) {
  MatchingEngine engine(1, 100, 1, 8);
  BookReplayer replay(engine, "AAPL");
  Message parsed; auto bytes = add_message(); ASSERT_TRUE(parse_message(bytes, parsed));
  auto add = std::get<AddOrder>(parsed); add.price = 50;
  replay.process(Message{add});
  replay.process(Message{OrderExecuted{.stock_locate=42,.order_reference=add.order_reference,
                                       .executed_shares=add.shares+1}});
  EXPECT_EQ(replay.stats().execution_messages, 1u);
  EXPECT_EQ(replay.stats().executions, 0u);
  EXPECT_EQ(replay.stats().executed_shares, 0u);
  EXPECT_EQ(replay.stats().rejected, 1u);
  EXPECT_NE(engine.find(add.order_reference), nullptr);
}

}  // namespace
