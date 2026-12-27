#include "../common/protocol.hpp"
#include "../common/diagnostics.hpp"
#include <cmath>
#include <cassert>
#include "../host/config.hpp"
#include <iostream>
using namespace wxrd;
int main() {
    auto p=packet(Move,65535,123); assert(validInput(p)); assert(get(p.data()+4)==65535);
    assert(!validInput(packet(Move,65536))); assert(!validInput(packet(Key,1,1)));
    assert(validInput(packet(Wheel,uint32_t(-120),1))); assert(!validInput(packet(Wheel,1201)));
    assert(validInput(packet(Text,0xd83d))); assert(!validInput(packet(Text,0x10000)));
    assert(validInput(packet(Release))); assert(!validInput(packet(Release,1)));
    Bytes stream={0,0,0,1,0x67,1,2,0,0,1,0x68,3,0,0,0,1,9,0xf0,0,0,1,0x65,4,5,
        0,0,1,9,0xf0,0,0,1,0x41,6,7,0,0,0,1,9,0xf0,0,0,1,0x41,8};
    for(size_t chunk=1;chunk<=stream.size();++chunk) {
        AccessUnits parser; std::vector<Bytes> frames;
        for(size_t i=0;i<stream.size();i+=chunk)
            assert(parser.feed(stream.data()+i,std::min(chunk,stream.size()-i),[&](auto p,size_t n){frames.emplace_back(p,p+n);return true;}));
        assert(frames.size()==2);
        auto ns=nals(frames[0]);assert(ns.size()==4 && ns[0].type==7 && ns[1].type==8 && ns[2].type==9 && ns[3].type==5);
        assert(nals(frames[1]).size()==2 && nals(frames[1])[1].type==1);
    }
    // HEVC AUD type 35, VPS/SPS/PPS and IRAP first picture.
    Bytes hevc={0,0,0,1,64,1,3,0,0,1,66,1,4,0,0,1,68,1,5,0,0,1,70,1,0x50,0,0,1,38,1,6,
        0,0,1,70,1,0x50,0,0,1,2,1,7,0,0,1,70,1,0x50,0,0,1,2,1,8};
    for(size_t chunk=1;chunk<=hevc.size();++chunk){
        AccessUnits parser(true);std::vector<Bytes> frames;
        for(size_t i=0;i<hevc.size();i+=chunk)
            assert(parser.feed(hevc.data()+i,std::min(chunk,hevc.size()-i),[&](auto p,size_t n){frames.emplace_back(p,p+n);return true;}));
        assert(frames.size()==2);auto ns=nals(frames[0],true);
        assert(ns.size()==5&&ns[0].type==32&&ns[1].type==33&&ns[2].type==34&&ns[3].type==35&&ns[4].type==19);
    }
    config::Values cfg{{L"bindAddress",L"192.168.68.89"},{L"port",L"48990"},{L"ffmpegPath",L"C:\\ffmpeg\\bin\\ffmpeg.exe"}};
    assert(config::parse(config::serialize(cfg))==cfg);assert(config::integer(cfg,L"port",1,65535)==48990);
    bool rejected=false;try{config::parse(L"{\"port\":1,\"port\":2}");}catch(...){rejected=true;}assert(rejected);
    auto v=Viewport::fit(1920,1200,3840,2160);
    assert(v.x==0 && v.y==60 && v.w==1920 && v.h==1080);
    assert(!v.contains(1,59)); assert(v.point(960,600)[0]==32768);
    assert(v.point(1920,1140)[1]==65535);
    auto z=Viewport::fit(1920,1080,3840,2160,2,120,0);
    assert(z.point(1080,540)[0]==32768);
    // Both finger movement and scale act on the old midpoint; preserve source anchor.
    auto gesture=Viewport::gesture(1920,1080,3840,2160,2,0,0,900,500,980,550,1.25);
    auto before=Viewport::fit(1920,1080,3840,2160,2);
    auto after=Viewport::fit(1920,1080,3840,2160,gesture[0],gesture[1],gesture[2]);
    assert(before.point(900,500)==after.point(980,550));
    auto fitAgain=Viewport::gesture(1920,1080,3840,2160,2,20,40,900,500,980,550,0.1);
    assert(fitAgain[0]==1&&fitAgain[1]==0&&fitAgain[2]==0);
    assert(std::string(clientStall(3000,3000,3000,3000,3000,3000,3000))=="no video bytes");
    assert(std::string(clientStall(3000,5,3000,3000,3000,3000,3000))=="incomplete access unit");
    assert(std::string(clientStall(3000,5,5,3000,3000,3000,3000))=="decoder input stalled");
    assert(std::string(clientStall(3000,5,5,5,3000,3000,3000))=="decoder output stalled");
    assert(std::string(clientStall(3000,5,5,5,5,3000,3000))=="SurfaceTexture stalled");
    assert(std::string(clientStall(3000,5,5,5,5,5,3000))=="presentation stalled");
    assert(std::string(clientStall(3000,5,5,5,5,5,5))=="flowing");
    uint64_t vnum=0;assert(progressNumber("dup_frames= 42","dup_frames",vnum)&&vnum==42);
    assert(!progressNumber("dup_frames=N/A","dup_frames",vnum));
    assert(!progressNumber("dup_frames=-1","dup_frames",vnum));
    Stage stage;assert(stage.age(monotonicMs())==-1);stage.mark();assert(stage.count==1&&stage.age(monotonicMs())>=0);
    std::cout<<"Protocol, input validation, AUD fragmentation and viewport tests passed\n";
}
