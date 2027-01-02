#pragma once
#include "protocol.hpp"
#include <algorithm>
#include <cstdint>

namespace wxrd {
// Clip the quad in screen coordinates, keeping the original source UV mapping.
struct VideoQuad {
    float left,bottom,right,top,u0,v0,u1,v1;
    static VideoQuad clipped(const Viewport& v,double w,double h){
        const double x0=std::clamp(v.x,0.0,w),x1=std::clamp(v.x+v.w,0.0,w);
        const double y0=std::clamp(v.y,0.0,h),y1=std::clamp(v.y+v.h,0.0,h);
        return {float(2*x0/w-1),float(1-2*y1/h),float(2*x1/w-1),float(1-2*y0/h),
                float((x0-v.x)/v.w),float(1-(y1-v.y)/v.h),float((x1-v.x)/v.w),float(1-(y0-v.y)/v.h)};
    }
};
// GUI-thread render request gate. Coalesce intermediate viewport changes; never
// deliberately request a second paint while a paint/composition is outstanding.
// A watchdog recovers a lost/coalesced Qt update, not an in-flight GPU abort.
struct PresentationGate {
    static constexpr int64_t normalMs=8, gestureMs=16, watchdogMs=100;
    int64_t requestedAt=-1,lastRequest=-1;
    uint64_t requests=0,coalesced=0,watchdogs=0;
    bool request(int64_t now,bool gesture,bool urgent=false){
        if(requestedAt>=0){
            if(now-requestedAt<watchdogMs){++coalesced;return false;}
            ++watchdogs;requestedAt=-1;
        }
        if(!urgent&&lastRequest>=0&&now-lastRequest<(gesture?gestureMs:normalMs)){
            ++coalesced;return false;
        }
        requestedAt=lastRequest=now;++requests;return true;
    }
    void swapped(){requestedAt=-1;}
    void reset(){*this=PresentationGate{};}
};
struct ReceivePacing {
    static constexpr unsigned batch=4;
    static constexpr size_t highWater=8;
    int64_t blockedSince=-1;
    enum Decision { Feed, Defer, Restart };
    Decision inspect(size_t depth,int64_t now){
        if(depth<highWater){blockedSince=-1;return Feed;}
        if(blockedSince<0)blockedSince=now;
        return now-blockedSince>=300?Restart:Defer;
    }
    void reset(){blockedSince=-1;}
};
// Retry count is advanced when each fresh connection actually starts.
struct ReconnectSequence {
    static constexpr unsigned maximum=5;
    unsigned attempts=0;
    void reset(){attempts=0;}
    bool exhausted() const {return attempts>=maximum;}
    int delayMs() const {return exhausted()?0:500*(1<<attempts);}
    bool begin(){if(exhausted())return false;++attempts;return true;}
};
struct RecoveryBudget {
    int64_t windowStart=-1;
    unsigned count=0;
    bool allow(int64_t now){
        if(windowStart<0||now-windowStart>=60000){windowStart=now;count=0;}
        if(count>=3)return false;
        ++count;return true;
    }
};
}
