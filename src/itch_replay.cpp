#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>

#include "lob/itch50.hpp"
#include "lob/map_book.hpp"
#include "lob/snapshot.hpp"

namespace {

enum class Representation { Auto, Flat, Sparse };

struct Options {
  std::string path;
  std::string stock;
  std::optional<std::size_t> capacity;
  std::uint64_t max_flat_levels{2'000'000};
  Representation representation{Representation::Auto};
  bool strict{};
  std::optional<std::string> snapshot_path;
};

void usage() {
  std::cerr
      << "usage: lob_itch_replay <itch-file> <stock> [options]\n"
      << "  --representation auto|flat|sparse  (default: auto)\n"
      << "  --max-flat-levels N               (default: 2000000)\n"
      << "  --capacity N                      (default: discovered peak + 1024)\n"
      << "  --snapshot FILE                   write deterministic final snapshot\n"
      << "  --strict                          fail if replay anomalies are counted\n";
}

std::optional<Options> parse_options(int argc, char** argv) {
  if (argc < 3) return std::nullopt;
  Options options{.path = argv[1], .stock = argv[2]};
  for (int i = 3; i < argc; ++i) {
    const std::string_view arg = argv[i];
    auto value = [&](std::string_view name) -> const char* {
      if (i + 1 >= argc) {
        std::cerr << name << " requires a value\n";
        return nullptr;
      }
      return argv[++i];
    };
    if (arg == "--strict") {
      options.strict = true;
    } else if (arg == "--capacity") {
      const char* text = value(arg);
      if (!text) return std::nullopt;
      options.capacity = static_cast<std::size_t>(std::strtoull(text, nullptr, 10));
    } else if (arg == "--max-flat-levels") {
      const char* text = value(arg);
      if (!text) return std::nullopt;
      options.max_flat_levels = std::strtoull(text, nullptr, 10);
    } else if (arg == "--snapshot") {
      const char* text = value(arg);
      if (!text) return std::nullopt;
      options.snapshot_path = text;
    } else if (arg == "--representation") {
      const char* text = value(arg);
      if (!text) return std::nullopt;
      const std::string_view representation = text;
      if (representation == "auto") options.representation = Representation::Auto;
      else if (representation == "flat") options.representation = Representation::Flat;
      else if (representation == "sparse") options.representation = Representation::Sparse;
      else {
        std::cerr << "unknown representation: " << representation << '\n';
        return std::nullopt;
      }
    } else if (!options.capacity && arg.find_first_not_of("0123456789") ==
                                      std::string_view::npos) {
      options.capacity = static_cast<std::size_t>(std::strtoull(argv[i], nullptr, 10));
    } else {
      std::cerr << "unknown option: " << arg << '\n';
      return std::nullopt;
    }
  }
  if ((options.capacity && *options.capacity == 0) ||
      options.max_flat_levels == 0) {
    std::cerr << "capacity and max-flat-levels must be positive\n";
    return std::nullopt;
  }
  return options;
}

struct Discovery {
  std::string stock;
  std::uint16_t locate{};
  lob::Price min_price{std::numeric_limits<lob::Price>::max()};
  lob::Price max_price{std::numeric_limits<lob::Price>::min()};
  std::size_t max_live{};
  std::unordered_map<lob::OrderId, lob::Quantity> live;

  void operator()(const lob::itch50::Message& message) {
    using namespace lob::itch50;
    std::visit([this](const auto& event) {
      using Event = std::decay_t<decltype(event)>;
      if constexpr (std::is_same_v<Event, AddOrder>) {
        if (stock_string(event.stock) != stock) return;
        if (locate == 0) locate = event.stock_locate;
        if (event.stock_locate != locate) return;
        live[event.order_reference] = event.shares;
        min_price = std::min(min_price, event.price);
        max_price = std::max(max_price, event.price);
      } else if constexpr (std::is_same_v<Event, OrderExecuted>) {
        if (event.stock_locate == locate) reduce(event.order_reference,
                                                event.executed_shares);
      } else if constexpr (std::is_same_v<Event, OrderCancel>) {
        if (event.stock_locate == locate) reduce(event.order_reference,
                                                event.cancelled_shares);
      } else if constexpr (std::is_same_v<Event, OrderDelete>) {
        if (event.stock_locate == locate) live.erase(event.order_reference);
      } else if constexpr (std::is_same_v<Event, OrderReplace>) {
        if (event.stock_locate != locate) return;
        live.erase(event.original_reference);
        live[event.new_reference] = event.shares;
        min_price = std::min(min_price, event.price);
        max_price = std::max(max_price, event.price);
      }
      max_live = std::max(max_live, live.size());
    }, message);
  }

  void reduce(lob::OrderId id, lob::Quantity quantity) {
    const auto found = live.find(id);
    if (found == live.end()) return;
    if (quantity >= found->second) live.erase(found);
    else found->second -= quantity;
  }
};

template <class Engine>
int replay(const Options& options, const Discovery& discovery,
           const lob::itch50::Parser& parser,
           std::string_view representation) {
  using namespace lob;
  using namespace lob::itch50;
  const std::size_t capacity = options.capacity.value_or(discovery.max_live + 1024);
  Engine engine(discovery.min_price, discovery.max_price, 1, capacity);
  BasicBookReplayer<Engine> replayer(engine, options.stock);
  std::ifstream input(options.path, std::ios::binary);
  if (!input) {
    std::cerr << "cannot reopen " << options.path << '\n';
    return 1;
  }
  const auto start = std::chrono::steady_clock::now();
  const auto parse_stats = parser.parse(input,
      [&](const Message& message) { replayer.process(message); });
  const double seconds = std::chrono::duration<double>(
      std::chrono::steady_clock::now() - start).count();
  const auto& stats = replayer.stats();
  std::cout << "stock=" << options.stock
            << " locate=" << replayer.stock_locate()
            << " representation=" << representation
            << " min_price4=" << discovery.min_price
            << " max_price4=" << discovery.max_price
            << " levels=" << static_cast<std::uint64_t>(
                   discovery.max_price - discovery.min_price) + 1
            << " capacity=" << capacity
            << " resting=" << engine.order_count() << '\n'
            << "messages=" << parse_stats.messages
            << " malformed=" << parse_stats.malformed
            << " unsupported=" << parse_stats.unsupported
            << " add_messages=" << stats.add_messages
            << " adds_applied=" << stats.adds
            << " execution_messages=" << stats.execution_messages
            << " executions_applied=" << stats.executions
            << " cancel_messages=" << stats.cancel_messages
            << " cancels_applied=" << stats.cancels
            << " delete_messages=" << stats.delete_messages
            << " deletes_applied=" << stats.deletes
            << " replace_messages=" << stats.replace_messages
            << " replaces_applied=" << stats.replaces
            << " system_events=" << stats.system_events
            << " ignored=" << stats.ignored
            << " rejected=" << stats.rejected
            << " locked_or_crossed=" << stats.locked_or_crossed
            << " executed_shares=" << stats.executed_shares << '\n'
            << "seconds=" << seconds
            << " feed_messages_per_sec=" << parse_stats.messages / seconds << '\n';
  if (parse_stats.malformed != 0) return 2;
  if (options.snapshot_path) {
    std::ofstream snapshot(*options.snapshot_path, std::ios::binary);
    const auto status = snapshot ? save_snapshot(engine, snapshot)
                                 : SnapshotStatus::IoError;
    if (status != SnapshotStatus::Ok) {
      std::cerr << "snapshot failed: " << to_string(status) << '\n';
      return 4;
    }
    std::cout << "snapshot=" << *options.snapshot_path << '\n';
  }
  return options.strict && stats.rejected != 0 ? 3 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  using namespace lob;
  using namespace lob::itch50;
  const auto options = parse_options(argc, argv);
  if (!options) {
    usage();
    return 1;
  }
  Parser parser;
  std::ifstream discovery_input(options->path, std::ios::binary);
  if (!discovery_input) {
    std::cerr << "cannot open " << options->path << '\n';
    return 1;
  }
  Discovery discovery{.stock = options->stock};
  const auto discovery_stats = parser.parse(discovery_input,
      [&](const Message& message) { discovery(message); });
  if (discovery_stats.malformed != 0) {
    std::cerr << "discovery encountered " << discovery_stats.malformed
              << " malformed records\n";
    return 2;
  }
  if (discovery.locate == 0 || discovery.min_price > discovery.max_price) {
    std::cerr << "stock " << options->stock << " was not found in the feed\n";
    return 1;
  }
  const auto levels = static_cast<std::uint64_t>(
      discovery.max_price - discovery.min_price) + 1;
  const bool use_flat = options->representation == Representation::Flat ||
      (options->representation == Representation::Auto &&
       levels <= options->max_flat_levels);
  if (use_flat && levels > options->max_flat_levels &&
      options->representation == Representation::Flat) {
    std::cerr << "warning: forced flat representation allocates " << levels
              << " price levels; auto mode would select sparse\n";
  }
  if (use_flat)
    return replay<MatchingEngine>(*options, discovery, parser, "flat-bitmap");
  return replay<BasicMatchingEngine<MapBook>>(*options, discovery, parser,
                                               "sparse-map");
}
