#pragma once
#include <cstdint>
#include <string_view>
namespace lob {
using OrderId=std::uint64_t; using OwnerId=std::uint64_t; using Price=std::int64_t; using Quantity=std::uint32_t;
enum class Side:std::uint8_t{Buy,Sell}; enum class Action:std::uint8_t{New,Cancel,Modify,AddResting};
enum class SelfTradePolicy:std::uint8_t{Allow,CancelAggressor,CancelResting,DecrementBoth};
enum class SelfTradeAction:std::uint8_t{CancelAggressor,CancelResting,DecrementBoth};
struct Command{Action action{}; OrderId id{}; Side side{}; Price price{}; Quantity quantity{}; OwnerId owner_id{};};
struct Trade{OrderId maker_id{},taker_id{}; Price price{}; Quantity quantity{};};
struct SelfTradePrevention{SelfTradeAction action{};OrderId resting_id{};OrderId aggressor_id{};OwnerId owner_id{};Price price{};Quantity quantity{};};
enum class Status:std::uint8_t{Accepted,Cancelled,Modified,Filled,SelfTradePrevented,RejectedDuplicate,RejectedUnknown,RejectedPrice,RejectedCapacity,RejectedQuantity};
constexpr std::string_view to_string(Status s) noexcept { switch(s){case Status::Accepted:return"accepted";case Status::Cancelled:return"cancelled";case Status::Modified:return"modified";case Status::Filled:return"filled";case Status::SelfTradePrevented:return"self_trade_prevented";case Status::RejectedDuplicate:return"rejected_duplicate";case Status::RejectedUnknown:return"rejected_unknown";case Status::RejectedPrice:return"rejected_price";case Status::RejectedCapacity:return"rejected_capacity";case Status::RejectedQuantity:return"rejected_quantity";} return"unknown"; }
}
