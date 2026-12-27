#pragma once
#include <array>
#include <cstdint>
#include <vector>
#include <algorithm>
#include <stdexcept>

namespace wxrd {
// All wire fields are unsigned little-endian 32-bit; signed values use two's complement.
constexpr uint32_t magic = 0x31525857; // WXR1
constexpr uint32_t maxFrame = 16 * 1024 * 1024;
constexpr uint32_t hevcMagic = 0x32525857; // WXR2 (HEVC video)
constexpr uint32_t port = 48990;
constexpr uint32_t avcCapability = 1, hevcCapability = 2;
inline uint8_t nalType(uint8_t header,bool hevc){return hevc ? uint8_t((header>>1)&63) : uint8_t(header&31);}
using Bytes = std::vector<uint8_t>;
using Packet = std::array<uint8_t, 16>;
enum Kind : uint32_t { Move=1, Button=2, Wheel=3, Key=4, Text=5, Release=6 };
inline uint32_t get(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24;
}
inline void put(uint8_t* p, uint32_t v) {
    for(int i=0;i<4;++i) p[i]=uint8_t(v>>(i*8));
}
inline Packet packet(uint32_t a,uint32_t b=0,uint32_t c=0,uint32_t d=0) {
    Packet p{}; put(p.data(),a);put(p.data()+4,b);put(p.data()+8,c);put(p.data()+12,d);return p;
}
inline bool validInput(const Packet& p) {
    const auto a=get(p.data()), b=get(p.data()+4), c=get(p.data()+8), d=get(p.data()+12);
    switch(a) {
    case Move:return b<=65535 && c<=65535 && d==0;
    case Button:return b>=1 && b<=5 && c<=1 && d==0;
    case Wheel:return int32_t(b)>=-1200 && int32_t(b)<=1200 && c<=1 && d==0;
    case Key:return b>=8 && b<=254 && c<=1 && d==0;
    case Text:return b>0 && b<=0xffff && c==0 && d==0;
    case Release:return b==0 && c==0 && d==0;
    default:return false;
    }
}
struct Nal { size_t start, payload, end; uint8_t type; };
inline std::vector<Nal> nals(const Bytes& b,bool hevc=false) {
    std::vector<Nal> out;
    for(size_t i=0;i+3<b.size();) {
        size_t n=0;
        if(b[i]==0 && b[i+1]==0) {
            if(b[i+2]==1) n=3;
            else if(i+4<b.size() && b[i+2]==0 && b[i+3]==1) n=4;
        }
        if(n && i+n<b.size()) {
            if(!out.empty()) out.back().end=i;
            out.push_back({i,i+n,b.size(),nalType(b[i+n],hevc)});
            i+=n+1;
        } else ++i;
    }
    return out;
}
// FFmpeg inserts an AUD before every coded picture. Preserve any leading SPS/PPS.
// Searching resumes at the prior chunk boundary, avoiding quadratic scans of 4K pictures.
class AccessUnits {
    Bytes data_;
    size_t scan_=0;
    bool seenAud_=false,hevc_=false;
public:
    explicit AccessUnits(bool hevc=false):hevc_(hevc){}
    template<class Emit> bool feed(const uint8_t* p,size_t n,Emit emit) {
        if(n>maxFrame || data_.size()+n>maxFrame) return false;
        data_.insert(data_.end(),p,p+n);
        while(scan_+3<data_.size()) {
            size_t i=scan_, h=0;
            if(data_[i]==0 && data_[i+1]==0) {
                if(data_[i+2]==1) h=3;
                else if(data_[i+2]==0 && data_[i+3]==1) {
                    if(i+4>=data_.size()) break;
                    h=4;
                }
            }
            if(h && nalType(data_[i+h],hevc_)==(hevc_?35:9)) {
                if(seenAud_) {
                    if(!emit(data_.data(),i)) return false;
                    data_.erase(data_.begin(),data_.begin()+i);
                    scan_=0;
                }
                seenAud_=true; scan_+=h+1;
            } else ++scan_;
        }
        return true;
    }
};
// Bounds of display image in widget coordinates. Zoom/pan purely local.
struct Viewport {
    double x,y,w,h;
    static Viewport fit(double vw,double vh,double sw,double sh,double zoom=1,double panX=0,double panY=0) {
        auto s=std::min(vw/sw,vh/sh)*zoom;
        return {(vw-sw*s)/2+panX,(vh-sh*s)/2+panY,sw*s,sh*s};
    }
    // Transform between consecutive gesture midpoints, then clamp pan to the image.
    static std::array<double,3> gesture(double vw,double vh,double sw,double sh,
        double zoom,double panX,double panY,double oldX,double oldY,double newX,double newY,double scale){
        auto old=fit(vw,vh,sw,sh,zoom,panX,panY);
        double u=(oldX-old.x)/old.w,v=(oldY-old.y)/old.h;
        double nextZoom=std::clamp(zoom*scale,1.0,8.0);
        auto next=fit(vw,vh,sw,sh,nextZoom);
        double mx=std::max(0.0,(next.w-vw)/2),my=std::max(0.0,(next.h-vh)/2);
        return {nextZoom,std::clamp(newX-next.x-u*next.w,-mx,mx),
                         std::clamp(newY-next.y-v*next.h,-my,my)};
    }
    bool contains(double px,double py) const {return px>=x&&py>=y&&px<x+w&&py<y+h;}
    std::array<uint32_t,2> point(double px,double py) const {
        auto c=[](double v){return uint32_t(std::clamp(v,0.0,1.0)*65535.0+0.5);};
        return {c((px-x)/w),c((py-y)/h)};
    }
};
}
