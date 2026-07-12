#include <benchmark/benchmark.h>
#include "lob/engine.hpp"
#include "lob/linear_tick_book.hpp"
#include "lob/map_book.hpp"
using namespace lob;
template<class Book>static void BM_Cancel(benchmark::State&state){constexpr std::size_t batch=4096;auto depth=static_cast<std::size_t>(state.range(0));BasicMatchingEngine<Book>e(1,static_cast<Price>(depth+200),1,depth+batch);for(std::size_t i=0;i<depth;++i)e.process({.action=Action::New,.id=i+1,.side=Side::Buy,.price=static_cast<Price>(100+i),.quantity=1});auto refill=[&]{for(std::size_t i=0;i<batch;++i)e.process({.action=Action::New,.id=depth+i+1,.side=Side::Buy,.price=50,.quantity=1});};refill();std::size_t cursor=0;for(auto _:state){benchmark::DoNotOptimize(e.process({.action=Action::Cancel,.id=depth+cursor+1}));if(++cursor==batch){state.PauseTiming();refill();cursor=0;state.ResumeTiming();}}state.SetItemsProcessed(state.iterations());}
BENCHMARK_TEMPLATE(BM_Cancel,TickBook)->Arg(100)->Arg(1'000)->Arg(10'000)->Arg(100'000);BENCHMARK_TEMPLATE(BM_Cancel,MapBook)->Arg(100)->Arg(1'000)->Arg(10'000)->Arg(100'000);
BENCHMARK_TEMPLATE(BM_Cancel,LinearTickBook)->Arg(100)->Arg(1'000)->Arg(10'000)->Arg(100'000);

template<class Book>static void BM_AdjacentBestRecovery(benchmark::State&state){constexpr std::size_t batch=4096;BasicMatchingEngine<Book>e(1,static_cast<Price>(batch+1),1,batch);auto refill=[&]{for(std::size_t i=0;i<batch;++i)e.process({.action=Action::New,.id=i+1,.side=Side::Buy,.price=static_cast<Price>(i+1),.quantity=1});};refill();std::size_t cursor=0;for(auto _:state){benchmark::DoNotOptimize(e.process({.action=Action::Cancel,.id=batch-cursor}));if(++cursor==batch){state.PauseTiming();refill();cursor=0;state.ResumeTiming();}}state.SetItemsProcessed(state.iterations());}
BENCHMARK_TEMPLATE(BM_AdjacentBestRecovery,TickBook);
BENCHMARK_TEMPLATE(BM_AdjacentBestRecovery,LinearTickBook);
template<class Book>static void BM_MatchTop(benchmark::State&state){BasicMatchingEngine<Book>e(1,1'000'000,1,1024);OrderId id=1;for(auto _:state){e.process({.action=Action::New,.id=id++,.side=Side::Sell,.price=500'000,.quantity=1});benchmark::DoNotOptimize(e.process({.action=Action::New,.id=id++,.side=Side::Buy,.price=500'000,.quantity=1}));}}BENCHMARK_TEMPLATE(BM_MatchTop,TickBook);BENCHMARK_TEMPLATE(BM_MatchTop,MapBook);BENCHMARK_MAIN();
