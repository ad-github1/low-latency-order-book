#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <limits>
#include <stdexcept>
#include "lob/node.hpp"
namespace lob { class IdIndex{enum class State:std::uint8_t{Empty,Full};struct Slot{OrderId key{};OrderNode*value{};State state{};};public:explicit IdIndex(std::size_t n):capacity_(table_capacity(n)),mask_(capacity_-1),slots_(std::make_unique<Slot[]>(capacity_)){}
[[nodiscard]]OrderNode*find(OrderId id)const noexcept{for(std::size_t i=mix(id)&mask_,p=0;p<capacity_;++p,i=(i+1)&mask_){auto&s=slots_[i];if(s.state==State::Empty)return nullptr;if(s.key==id)return s.value;}return nullptr;}
bool insert(OrderId id,OrderNode*n)noexcept{for(std::size_t i=mix(id)&mask_,p=0;p<capacity_;++p,i=(i+1)&mask_){auto&s=slots_[i];if(s.state==State::Full&&s.key==id)return false;if(s.state==State::Empty){s={id,n,State::Full};++size_;return true;}}return false;}
bool erase(OrderId id)noexcept{for(std::size_t i=mix(id)&mask_,p=0;p<capacity_;++p,i=(i+1)&mask_){auto&s=slots_[i];if(s.state==State::Empty)return false;if(s.key==id){std::size_t hole=i;for(std::size_t j=(i+1)&mask_;slots_[j].state==State::Full;j=(j+1)&mask_){auto ideal=mix(slots_[j].key)&mask_;if(((j-ideal)&mask_)>=((j-hole)&mask_)){slots_[hole]=slots_[j];hole=j;}}slots_[hole]={};--size_;return true;}}return false;}[[nodiscard]]std::size_t size()const noexcept{return size_;}
private:static std::size_t table_capacity(std::size_t n){constexpr auto max_requested=std::size_t{1}<<(std::numeric_limits<std::size_t>::digits-2);if(n==0||n>max_requested)throw std::invalid_argument("invalid id-index capacity");return std::bit_ceil(n*2);}static constexpr std::uint64_t mix(std::uint64_t x)noexcept{x^=x>>30;x*=0xbf58476d1ce4e5b9ULL;x^=x>>27;x*=0x94d049bb133111ebULL;return x^(x>>31);}std::size_t capacity_,mask_,size_{};std::unique_ptr<Slot[]>slots_;}; }
