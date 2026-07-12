#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <random>
#include <string_view>
#include <vector>
#include "lob/engine.hpp"
#include "lob/hdr_histogram.hpp"
#if defined(__x86_64__) || defined(_M_X64)
#include <x86intrin.h>
static inline std::uint64_t ticks()noexcept{unsigned aux;_mm_lfence();auto t=__rdtscp(&aux);_mm_lfence();return t;}
static constexpr std::string_view timing_unit="cycles";
#else
static inline std::uint64_t ticks()noexcept{return std::chrono::steady_clock::now().time_since_epoch().count();}
static constexpr std::string_view timing_unit="clock_ticks";
#endif

int main(int argc,char**argv){using namespace lob;const std::uint64_t messages=argc>1?std::strtoull(argv[1],nullptr,10):5'000'000;const std::size_t cap=static_cast<std::size_t>(std::max<std::uint64_t>(1'000'000,messages/2+10'000));MatchingEngine engine(1,200'000,1,cap);
HdrHistogram add_h,successful_cancel_h,rejected_cancel_h,match_h;std::mt19937_64 rng(42);OrderId next=1;std::vector<OrderId>live;live.reserve(cap);std::vector<std::size_t>position(static_cast<std::size_t>(messages+20'001));
auto add_live=[&](OrderId id){position[id]=live.size()+1;live.push_back(id);};auto remove_live=[&](OrderId id){if(id>=position.size()||!position[id])return;auto i=position[id]-1;auto moved=live.back();live[i]=moved;position[moved]=i+1;live.pop_back();position[id]=0;};
for(int i=0;i<10'000;++i){auto id=next++;engine.process({.action=Action::New,.id=id,.side=(i&1)?Side::Buy:Side::Sell,.price=(i&1)?99'000:101'000,.quantity=10});add_live(id);}
std::vector<OrderId>filled_makers;filled_makers.reserve(cap);std::uint64_t trades=0,accepted=0,capacity_rejects=0;auto wall=std::chrono::steady_clock::now();
for(std::uint64_t i=0;i<messages;++i){const auto kind=rng()%100;Command c;HdrHistogram*h;enum class Kind{New,Cancel,Reject}op;
 if(kind<30&&!live.empty()){auto victim=live[rng()%live.size()];c={.action=Action::Cancel,.id=victim};h=&successful_cancel_h;op=Kind::Cancel;}
 else if(kind<35){c={.action=Action::Cancel,.id=next+1+rng()%100'000};h=&rejected_cancel_h;op=Kind::Reject;}
 else{Side side=(rng()&1)?Side::Buy:Side::Sell;bool crossing=kind>=80;Price price=crossing?(side==Side::Buy?101'000:99'000):static_cast<Price>((side==Side::Buy?98'000:102'000)+(rng()%1000));c={.action=Action::New,.id=next++,.side=side,.price=price,.quantity=static_cast<Quantity>(1+rng()%20)};h=crossing?&match_h:&add_h;op=Kind::New;}
 filled_makers.clear();auto begin=ticks();auto status=engine.process(c,[&](const Trade&t){++trades;filled_makers.push_back(t.maker_id);});auto end=ticks();h->record(end-begin);
 for(auto id:filled_makers)if(!engine.find(id))remove_live(id);if(status==Status::Accepted){add_live(c.id);++accepted;}else if(status==Status::Filled)++accepted;else if(status==Status::Cancelled)remove_live(c.id);capacity_rejects+=status==Status::RejectedCapacity;
 if(op==Kind::Cancel&&status!=Status::Cancelled){std::cerr<<"live-id accounting failure\n";return 2;}if(op==Kind::Reject&&status!=Status::RejectedUnknown){std::cerr<<"rejected-cancel accounting failure\n";return 2;}
}
double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-wall).count();std::cout<<"messages="<<messages<<" accepted="<<accepted<<" trades="<<trades<<" resting="<<engine.order_count()<<" capacity_rejects="<<capacity_rejects<<" seconds="<<seconds<<" msg_per_sec="<<std::fixed<<std::setprecision(0)<<messages/seconds<<'\n';
auto print=[&](std::string_view name,const HdrHistogram&h){std::cout<<name<<' '<<timing_unit<<" count="<<h.count()<<" p50="<<h.percentile(50)<<" p99="<<h.percentile(99)<<" p99.9="<<h.percentile(99.9)<<" max="<<h.max()<<'\n';};print("add",add_h);print("cancel_success",successful_cancel_h);print("cancel_rejected",rejected_cancel_h);print("match",match_h);
}
