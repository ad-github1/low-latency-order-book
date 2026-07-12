#pragma once
#include "lob/types.hpp"
namespace lob {
struct OrderNode{OrderId id{};OwnerId owner_id{};Price price{};Quantity quantity{};Side side{};OrderNode*prev{};OrderNode*next{};};
struct Level{OrderNode*head{};OrderNode*tail{};Quantity total{};std::uint32_t count{};
 void push_back(OrderNode*n)noexcept{n->prev=tail;n->next=nullptr;if(tail)tail->next=n;else head=n;tail=n;total+=n->quantity;++count;}
 void erase(OrderNode*n)noexcept{if(n->prev)n->prev->next=n->next;else head=n->next;if(n->next)n->next->prev=n->prev;else tail=n->prev;total-=n->quantity;--count;n->prev=n->next=nullptr;}
 [[nodiscard]]bool empty()const noexcept{return head==nullptr;}};
}
