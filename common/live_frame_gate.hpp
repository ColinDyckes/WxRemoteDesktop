#pragma once
#include <atomic>
#include <cstdint>

namespace wxrd {
// Decoder-thread-only mailbox: the newest completed output index wins.
struct LatestDecodedOutput {
    int64_t pending=-1;
    int64_t offer(int64_t index){auto old=pending;pending=index;return old;}
    int64_t take(){auto result=pending;pending=-1;return result;}
    bool has() const{return pending>=0;}
};
// Exactly one released codec output may be awaiting acquisition/presentation.
// The codec thread can keep one newer decoded output index privately; it must
// release the superseded index with render=false, never drop compressed AUs.
class LiveFrameGate {
    std::atomic<bool> busy_{false},closed_{false};
    std::atomic<int64_t> since_{0};
public:
    bool claim(int64_t now){
        if(closed_.load(std::memory_order_acquire))return false;
        bool expected=false;
        if(!busy_.compare_exchange_strong(expected,true))return false;
        since_.store(now,std::memory_order_release);return true;
    }
    void complete(){since_.store(0,std::memory_order_release);busy_.store(false,std::memory_order_release);}
    void close(){closed_.store(true,std::memory_order_release);complete();}
    bool busy() const{return busy_.load(std::memory_order_acquire);}
    int64_t age(int64_t now) const{auto t=since_.load(std::memory_order_acquire);return t>0?now-t:0;}
};
}
