#include "../common/protocol.hpp"
#include <fstream>
#include <cassert>
#include <iostream>
using namespace wxrd;
int main(int argc,char** argv){
    if(argc!=2)return 2;
    std::ifstream in(argv[1],std::ios::binary);
    if(!in)return 2;
    AccessUnits parser;std::array<uint8_t,317> chunk{};
    int pics=0, idrs=0;
    while(in.read(reinterpret_cast<char*>(chunk.data()),chunk.size())||in.gcount()){
        if(!parser.feed(chunk.data(),size_t(in.gcount()),[&](const uint8_t* p,size_t n){
            Bytes data(p,p+n);auto ns=nals(data);
            int aud=0;bool slice=false,sps=false,pps=false,idr=false;
            for(auto nal:ns){aud+=nal.type==9;slice|=nal.type==1||nal.type==5;sps|=nal.type==7;pps|=nal.type==8;idr|=nal.type==5;}
            assert(aud==1&&slice);
            if(pics==0)assert(sps&&pps&&idr);
            if(idr)++idrs;
            ++pics;return true;
        }))return 1;
    }
    assert(pics==29); // One frame deliberately buffered until the next AUD.
    assert(idrs>=2);
    std::cout<<"Real H.264 stream: "<<pics<<" complete access units; "<<idrs<<" IDRs\n";
}
