#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <fstream>
#include <iostream>
#include <iterator>
#include "avc_decoder.hpp"
#include "../../common/protocol.hpp"
int main(int argc,char** argv) {
    using namespace wxrd;
    try {
        const uint8_t nv12[]={16,235,16,235,128,128};
        auto f=video::nv12ToBgra(nv12,sizeof(nv12),2,2,2,2);
        if(f.bgra!=std::vector<uint32_t>{0xff000000,0xffffffff,0xff000000,0xffffffff})return 1;
        bool rejected=false;
        try{video::nv12ToBgra(nv12,2,2,2,2,2);}catch(const std::runtime_error&){rejected=true;}
        if(!rejected)return 2;
        const uint8_t padded[]={16,235,0,0,16,235,0,0,128,128,0,0};
        if(video::nv12ToBgra(padded,sizeof(padded),4,2,2,2).bgra!=f.bgra)return 3;
        std::cout<<"NV12 conversion and bounds passed\n";
        if(argc<2)return 0;
        if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return 4;
        if(FAILED(MFStartup(MF_VERSION))){CoUninitialize();return 5;}
        int result=0;
        try{
            std::ifstream in(argv[1],std::ios::binary);if(!in)throw std::runtime_error("Cannot open AVC fixture");
            Bytes stream((std::istreambuf_iterator<char>(in)),{});
            video::AvcDecoder d(320,240,30);AccessUnits units;unsigned count=0;
            auto emit=[&](const uint8_t* p,size_t n){
                d.push(Bytes(p,p+n),[&](video::Frame&& image){
                    if(image.width!=320||image.height!=240||image.bgra.size()!=320*240)throw std::runtime_error("Bad decoded dimensions");
                    ++count;
                });return true;
            };
            if(!units.feed(stream.data(),stream.size(),emit)||count<10)throw std::runtime_error("Too few decoded AVC frames");
            std::cout<<"Media Foundation AVC fixture: "<<count<<" decoded frames\n";
        }catch(const std::exception& e){std::cerr<<e.what()<<"\n";result=6;}
        MFShutdown();CoUninitialize();return result;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 7;}
}
