#include <algorithm>
#include <array>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <span>
#include <string>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "lob/itch50.hpp"
#include "lob/journal.hpp"
#include "lob/moldudp64.hpp"
#include "lob/sharded_market.hpp"

namespace {
volatile std::sig_atomic_t running=1;
void stop(int) { running=0; }

bool address(const char* host, std::uint16_t port, sockaddr_in& output) {
  output={};output.sin_family=AF_INET;output.sin_port=htons(port);
  return inet_pton(AF_INET,host,&output.sin_addr)==1;
}
}

int main(int argc,char**argv){
  if(argc<4){std::cerr<<"usage: lob_mold_capture <multicast-group> <port> <journal> [interface-ip] [max-packets] [retrans-host] [retrans-port] [fsync-records] [instrument-capacity] [receive-buffer-bytes]\n";return 1;}
  const auto port=static_cast<std::uint16_t>(std::strtoul(argv[2],nullptr,10));
  const char*interface_ip=argc>=5?argv[4]:"0.0.0.0";
  const std::uint64_t max_packets=argc>=6?std::strtoull(argv[5],nullptr,10):0;
  sockaddr_in retrans{};const bool retrans_enabled=argc>=8&&address(argv[6],static_cast<std::uint16_t>(std::strtoul(argv[7],nullptr,10)),retrans);
  const std::uint64_t fsync_records=argc>=9?std::strtoull(argv[8],nullptr,10):1;if(fsync_records==0){std::cerr<<"fsync-records must be positive\n";return 1;}
  const std::size_t instrument_capacity=argc>=10?std::strtoull(argv[9],nullptr,10):65'536;if(instrument_capacity==0){std::cerr<<"instrument-capacity must be positive\n";return 1;}
  const int receive_buffer=argc>=11?static_cast<int>(std::strtol(argv[10],nullptr,10)):16*1024*1024;if(receive_buffer<=0){std::cerr<<"receive-buffer-bytes must be positive\n";return 1;}
  const int socket_fd=::socket(AF_INET,SOCK_DGRAM,0);if(socket_fd<0){std::perror("socket");return 1;}
  int reuse=1;setsockopt(socket_fd,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof(reuse));
  if(setsockopt(socket_fd,SOL_SOCKET,SO_RCVBUF,&receive_buffer,sizeof(receive_buffer))!=0)std::perror("SO_RCVBUF");
  sockaddr_in bind_address{};bind_address.sin_family=AF_INET;bind_address.sin_port=htons(port);bind_address.sin_addr.s_addr=htonl(INADDR_ANY);
  if(bind(socket_fd,reinterpret_cast<sockaddr*>(&bind_address),sizeof(bind_address))!=0){std::perror("bind");::close(socket_fd);return 1;}
  ip_mreq membership{};if(inet_pton(AF_INET,argv[1],&membership.imr_multiaddr)!=1||inet_pton(AF_INET,interface_ip,&membership.imr_interface)!=1||setsockopt(socket_fd,IPPROTO_IP,IP_ADD_MEMBERSHIP,&membership,sizeof(membership))!=0){std::perror("multicast join");::close(socket_fd);return 1;}
  lob::JournalWriter journal(argv[3]);if(!journal.good()){std::cerr<<"cannot create journal\n";::close(socket_fd);return 1;}
  lob::ShardedMarket<4,4096> market(instrument_capacity);
  struct sigaction action{};action.sa_handler=stop;sigemptyset(&action.sa_mask);
  if(sigaction(SIGINT,&action,nullptr)!=0||sigaction(SIGTERM,&action,nullptr)!=0){std::perror("sigaction");::close(socket_fd);return 1;}
  lob::moldudp64::Sequencer sequencer;std::array<std::byte,65'535>buffer{};
  std::uint64_t packets{},itch_messages{},itch_malformed{},journal_errors{},requests{},journal_records{};
  while(running&&(max_packets==0||packets<max_packets)){
    const auto size=recv(socket_fd,buffer.data(),buffer.size(),0);
    if(size<0){if(errno==EINTR)continue;std::perror("recv");break;}++packets;
    const auto status=sequencer.consume(std::span<const std::byte>(buffer.data(),static_cast<std::size_t>(size)),
      [&](std::uint64_t sequence,std::span<const std::byte>payload){
        const bool durable=(++journal_records%fsync_records)==0;
        if(journal.append(sequence,payload,durable)!=lob::JournalStatus::Ok){++journal_errors;running=0;return;}
        lob::itch50::Message message;if(lob::itch50::parse_message(payload,message)){++itch_messages;if(!market.submit_blocking(message))running=0;}else ++itch_malformed;
      },
      [&](const lob::moldudp64::Gap&gap){
        std::cerr<<"gap expected="<<gap.expected<<" received="<<gap.received<<" missing="<<gap.missing<<'\n';
        if(retrans_enabled){const auto count=static_cast<std::uint16_t>(std::min<std::uint64_t>(gap.missing,std::numeric_limits<std::uint16_t>::max()-1));const auto request=lob::moldudp64::encode_request(gap.session,gap.expected,count);if(sendto(socket_fd,request.data(),request.size(),0,reinterpret_cast<const sockaddr*>(&retrans),sizeof(retrans))==static_cast<ssize_t>(request.size()))++requests;}
      });
    if(status==lob::moldudp64::PacketStatus::SessionChanged){std::cerr<<"session changed; stopping before applying the new session packet\n";break;}
    if(status==lob::moldudp64::PacketStatus::EndSession)break;
  }
  market.stop();const auto flush=journal.flush(true);const auto&metrics=sequencer.metrics();const auto shard_metrics=market.metrics();
  std::cout<<"packets="<<packets<<" mold_messages="<<metrics.messages<<" heartbeats="<<metrics.heartbeats<<" duplicates="<<metrics.duplicates<<" gaps="<<metrics.gaps<<" malformed_packets="<<metrics.malformed<<" itch_messages="<<itch_messages<<" itch_malformed="<<itch_malformed<<" retrans_requests="<<requests<<" journal_errors="<<journal_errors<<" submitted="<<shard_metrics.submitted<<" processed="<<shard_metrics.processed<<" backpressure="<<shard_metrics.backpressure<<" unknown_instrument="<<shard_metrics.unknown_instrument<<" worker_errors="<<shard_metrics.worker_errors<<'\n';
  for(const auto&summary:market.summaries()){std::cout<<"locate="<<summary.stock_locate<<" stock="<<summary.stock<<" resting="<<summary.resting_orders<<" rejected="<<summary.replay.rejected;if(summary.best_bid)std::cout<<" best_bid="<<*summary.best_bid;if(summary.best_ask)std::cout<<" best_ask="<<*summary.best_ask;std::cout<<'\n';}
  ::close(socket_fd);return flush==lob::JournalStatus::Ok&&journal_errors==0&&shard_metrics.worker_errors==0?0:2;
}
