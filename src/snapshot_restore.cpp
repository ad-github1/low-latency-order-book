#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>

#include "lob/map_book.hpp"
#include "lob/snapshot.hpp"

namespace {
template <class Engine>
int restore(const char* path, const lob::SnapshotMetadata& metadata,
            const char* representation) {
  Engine engine(metadata.min_price, metadata.max_price, metadata.tick_size,
                static_cast<std::size_t>(metadata.order_count + 1),
                metadata.self_trade_policy);
  std::ifstream input(path, std::ios::binary);
  const auto status = lob::load_snapshot(engine, input);
  if (status != lob::SnapshotStatus::Ok) {
    std::cerr << "restore failed: " << lob::to_string(status) << '\n';
    return 2;
  }
  std::cout << "representation=" << representation
            << " orders=" << engine.order_count()
            << " min_price=" << metadata.min_price
            << " max_price=" << metadata.max_price
            << " tick=" << metadata.tick_size;
  if (metadata.last_sequence)
    std::cout << " last_sequence=" << *metadata.last_sequence;
  if (engine.book().has_best(lob::Side::Buy))
    std::cout << " best_bid=" << engine.book().best(lob::Side::Buy);
  if (engine.book().has_best(lob::Side::Sell))
    std::cout << " best_ask=" << engine.book().best(lob::Side::Sell);
  std::cout << '\n';
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: lob_snapshot_restore <snapshot> [max-flat-levels]\n";
    return 1;
  }
  const std::uint64_t max_flat = argc >= 3
      ? std::strtoull(argv[2], nullptr, 10) : 2'000'000;
  std::ifstream input(argv[1], std::ios::binary);
  lob::SnapshotMetadata metadata;
  const auto status = input ? lob::read_snapshot_metadata(input, metadata)
                            : lob::SnapshotStatus::IoError;
  if (status != lob::SnapshotStatus::Ok || metadata.tick_size <= 0 ||
      metadata.max_price < metadata.min_price ||
      static_cast<std::uint64_t>(metadata.max_price) -
          static_cast<std::uint64_t>(metadata.min_price) >
          static_cast<std::uint64_t>(std::numeric_limits<lob::Price>::max()) ||
      metadata.order_count >= std::numeric_limits<std::size_t>::max()) {
    std::cerr << "invalid snapshot: " << lob::to_string(status) << '\n';
    return 1;
  }
  const auto levels = static_cast<std::uint64_t>(
      (metadata.max_price - metadata.min_price) / metadata.tick_size) + 1;
  if (levels <= max_flat)
    return restore<lob::MatchingEngine>(argv[1], metadata, "flat-bitmap");
  return restore<lob::BasicMatchingEngine<lob::MapBook>>(
      argv[1], metadata, "sparse-map");
}
