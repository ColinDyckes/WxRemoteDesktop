#pragma once
#include "../common/protocol.hpp"
#include <deque>
#include <utility>
namespace wxrd {
// Caller serializes access. Never discard dependent pictures and then decode them
// against an incomplete reference chain: resume only at a self-contained IDR.
class AuQueue {
public:
    struct Item { Bytes bytes; bool reset; };
    static constexpr size_t capacity=8, byteLimit=32*1024*1024;
private:
    std::deque<Item> queue_;
    size_t bytes_=0;
    bool needIdr_=true;
    uint64_t dropped_=0;
    static bool restart(const Bytes& au) {
        bool sps=false,pps=false,idr=false;
        for(auto n:nals(au)){sps|=n.type==7;pps|=n.type==8;idr|=n.type==5;}
        return sps&&pps&&idr;
    }
public:
    void resync(){dropped_+=queue_.size();queue_.clear();bytes_=0;needIdr_=true;}
    bool push(Bytes au) {
        if(queue_.size()>=capacity||bytes_+au.size()>byteLimit){
            resync();
        }
        if(needIdr_&&!restart(au)){++dropped_;return false;}
        bool reset=needIdr_;needIdr_=false;bytes_+=au.size();
        queue_.push_back({std::move(au),reset});return true;
    }
    bool empty()const{return queue_.empty();}
    size_t size()const{return queue_.size();}
    uint64_t dropped()const{return dropped_;}
    Item pop(){auto item=std::move(queue_.front());queue_.pop_front();bytes_-=item.bytes.size();return item;}
};
}
