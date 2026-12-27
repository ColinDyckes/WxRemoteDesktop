#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <algorithm>

namespace wxrd {
inline int64_t monotonicMs(){
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Stage {
    std::atomic<uint64_t> count{0};
    std::atomic<int64_t> last{0};
    void mark(uint64_t n=1){count.fetch_add(n,std::memory_order_relaxed);last.store(monotonicMs(),std::memory_order_relaxed);}
    void reset(){count=0;last=0;}
    int64_t age(int64_t now) const {auto t=last.load();return t?std::max<int64_t>(0,now-t):-1;}
};
// Classifies the earliest blocked boundary; -1 means the stage has not run yet.
inline const char* clientStall(int64_t sinceStart,int64_t bytesAge,int64_t rxAge,
                               int64_t submitAge,int64_t decodeAge,int64_t textureAge,
                               int64_t presentAge,int64_t limit=2000){
    if(sinceStart<limit)return "warming up";
    auto old=[&](int64_t age){return age<0||age>=limit;};
    if(old(bytesAge))return "no video bytes";
    if(old(rxAge))return "incomplete access unit";
    if(old(submitAge))return "decoder input stalled";
    if(old(decodeAge))return "decoder output stalled";
    if(old(textureAge))return "SurfaceTexture stalled";
    if(old(presentAge))return "presentation stalled";
    return "flowing";
}
// Read FFmpeg machine progress fields without parsing arbitrary error strings.
inline bool progressNumber(const std::string& line,const std::string& key,uint64_t& value){
    if(line.compare(0,key.size()+1,key+"=")!=0)return false;
    auto text=line.substr(key.size()+1);
    auto first=text.find_first_not_of(" \t");if(first==std::string::npos)return false;
    auto last=text.find_last_not_of(" \t\r");text=text.substr(first,last-first+1);
    if(text.empty()||text.find_first_not_of("0123456789")!=std::string::npos)return false;
    try{value=std::stoull(text);return true;}catch(...){return false;}
}
}
