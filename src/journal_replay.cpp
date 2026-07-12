#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "lob/itch50.hpp"
#include "lob/journal.hpp"
#include "lob/sharded_market.hpp"
#include "lob/snapshot.hpp"

int main(int argc,char**argv){
  if(argc<2){std::cerr<<"usage: lob_journal_replay <journal> [after-sequence] [snapshot-directory]\n";return 1;}
  const std::uint64_t after=argc>=3?std::strtoull(argv[2],nullptr,10):0;
  lob::JournalReader reader(argv[1]);if(reader.status()!=lob::JournalStatus::Ok){std::cerr<<"cannot open journal\n";return 1;}
  lob::ShardedMarket<4,4096> market;std::uint64_t malformed{};
  std::uint64_t last_sequence=after;
  const auto status=reader.replay_after(after,[&](const lob::JournalRecord&record){last_sequence=record.sequence;lob::itch50::Message message;if(lob::itch50::parse_message(record.payload,message))market.submit_blocking(message);else ++malformed;});
  market.stop();const auto metrics=market.metrics();
  std::cout<<"submitted="<<metrics.submitted<<" processed="<<metrics.processed<<" backpressure="<<metrics.backpressure<<" unknown_instrument="<<metrics.unknown_instrument<<" worker_errors="<<metrics.worker_errors<<" malformed_itch="<<malformed<<'\n';
  for(const auto&summary:market.summaries()){std::cout<<"locate="<<summary.stock_locate<<" stock="<<summary.stock<<" resting="<<summary.resting_orders<<" rejected="<<summary.replay.rejected;if(summary.best_bid)std::cout<<" best_bid="<<*summary.best_bid;if(summary.best_ask)std::cout<<" best_ask="<<*summary.best_ask;std::cout<<'\n';}
  bool snapshot_ok=true;
  if(argc>=4){std::filesystem::create_directories(argv[3]);market.for_each_instrument([&](std::uint16_t locate,const std::string&stock,const auto&engine){const auto path=std::filesystem::path(argv[3])/(std::to_string(locate)+"-"+stock+".snapshot");std::ofstream output(path,std::ios::binary);if(!output||lob::save_snapshot(engine,output,last_sequence)!=lob::SnapshotStatus::Ok)snapshot_ok=false;});}
  return status==lob::JournalStatus::Ok&&malformed==0&&metrics.worker_errors==0&&snapshot_ok?0:2;
}
