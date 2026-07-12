#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "lob/itch50.hpp"
#include "lob/map_book.hpp"
#include "lob/spsc_queue.hpp"

namespace lob {

struct ShardMetrics {
  std::uint64_t submitted{};
  std::uint64_t processed{};
  std::uint64_t backpressure{};
  std::uint64_t unknown_instrument{};
  std::uint64_t worker_errors{};
};

struct InstrumentSummary {
  std::uint16_t stock_locate{};
  std::string stock;
  std::size_t resting_orders{};
  std::optional<Price> best_bid;
  std::optional<Price> best_ask;
  itch50::ReplayStats replay;
};

// One caller thread owns submit(); each queue has exactly one producer and one
// shard thread. Book state never crosses threads and therefore needs no atomics.
template <std::size_t ShardCount, std::size_t QueueCapacity = 4096>
class ShardedMarket {
  static_assert(ShardCount > 0);
  using Engine = BasicMatchingEngine<MapBook>;

  struct Envelope {
    bool stop{};
    itch50::Message message;
  };

  struct Instrument {
    std::string stock;
    Engine engine;
    itch50::BasicBookReplayer<Engine> replay;

    Instrument(const itch50::AddOrder& add, std::size_t capacity)
        : stock(itch50::stock_string(add.stock)),
          engine(0, static_cast<Price>(std::numeric_limits<std::uint32_t>::max()),
                 1, capacity),
          replay(engine, stock, add.stock_locate) {}
  };

  struct Shard {
    SpscQueue<Envelope, QueueCapacity> queue;
    std::unordered_map<std::uint16_t, std::unique_ptr<Instrument>> instruments;
    std::thread worker;
    std::atomic<std::uint64_t> processed{};
    std::atomic<std::uint64_t> unknown{};
    std::atomic<std::uint64_t> errors{};
  };

 public:
  explicit ShardedMarket(std::size_t instrument_capacity = 65'536)
      : instrument_capacity_(instrument_capacity) {
    if(instrument_capacity_==0)throw std::invalid_argument("instrument capacity must be positive");
    for (std::size_t i=0;i<ShardCount;++i)
      shards_[i].worker=std::thread([this,i]{run(shards_[i]);});
  }
  ~ShardedMarket(){stop();}
  ShardedMarket(const ShardedMarket&)=delete;
  ShardedMarket&operator=(const ShardedMarket&)=delete;

  bool submit(const itch50::Message& message) {
    if(stopped_.load(std::memory_order_acquire))return false;
    const auto locate=stock_locate(message);
    const auto shard=static_cast<std::size_t>(locate)%ShardCount;
    if(shards_[shard].queue.try_push(Envelope{.message=message})){
      submitted_.fetch_add(1,std::memory_order_relaxed);return true;
    }
    backpressure_.fetch_add(1,std::memory_order_relaxed);
    return false;
  }

  bool submit_blocking(const itch50::Message& message) {
    while(!stopped_.load(std::memory_order_acquire)){
      if(submit(message))return true;
      std::this_thread::yield();
    }
    return false;
  }

  void stop() {
    bool expected=false;
    if(!stopped_.compare_exchange_strong(expected,true,std::memory_order_acq_rel))return;
    for(auto&shard:shards_){Envelope stop_message{.stop=true};while(!shard.queue.try_push(stop_message))std::this_thread::yield();}
    for(auto&shard:shards_)if(shard.worker.joinable())shard.worker.join();
  }

  [[nodiscard]] ShardMetrics metrics() const noexcept {
    ShardMetrics result{.submitted=submitted_.load(std::memory_order_relaxed),
                        .backpressure=backpressure_.load(std::memory_order_relaxed)};
    for(const auto&shard:shards_){result.processed+=shard.processed.load(std::memory_order_relaxed);result.unknown_instrument+=shard.unknown.load(std::memory_order_relaxed);result.worker_errors+=shard.errors.load(std::memory_order_relaxed);}
    return result;
  }

  // Call after stop(); no worker mutates instrument state once joined.
  [[nodiscard]] std::vector<InstrumentSummary> summaries() const {
    std::vector<InstrumentSummary> result;
    for(const auto&shard:shards_)for(const auto&[locate,instrument]:shard.instruments){InstrumentSummary summary{.stock_locate=locate,.stock=instrument->stock,.resting_orders=instrument->engine.order_count(),.replay=instrument->replay.stats()};if(instrument->engine.book().has_best(Side::Buy))summary.best_bid=instrument->engine.book().best(Side::Buy);if(instrument->engine.book().has_best(Side::Sell))summary.best_ask=instrument->engine.book().best(Side::Sell);result.push_back(std::move(summary));}
    return result;
  }

  template <class Visitor>
  // Call after stop(); visitors receive stable single-owner engine state.
  void for_each_instrument(Visitor&& visitor) const {
    for(const auto&shard:shards_)
      for(const auto&[locate,instrument]:shard.instruments)
        visitor(locate,instrument->stock,instrument->engine);
  }

 private:
  static std::uint16_t stock_locate(const itch50::Message& message) {
    return std::visit([](const auto&event){return event.stock_locate;},message);
  }

  void run(Shard& shard) {
    while(true){Envelope envelope;while(!shard.queue.try_pop(envelope))std::this_thread::yield();if(envelope.stop)break;try{const auto locate=stock_locate(envelope.message);auto found=shard.instruments.find(locate);if(found==shard.instruments.end()){const auto*add=std::get_if<itch50::AddOrder>(&envelope.message);if(!add){shard.unknown.fetch_add(1,std::memory_order_relaxed);shard.processed.fetch_add(1,std::memory_order_relaxed);continue;}auto instrument=std::make_unique<Instrument>(*add,instrument_capacity_);found=shard.instruments.emplace(locate,std::move(instrument)).first;}found->second->replay.process(envelope.message);}catch(...){shard.errors.fetch_add(1,std::memory_order_relaxed);}shard.processed.fetch_add(1,std::memory_order_relaxed);}
  }

  std::array<Shard,ShardCount> shards_;
  std::size_t instrument_capacity_;
  std::atomic<bool> stopped_{};
  std::atomic<std::uint64_t> submitted_{};
  std::atomic<std::uint64_t> backpressure_{};
};

}  // namespace lob
