#pragma once
#include "../common/protocol.hpp"
#include "../common/diagnostics.hpp"
#include "../common/live_frame_gate.hpp"
#include <memory>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <android/native_window.h>
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <deque>
#include <mutex>
#include <thread>
#include <cstring>
#include <string>
#include <QString>

class Decoder {
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<wxrd::Bytes> queue_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    size_t queuedBytes_=0;
    uint64_t generation_=0;
    ANativeWindow* window_=nullptr;
    std::shared_ptr<wxrd::LiveFrameGate> liveGate_;
    int width_=0,height_=0,fps_=0; bool hevc_=false;
    void fail(const char* why) {
        std::lock_guard<std::mutex> lock(mutex_);
        error=why;stop_=true;wake_.notify_all();
    }
    void run() {
        AMediaCodec* codec=nullptr;
        bool configured=false, started=false;
        int64_t pts=1000; // Nonzero timestamp distinguishes the first real texture from an empty surface.
        std::string failure;
        wxrd::Bytes current;
        wxrd::LatestDecodedOutput pending;
        while(true){
            {
                std::unique_lock<std::mutex> lock(mutex_);
                if(stop_)break;
                if(current.empty()&&queue_.empty())wake_.wait_for(lock,std::chrono::milliseconds(4));
                if(stop_)break;
                if(current.empty()&&!queue_.empty()){
                    current=std::move(queue_.front());queue_.pop_front();queuedBytes_-=current.size();
                }
            }
            if(!configured&&!current.empty()){
                auto ns=wxrd::nals(current,hevc_);
                wxrd::Bytes vps,sps,pps;bool idr=false;
                for(const auto& n:ns){
                    if(hevc_&&n.type==32)vps.assign(current.begin()+n.start,current.begin()+n.end);
                    if(n.type==(hevc_?33:7))sps.assign(current.begin()+n.start,current.begin()+n.end);
                    if(n.type==(hevc_?34:8))pps.assign(current.begin()+n.start,current.begin()+n.end);
                    if(hevc_?(n.type>=16&&n.type<=21):n.type==5)idr=true;
                }
                if((hevc_&&vps.empty())||sps.empty()||pps.empty()||!idr){failure="First picture lacks SPS/PPS/IDR";break;}
                codec=AMediaCodec_createDecoderByType(hevc_?"video/hevc":"video/avc");
                if(!codec){failure="No matching decoder";break;}
                char* name=nullptr;
                if(AMediaCodec_getName(codec,&name)==AMEDIA_OK&&name){
                    {std::lock_guard<std::mutex> lock(mutex_);codecName_=name;}
                    AMediaCodec_releaseName(codec,name);
                }
                auto* fmt=AMediaFormat_new();
                if(!fmt){failure="Cannot create media format";break;}
                AMediaFormat_setString(fmt,AMEDIAFORMAT_KEY_MIME,hevc_?"video/hevc":"video/avc");
                AMediaFormat_setInt32(fmt,AMEDIAFORMAT_KEY_WIDTH,width_);
                AMediaFormat_setInt32(fmt,AMEDIAFORMAT_KEY_HEIGHT,height_);
                AMediaFormat_setInt32(fmt,AMEDIAFORMAT_KEY_FRAME_RATE,fps_);
                AMediaFormat_setInt32(fmt,AMEDIAFORMAT_KEY_MAX_INPUT_SIZE,int32_t(wxrd::maxFrame));
                AMediaFormat_setInt32(fmt,"low-latency",1);
                if(hevc_){vps.insert(vps.end(),sps.begin(),sps.end());vps.insert(vps.end(),pps.begin(),pps.end());AMediaFormat_setBuffer(fmt,"csd-0",vps.data(),vps.size());}
                else {AMediaFormat_setBuffer(fmt,"csd-0",sps.data(),sps.size());AMediaFormat_setBuffer(fmt,"csd-1",pps.data(),pps.size());}
                auto status=AMediaCodec_configure(codec,fmt,window_,nullptr,0);
                AMediaFormat_delete(fmt);
                if(status!=AMEDIA_OK){failure="MediaCodec configure failed";break;}
                if(AMediaCodec_start(codec)!=AMEDIA_OK){failure="MediaCodec start failed";break;}
                started=configured=true;
            }
            if(!configured)continue;
            if(!current.empty()){
                auto id=AMediaCodec_dequeueInputBuffer(codec,0);
                if(id>=0){
                    size_t cap=0;auto* buf=AMediaCodec_getInputBuffer(codec,size_t(id),&cap);
                    if(!buf||cap<current.size()){failure="Decoder input buffer too small";break;}
                    std::memcpy(buf,current.data(),current.size());
                    if(AMediaCodec_queueInputBuffer(codec,size_t(id),0,current.size(),pts,0)!=AMEDIA_OK){failure="Decoder input failed";break;}
                    submitted.mark();pts+=1000000/fps_;current.clear();
                }else if(id!=AMEDIACODEC_INFO_TRY_AGAIN_LATER){failure="Decoder dequeue input failed";break;}else ++inputWaits;
            }
            AMediaCodecBufferInfo info{};
            while(!stop_){
                auto id=AMediaCodec_dequeueOutputBuffer(codec,&info,0);
                if(id>=0){
                    output.mark();rendered.fetch_add(1,std::memory_order_release);
                    if(liveGate_){
                        auto old=pending.offer(id);
                        if(old>=0){
                            if(AMediaCodec_releaseOutputBuffer(codec,size_t(old),false)!=AMEDIA_OK){failure="Decoder superseded output release failed";break;}
                            ++decodedDrops;
                        }
                    }else{
                        if(AMediaCodec_releaseOutputBuffer(codec,size_t(id),true)!=AMEDIA_OK){failure="Decoder surface release failed";break;}
                        ++surfaceReleases;
                    }
                }else if(id==AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED){
                    auto* f=AMediaCodec_getOutputFormat(codec);
                    if(f){
                        int32_t w=0,h=0;
                        if(AMediaFormat_getInt32(f,AMEDIAFORMAT_KEY_WIDTH,&w)&&AMediaFormat_getInt32(f,AMEDIAFORMAT_KEY_HEIGHT,&h)){
                            // Some codecs report aligned dimensions; dimensions from host are display dimensions.
                            decodedW=w;decodedH=h;
                        }
                        AMediaFormat_delete(f);
                    }
                }else if(id==AMEDIACODEC_INFO_TRY_AGAIN_LATER)break;
                else if(id==AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)continue;
                else{failure="Decoder output failed";break;}
            }
            if(!failure.empty())break;
            if(!stop_&&pending.has()&&liveGate_&&liveGate_->claim(wxrd::monotonicMs())){
                auto id=pending.take();
                if(AMediaCodec_releaseOutputBuffer(codec,size_t(id),true)!=AMEDIA_OK){
                    liveGate_->complete();failure="Decoder native surface release failed";break;
                }
                ++surfaceReleases;
            }
            if(!current.empty())std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if(codec&&pending.has())AMediaCodec_releaseOutputBuffer(codec,size_t(pending.take()),false);
        if(codec){if(started)AMediaCodec_stop(codec);AMediaCodec_delete(codec);}
        if(!failure.empty())fail(failure.c_str());
    }
    std::string error,codecName_;
public:
    std::atomic<uint64_t> rendered{0},decodedDrops{0},surfaceReleases{0};
    wxrd::Stage submitted,output;
    std::atomic<uint64_t> queueRejects{0},inputWaits{0};
    std::atomic<int> decodedW{0},decodedH{0};
    ~Decoder(){stop();}
    bool start(ANativeWindow* surface,int w,int h,int fps,bool hevc=false,std::shared_ptr<wxrd::LiveFrameGate> gate={},uint64_t generation=0) {
        stop();if(!surface)return false;
        liveGate_=std::move(gate);decodedDrops=surfaceReleases=0;window_=surface;ANativeWindow_acquire(window_);width_=w;height_=h;fps_=fps;hevc_=hevc;rendered=0;decodedW=0;decodedH=0;submitted.reset();output.reset();queueRejects=0;inputWaits=0;
        {std::lock_guard<std::mutex> lock(mutex_);stop_=false;generation_=generation;error.clear();codecName_.clear();queue_.clear();queuedBytes_=0;}
        thread_=std::thread(&Decoder::run,this);return true;
    }
    void requestStop(){std::lock_guard<std::mutex> lock(mutex_);stop_=true;generation_=0;wake_.notify_all();}
    void stop(){
        requestStop();
        if(thread_.joinable())thread_.join();
        if(window_){ANativeWindow_release(window_);window_=nullptr;}
        liveGate_.reset();
        std::lock_guard<std::mutex> lock(mutex_);queue_.clear();queuedBytes_=0;
    }
    bool push(wxrd::Bytes data,uint64_t generation=0) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(stop_||generation!=generation_||queue_.size()>=12||queuedBytes_+data.size()>32u*1024u*1024u){++queueRejects;return false;}
        queuedBytes_+=data.size();queue_.push_back(std::move(data));wake_.notify_one();return true;
    }
        QString codecName(){std::lock_guard<std::mutex> lock(mutex_);return QString::fromStdString(codecName_);}
    std::pair<size_t,size_t> queueDepth(){std::lock_guard<std::mutex> lock(mutex_);return {queue_.size(),queuedBytes_};}
    QString errorText(){std::lock_guard<std::mutex> lock(mutex_);return QString::fromStdString(error);}
};
