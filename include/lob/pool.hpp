#pragma once
#include <cstddef>
#include <memory>
#include "lob/node.hpp"
namespace lob { class OrderPool{public:explicit OrderPool(std::size_t c):storage_(std::make_unique<OrderNode[]>(c)){for(std::size_t i=0;i<c;++i){storage_[i].next=free_;free_=&storage_[i];}} OrderNode*acquire()noexcept{if(!free_)[[unlikely]]return nullptr;auto*n=free_;free_=free_->next;*n={};++used_;return n;}void release(OrderNode*n)noexcept{n->next=free_;free_=n;--used_;}[[nodiscard]]std::size_t used()const noexcept{return used_;}private:std::unique_ptr<OrderNode[]>storage_;std::size_t used_{};OrderNode*free_{};}; }
