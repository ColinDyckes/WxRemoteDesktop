#include "../common/protocol.hpp"
#include "../common/diagnostics.hpp"
#include "../common/client_flow.hpp"
#include "../common/live_frame_gate.hpp"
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
    auto fitQuad=VideoQuad::clipped(v,1920,1200);
    assert(fitQuad.left==-1&&fitQuad.right==1&&std::abs(fitQuad.top-.9f)<1e-6f);
    assert(fitQuad.u0==0&&fitQuad.u1==1&&fitQuad.v0==0&&fitQuad.v1==1);
    auto clipped=VideoQuad::clipped(z,1920,1080);
    assert(clipped.left==-1&&clipped.right==1&&clipped.top==1&&clipped.bottom==-1);
    assert(std::abs(clipped.u0-float((0-z.x)/z.w))<1e-6f);
    assert(std::abs(clipped.u1-float((1920-z.x)/z.w))<1e-6f);
    assert(std::abs(clipped.v0-.25f)<1e-6f&&std::abs(clipped.v1-.75f)<1e-6f);
    LatestDecodedOutput pending;
    assert(!pending.has()&&pending.offer(1)==-1);
    assert(pending.offer(2)==1&&pending.offer(3)==2);
    assert(pending.has()&&pending.take()==3&&!pending.has());
    assert(pending.offer(4)==-1&&pending.take()==4);
    LiveFrameGate nativeGate;
    assert(!nativeGate.busy());
    assert(nativeGate.claim(10)&&nativeGate.busy());
    assert(!nativeGate.claim(11)&&nativeGate.age(15)==5);
    nativeGate.complete();assert(!nativeGate.busy()&&nativeGate.claim(16));
    nativeGate.close();assert(!nativeGate.busy()&&!nativeGate.claim(20));
    PresentationGate gate;
    assert(gate.request(0,false)); // first frame
    assert(!gate.request(1,true)); // even urgent requests cannot interrupt composition
    assert(!gate.request(2,false,true));
    gate.swapped();
    assert(!gate.request(7,false)&&gate.request(8,false));
    gate.swapped();
    assert(!gate.request(23,true)&&gate.request(24,true)); // gesture cadence
    gate.swapped();
    assert(gate.request(25,false,true)); // final transform can be submitted immediately
    assert(!gate.request(124,false,true)&&gate.request(125,false,true)); // lost swap watchdog
    assert(gate.watchdogs==1&&gate.requests==5);
    gate.reset();assert(gate.requests==0&&gate.request(0,false));
    ReceivePacing pacing;assert(pacing.inspect(0,0)==ReceivePacing::Feed);
    assert(pacing.inspect(8,10)==ReceivePacing::Defer);
    assert(pacing.inspect(8,309)==ReceivePacing::Defer);
    assert(pacing.inspect(8,310)==ReceivePacing::Restart);
    assert(pacing.inspect(7,311)==ReceivePacing::Feed);
    assert(pacing.inspect(8,312)==ReceivePacing::Defer);
    ReconnectSequence reconnect;
    for(int delay:{500,1000,2000,4000,8000}){assert(reconnect.delayMs()==delay);assert(reconnect.begin());}
    assert(reconnect.exhausted()&&!reconnect.begin()&&reconnect.delayMs()==0);
    reconnect.reset();assert(reconnect.attempts==0&&reconnect.delayMs()==500);
    RecoveryBudget budget;assert(budget.allow(0)&&budget.allow(1)&&budget.allow(2));
    assert(!budget.allow(59999)&&budget.allow(60000));
    uint64_t vnum=0;assert(progressNumber("dup_frames= 42","dup_frames",vnum)&&vnum==42);
    assert(!progressNumber("dup_frames=N/A","dup_frames",vnum));
    assert(!progressNumber("dup_frames=-1","dup_frames",vnum));
    Stage stage;assert(stage.age(monotonicMs())==-1);stage.mark();assert(stage.count==1&&stage.age(monotonicMs())>=0);
    std::cout<<"Protocol, input validation, AUD fragmentation and viewport tests passed\n";
}
